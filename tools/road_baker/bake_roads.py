#!/usr/bin/env python3
"""
Road Baker – Straßen, Wege und Gleise aus Overture Maps (OpenStreetMap) kompakt backen.

Läuft in GitHub Actions (Workflow "Bake Roads"). Liest die Overture-Segmente direkt
aus dem öffentlichen S3-Speicher (nur die nötigen Spalten, nur der gewünschte Ausschnitt)
und schreibt ein sehr kleines Binärformat:

  Datei:  "WGRD" u32 version | u32 tileCount | f32 tileDeg | index[tileCount] | Kacheln (zstd)
  index:  i32 tileX, i32 tileY, u32 offset, u32 size
  Kachel: varint segCount, dann je Segment:
          u8  typ (Bits 0-4 Klasse, Bit 5 Brücke, Bit 6 Tunnel, Bit 7 Auffahrt)
          varint Punktzahl
          Punkte als Zickzack-Varint-Differenzen in 1e-5° (≈ 1,1 m), der erste Punkt
          relativ zum ersten Punkt des vorigen Segments (Kachelecke beim ersten)

Klassen (Straße und Schiene sind getrennte Netze – ein Zug fährt nie auf der Autobahn):
   0 Autobahn   1 Schnellstraße   2 Bundesstraße   3 Landstraße   4 Kreisstraße
   5 Ortsstraße 6 Zufahrt/Gasse   7 Feldweg        8 Pfad/Radweg/Reitweg
  16 Eisenbahn 17 Schmalspur     18 Stadtbahn     19 Straßenbahn 20 U-Bahn 21 Sonstige Bahn

Modus --measure: zusätzlich Bericht über Größen je Klasse und Vereinfachung sowie
weltweite Anzahl je Klasse (für die Hochrechnung).
"""
import argparse, io, json, math, os, struct, sys, time, urllib.request
from collections import defaultdict

import duckdb
import zstandard as zstd

ROAD = {
    "motorway": 0, "trunk": 1, "primary": 2, "secondary": 3, "tertiary": 4,
    "residential": 5, "living_street": 5, "unclassified": 5,
    "service": 6, "track": 7, "path": 8, "cycleway": 8, "bridleway": 8,
}
RAIL = {"standard_gauge": 16, "narrow_gauge": 17, "light_rail": 18, "tram": 19,
        "subway": 20, "monorail": 21, "funicular": 21, "unknown": 21}
NAMES = {0: "Autobahn", 1: "Schnellstrasse", 2: "Bundesstrasse", 3: "Landstrasse", 4: "Kreisstrasse",
         5: "Ortsstrasse", 6: "Zufahrt/Gasse", 7: "Feldweg", 8: "Pfad/Radweg",
         16: "Eisenbahn", 17: "Schmalspur", 18: "Stadtbahn", 19: "Strassenbahn", 20: "U-Bahn", 21: "sonst. Bahn"}
MAIN = {0, 1, 2, 3, 4, 16, 17, 18, 19, 20, 21}   # Hauptnetz (weltweit im Spiel)

Q = 1e5          # 1e-5° je Einheit


def latest_release():
    try:
        with urllib.request.urlopen("https://stac.overturemaps.org/catalog.json", timeout=30) as r:
            cat = json.load(r)
        rel = cat.get("latest")
        if rel:
            return rel
    except Exception as e:
        print("STAC nicht erreichbar:", e)
    return "2026-11-18.0"


def connect():
    con = duckdb.connect()
    for ext in ("httpfs", "spatial"):
        con.execute(f"INSTALL {ext}; LOAD {ext};")
    con.execute("SET s3_region='us-west-2';")
    con.execute("SET threads=8;")
    return con


def src(rel):
    return f"s3://overturemaps-us-west-2/release/{rel}/theme=transportation/type=segment/*"


def classify(subtype, cls, subcls, rflags, aflags):
    rflags = rflags or ""
    aflags = aflags or ""
    if subtype == "road":
        c = ROAD.get(cls)
        if c is None:
            return None
        if subcls in ("driveway", "parking_aisle", "cycle_crossing"):
            return None
        if "is_under_construction" in rflags or "is_abandoned" in rflags:
            return None
        f = 0
        if "is_bridge" in rflags: f |= 32
        if "is_tunnel" in rflags: f |= 64
        if subcls == "link" or "is_link" in rflags: f |= 128
        return c | f
    if subtype == "rail":
        if any(k in aflags for k in ("is_disused", "is_abandoned", "is_under_construction")):
            return None
        c = RAIL.get(cls or "unknown", 21)
        f = 0
        if "is_bridge" in aflags: f |= 32
        if "is_tunnel" in aflags: f |= 64
        return c | f
    return None


def parse_wkb_line(b):
    # WKB LineString (2D), Byte-Reihenfolge laut erstem Byte
    le = b[0] == 1
    e = "<" if le else ">"
    t = struct.unpack_from(e + "I", b, 1)[0]
    if t & 0xFF != 2:
        return None
    n = struct.unpack_from(e + "I", b, 5)[0]
    return struct.unpack_from(e + f"{2 * n}d", b, 9)


def varint(out, v):
    while v >= 0x80:
        out.append((v & 0x7F) | 0x80)
        v >>= 7
    out.append(v)


def zz(v):
    return (v << 1) ^ (v >> 63) if v < 0 else v << 1


def fetch(con, rel, bbox, tol_deg):
    x0, y0, x1, y1 = bbox
    simp = f"ST_Simplify(geometry, {tol_deg})" if tol_deg > 0 else "geometry"
    sql = f"""
        SELECT subtype, class, subclass,
               CAST(road_flags AS VARCHAR) AS rf, CAST(rail_flags AS VARCHAR) AS af,
               ST_AsWKB({simp}) AS g
        FROM read_parquet('{src(rel)}', hive_partitioning=1)
        WHERE subtype IN ('road', 'rail')
          AND bbox.xmin < {x1} AND bbox.xmax > {x0} AND bbox.ymin < {y1} AND bbox.ymax > {y0}
    """
    cur = con.execute(sql)
    while True:
        rows = cur.fetchmany(200000)
        if not rows:
            break
        for st, cl, sc, rf, af, g in rows:
            t = classify(st, cl, sc, rf, af)
            if t is None:
                continue
            pts = parse_wkb_line(bytes(g))
            if not pts or len(pts) < 4:
                continue
            yield t, pts


def encode(segs, tile_deg, bbox):
    """segs: Liste (typ, [lon, lat, …]) → (Dateibytes, Bytes je Klasse roh)"""
    tiles = defaultdict(list)
    for t, pts in segs:
        tx = math.floor(pts[0] / tile_deg)
        ty = math.floor(pts[1] / tile_deg)
        tiles[(tx, ty)].append((t, pts))
    per_class = defaultdict(int)
    blobs = []
    cctx = zstd.ZstdCompressor(level=19)
    for (tx, ty), lst in sorted(tiles.items()):
        # räumlich sortieren → kleine Differenzen zwischen den Segmenten
        lst.sort(key=lambda s: (round(s[1][1] * 200), s[1][0]))
        raw = bytearray()
        varint(raw, len(lst))
        px, py = round(tx * tile_deg * Q), round(ty * tile_deg * Q)
        for t, pts in lst:
            start = len(raw)
            raw.append(t)
            q = [(round(pts[i] * Q), round(pts[i + 1] * Q)) for i in range(0, len(pts), 2)]
            # doppelte Punkte (nach dem Runden) entfernen
            qq = [q[0]]
            for p in q[1:]:
                if p != qq[-1]:
                    qq.append(p)
            varint(raw, len(qq))
            lx, ly = px, py
            for k, (x, y) in enumerate(qq):
                varint(raw, zz(x - lx)); varint(raw, zz(y - ly))
                lx, ly = x, y
                if k == 0:
                    px, py = x, y
            per_class[t & 31] += len(raw) - start
        blobs.append((tx, ty, cctx.compress(bytes(raw)), len(raw)))
    head = bytearray(b"WGRD")
    head += struct.pack("<IIf", 1, len(blobs), tile_deg)
    off = 16 + 16 * len(blobs)
    idx = bytearray()
    for tx, ty, b, _ in blobs:
        idx += struct.pack("<iiII", tx, ty, off, len(b))
        off += len(b)
    data = bytes(head) + bytes(idx) + b"".join(b for _, _, b, _ in blobs)
    raw_total = sum(r for *_, r in blobs)
    return data, per_class, raw_total


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default="out")
    ap.add_argument("--release", default="")
    ap.add_argument("--region", action="append", default=[], help="name:xmin,ymin,xmax,ymax")
    ap.add_argument("--tile", type=float, default=0.25)
    ap.add_argument("--tol", type=float, default=1.0, help="Vereinfachung in Metern")
    ap.add_argument("--measure", action="store_true")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    rel = a.release or latest_release()
    print("Overture-Release:", rel, flush=True)
    con = connect()
    rep = io.StringIO()
    rep.write(f"Overture {rel}\n\n")

    for ri, spec in enumerate(a.region):
        name, box = spec.split(":")
        bbox = [float(v) for v in box.split(",")]
        tols = [a.tol] + ([0.0, 3.0] if a.measure and ri == 0 else [])   # Varianten nur an der ersten Region
        for tol in tols:
            t0 = time.time()
            segs = list(fetch(con, rel, bbox, tol / 111320.0))
            data, per_class, raw = encode(segs, a.tile, bbox)
            fn = f"{a.out}/roads_{name}.bin" if tol == a.tol else f"{a.out}/roads_{name}_tol{tol:g}.bin"
            with open(fn, "wb") as f:
                f.write(data)
            main_raw = sum(v for k, v in per_class.items() if k in MAIN)
            rep.write(f"== {name} {bbox}  Vereinfachung {tol:g} m  ({time.time() - t0:.0f} s)\n")
            rep.write(f"   Segmente {len(segs):,}   roh {raw / 1e6:.2f} MB   gepackt {len(data) / 1e6:.2f} MB"
                      f"   (Faktor {raw / max(len(data), 1):.1f})\n")
            for k in sorted(per_class):
                rep.write(f"     {NAMES[k]:<16} {per_class[k] / 1e6:8.2f} MB roh\n")
            rep.write(f"   davon Hauptnetz roh {main_raw / 1e6:.2f} MB, Rest {(raw - main_raw) / 1e6:.2f} MB\n\n")
            print(rep.getvalue().splitlines()[-1], flush=True)

    if a.measure:
        # weltweite Anzahl je Klasse (liest nur kleine Spalten) – für die Hochrechnung
        t0 = time.time()
        rows = con.execute(f"""
            SELECT subtype, class, subclass, count(*) FROM read_parquet('{src(rel)}', hive_partitioning=1)
            WHERE subtype IN ('road','rail') GROUP BY ALL ORDER BY 4 DESC""").fetchall()
        rep.write(f"== Welt: Segmente je Klasse ({time.time() - t0:.0f} s)\n")
        for st, cl, sc, n in rows:
            rep.write(f"   {st:<5} {str(cl):<15} {str(sc):<15} {n:>13,}\n")
    with open(f"{a.out}/report.txt", "w") as f:
        f.write(rep.getvalue())
    print(rep.getvalue())


if __name__ == "__main__":
    main()
