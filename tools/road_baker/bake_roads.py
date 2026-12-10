#!/usr/bin/env python3
"""
Road Baker v2 – Straßennetz und Gleise aus Overture Maps (© OpenStreetMap-Mitwirkende, ODbL).

Inhalt (weltweit, eine Datei roads.bin):
  Autobahn, Schnellstraße, Bundesstraße, Landstraße, Kreisstraße und alle Schienen.
  Ortsstraßen, Zufahrten und Feldwege erzeugt das Spiel selbst (spart ~90 % der Daten).

Dateiformat roads.bin:
  "WGRD" u32 version=3 | u32 tileCount | f32 tileDeg (1°) | f32 unitsPerDeg | index[tileCount] (i32 tx, i32 ty, u64 offset, u32 size)
  Kacheln zstd-gepackt (einzeln ladbar). Eine Kachel (entpackt):
    varint gruppen
    je Gruppe: u8 typ (Bits 0-4 Klasse, Bit 5 Brücke, Bit 6 Tunnel, Bit 7 Auffahrt),
               u8 ebene + 8 (OSM layer / Overture level: −3 … +3; höher liegt über tiefer)
               varint linien, je Linie varint punkte
    danach zwei Ströme über alle Gruppen: alle x-Werte, dann alle y-Werte, je Punkt als Zickzack-Varint
    in Einheiten von 1e-5°. Erster Punkt einer Linie: Differenz zum letzten Punkt der vorigen Linie
    (ganz am Anfang zur Kachelecke); Einheit steht in roads_info.json (Standard 2e-5°). Weitere Punkte: Abweichung von der Vorhersage
    „gleiche Schrittweite wie zuvor“ (gerade Strecken kosten fast nichts).

Klassen (Straße und Schiene sind getrennte Netze – ein Zug fährt nie auf der Autobahn):
   0 Autobahn   1 Schnellstraße   2 Bundesstraße   3 Landstraße   4 Kreisstraße
  16 Eisenbahn 17 Schmalspur     18 Stadtbahn     19 Straßenbahn 20 U-Bahn 21 Sonstige Bahn

Modi:
  --measure name:xmin,ymin,xmax,ymax   Größenbericht für eine Region
  --band x0,x1                         Längenstreifen backen → out/part_<x0>.bin (Matrix in GitHub Actions)
  --merge dir                          Teile zusammenfügen → out/roads.bin + roads_info.json
"""
import argparse, glob, json, math, os, struct, time, urllib.request
from collections import defaultdict

ROAD = {"motorway": 0, "trunk": 1, "primary": 2, "secondary": 3, "tertiary": 4}
RAIL = {"standard_gauge": 16, "narrow_gauge": 17, "light_rail": 18, "tram": 19,
        "subway": 20, "monorail": 21, "funicular": 21, "unknown": 21}
NAMES = {0: "Autobahn", 1: "Schnellstrasse", 2: "Bundesstrasse", 3: "Landstrasse", 4: "Kreisstrasse",
         16: "Eisenbahn", 17: "Schmalspur", 18: "Stadtbahn", 19: "Strassenbahn", 20: "U-Bahn", 21: "sonst. Bahn"}
TILE = 1.0          # Kachelgröße in Grad
TOL_M = float(os.environ.get("WG_TOL", "5.0"))   # Vereinfachung in Metern (in der Blockwelt nicht sichtbar)
Q = float(os.environ.get("WG_Q", "5e4"))          # Einheiten je Grad (5e4 → 2e-5° ≈ 2,2 m)


def latest_release():
    try:
        with urllib.request.urlopen("https://stac.overturemaps.org/catalog.json", timeout=30) as r:
            rel = json.load(r).get("latest")
            if rel:
                return rel
    except Exception as e:
        print("STAC nicht erreichbar:", e)
    return "2026-11-18.0"


def connect(threads=4):
    import duckdb
    con = duckdb.connect()
    for ext in ("httpfs", "spatial"):
        con.execute(f"INSTALL {ext}; LOAD {ext};")
    con.execute("SET s3_region='us-west-2';")
    con.execute(f"SET threads={threads};")
    con.execute("SET enable_object_cache=true;")
    con.execute("SET preserve_insertion_order=false;")
    return con


def src(rel):
    return f"s3://overturemaps-us-west-2/release/{rel}/theme=transportation/type=segment/*"


def select_sql(rel, x0, y0, x1, y1):
    """gefilterte, vereinfachte Segmente, deren Startpunkt im Rechteck liegt"""
    classes = ",".join(f"'{c}'" for c in ROAD)
    return f"""
        SELECT subtype, class, subclass,
               CAST(road_flags AS VARCHAR) AS rf, CAST(rail_flags AS VARCHAR) AS af,
               CAST(level_rules AS VARCHAR) AS lv,
               ST_AsWKB(ST_Simplify(geometry, {TOL_M / 111320.0})) AS g,
               ST_X(ST_StartPoint(geometry)) AS sx, ST_Y(ST_StartPoint(geometry)) AS sy
        FROM read_parquet('{src(rel)}', hive_partitioning=1)
        WHERE (subtype = 'rail' OR (subtype = 'road' AND class IN ({classes})))
          AND bbox.xmax >= {x0} AND bbox.xmin < {x1} AND bbox.ymax >= {y0} AND bbox.ymin < {y1}
          AND ST_X(ST_StartPoint(geometry)) >= {x0} AND ST_X(ST_StartPoint(geometry)) < {x1}
          AND ST_Y(ST_StartPoint(geometry)) >= {y0} AND ST_Y(ST_StartPoint(geometry)) < {y1}
    """


def classify(subtype, cls, subcls, rflags, aflags):
    rflags = rflags or ""
    aflags = aflags or ""
    if subtype == "road":
        c = ROAD.get(cls)
        if c is None or "is_under_construction" in rflags or "is_abandoned" in rflags:
            return None
        f = 0
        if "is_bridge" in rflags: f |= 32
        if "is_tunnel" in rflags: f |= 64
        if subcls == "link" or "is_link" in rflags: f |= 128
        return c | f
    if subtype == "rail":
        if any(k in aflags for k in ("is_disused", "is_abandoned", "is_under_construction")):
            return None
        f = 0
        if "is_bridge" in aflags: f |= 32
        if "is_tunnel" in aflags: f |= 64
        return RAIL.get(cls or "unknown", 21) | f
    return None


def level_of(lv):
    """Ebene aus Overture level_rules: Regel für das ganze Stück, sonst die höchste; begrenzt auf −3 … +3"""
    import re
    if not lv:
        return 0
    vals = [int(v) for v in re.findall(r"value'?\s*:\s*(-?\d+)", lv)]
    if not vals:
        return 0
    whole = re.findall(r"value'?\s*:\s*(-?\d+)\s*,\s*'?between'?\s*:\s*NULL", lv)
    v = int(whole[0]) if whole else max(vals, key=abs)
    return max(-3, min(3, v))


def parse_line(b):
    e = "<" if b[0] == 1 else ">"
    if struct.unpack_from(e + "I", b, 1)[0] & 0xFF != 2:
        return None
    n = struct.unpack_from(e + "I", b, 5)[0]
    v = struct.unpack_from(e + f"{2 * n}d", b, 9)
    out = []
    for i in range(0, 2 * n, 2):
        p = (round(v[i] * Q), round(v[i + 1] * Q))
        if not out or p != out[-1]:
            out.append(p)
    return out if len(out) >= 2 else None


def varint(out, v):
    while v >= 0x80:
        out.append((v & 0x7F) | 0x80)
        v >>= 7
    out.append(v)


def zz(v):
    return (v << 1) if v >= 0 else ((-v) << 1) - 1


def chains(lines):
    """Stücke gleicher Art an echten Verbindungsstellen (genau zwei Enden) zu langen Linien verbinden"""
    ends = defaultdict(list)
    for i, l in enumerate(lines):
        ends[l[0]].append(i)
        ends[l[-1]].append(i)
    used = [False] * len(lines)
    out = []
    for i in range(len(lines)):
        if used[i]:
            continue
        used[i] = True
        cur = list(lines[i])
        for forward in (True, False):
            while True:
                p = cur[-1] if forward else cur[0]
                at = ends.get(p, ())
                if len(at) != 2:
                    break
                cand = [j for j in at if not used[j]]
                if not cand:
                    break
                j = cand[0]
                used[j] = True
                l = lines[j]
                if forward:
                    cur.extend(l[1:] if l[0] == p else l[::-1][1:])
                else:
                    seg = l if l[-1] == p else l[::-1]
                    cur = seg[:-1] + cur
        out.append(cur)
    return out


def encode_tile(groups, tx, ty):
    head, xs, ys = bytearray(), bytearray(), bytearray()
    varint(head, len(groups))
    lx, ly = round(tx * TILE * Q), round(ty * TILE * Q)
    for key in sorted(groups):
        t, lvl = key
        ls = chains(groups[key])
        ls.sort(key=lambda l: (l[0][1] // 2000, l[0][0] if (l[0][1] // 2000) % 2 == 0 else -l[0][0]))
        head.append(t)
        head.append(lvl + 8)
        varint(head, len(ls))
        for l in ls:
            varint(head, len(l))
            x, y = l[0]
            varint(xs, zz(x - lx)); varint(ys, zz(y - ly))
            dx = dy = 0
            px, py = x, y
            for k in range(1, len(l)):
                x, y = l[k]
                # Vorhersage: gleicher Schritt wie zuvor (nur ab dem dritten Punkt)
                ex, ey = (px + dx, py + dy) if k >= 2 else (px, py)
                varint(xs, zz(x - ex)); varint(ys, zz(y - ey))
                dx, dy = x - px, y - py
                px, py = x, y
            lx, ly = px, py
    return bytes(head + xs + ys)


def bucket_rows(rows, buckets):
    n = 0
    for st, cl, sc, rf, af, lv, g, sx, sy in rows:
        t = classify(st, cl, sc, rf, af)
        if t is None or g is None:
            continue
        l = parse_line(bytes(g))
        if not l:
            continue
        buckets[(math.floor(sx / TILE), math.floor(sy / TILE))][(t, level_of(lv))].append(l)
        n += 1
    return n


def compress(buckets, cctx):
    out = []
    for (tx, ty), groups in buckets.items():
        raw = encode_tile(groups, tx, ty)
        out.append((tx, ty, len(raw), cctx.compress(raw)))
    return out


def new_buckets():
    return defaultdict(lambda: defaultdict(list))


def do_measure(con, rel, spec):
    import zstandard as zstd
    name, box = spec.split(":")
    x0, y0, x1, y1 = [float(v) for v in box.split(",")]
    t0 = time.time()
    b = new_buckets()
    n = bucket_rows(con.execute(select_sql(rel, x0, y0, x1, y1)).fetchall(), b)
    per = defaultdict(int)
    for groups in b.values():
        for (t, _lv), ls in groups.items():
            per[t & 31] += sum(len(l) for l in ls)
    res = compress(b, zstd.ZstdCompressor(level=19))
    raw = sum(r[2] for r in res)
    pk = sum(len(r[3]) for r in res)
    rep = [f"== {name} {box}: {n:,} Segmente ({time.time() - t0:.0f} s)",
           f"   roh {raw / 1e6:.2f} MB   gepackt {pk / 1e6:.2f} MB   Faktor {raw / max(pk, 1):.2f}"]
    for k in sorted(per):
        rep.append(f"     {NAMES[k]:<16} {per[k]:>10,} Punkte")
    return rep


def do_band(con, rel, x0, x1, out):
    import zstandard as zstd
    cctx = zstd.ZstdCompressor(level=19)
    local = f"{out}/band_{x0}.parquet"
    t0 = time.time()
    # Geometrie als rohe WKB-Bytes ablegen (sonst schreibt DuckDB einen eigenen Geometrietyp)
    con.execute(f"COPY (SELECT * REPLACE (CAST(g AS BLOB) AS g) FROM ({select_sql(rel, x0, -90, x1, 90)}) ORDER BY floor(sx), sy) "
                f"TO '{local}' (FORMAT parquet, ROW_GROUP_SIZE 50000)")
    n_local = con.execute(f"SELECT count(*) FROM read_parquet('{local}')").fetchone()[0]
    print(f"  {n_local:,} Zeilen zwischengespeichert", flush=True)
    print(f"Streifen {x0}..{x1}: geladen in {time.time() - t0:.0f} s", flush=True)
    parts, total = [], 0
    for lx in range(x0, x1):
        for ly in range(-90, 90, 10):
            rows = con.execute(f"SELECT * FROM read_parquet('{local}') WHERE sx >= {lx} AND sx < {lx + 1} "
                               f"AND sy >= {ly} AND sy < {ly + 10}").fetchall()
            if not rows:
                continue
            b = new_buckets()
            got = bucket_rows(rows, b)
            if got == 0 and total == 0:
                st, cl, sc, rf, af, lv, g, sx, sy = rows[0]
                print(f"  Warnung: {len(rows)} Zeilen, keine erkannt – Beispiel {st} {cl} {type(g)} {bytes(g)[:12]!r}", flush=True)
            total += got
            parts += compress(b, cctx)
        print(f"  {lx}°: {total:,} Segmente, {time.time() - t0:.0f} s", flush=True)
    os.remove(local)
    with open(f"{out}/part_{x0}.bin", "wb") as f:
        for tx, ty, raw, blob in parts:
            f.write(struct.pack("<iiII", tx, ty, raw, len(blob)))
            f.write(blob)
    print(f"fertig: {total:,} Segmente, {len(parts)} Kacheln, {sum(len(p[3]) for p in parts) / 1e6:.1f} MB, "
          f"{time.time() - t0:.0f} s")


def do_merge(d, out, rel):
    tiles, raw = [], 0
    for fn in sorted(glob.glob(f"{d}/**/part_*.bin", recursive=True)):
        data = open(fn, "rb").read()
        p = 0
        while p < len(data):
            tx, ty, r, n = struct.unpack_from("<iiII", data, p)
            p += 16
            tiles.append((tx, ty, data[p:p + n]))
            raw += r
            p += n
    tiles.sort(key=lambda r: (r[1], r[0]))
    head = b"WGRD" + struct.pack("<IIff", 3, len(tiles), TILE, Q)
    off = len(head) + 20 * len(tiles)
    with open(f"{out}/roads.bin", "wb") as f:
        f.write(head)
        for tx, ty, blob in tiles:
            f.write(struct.pack("<iiQI", tx, ty, off, len(blob)))
            off += len(blob)
        for _, _, blob in tiles:
            f.write(blob)
    with open(f"{out}/roads_info.json", "w") as f:
        json.dump({"overture": rel, "tileDeg": TILE, "unitsPerDeg": Q, "toleranceM": TOL_M, "tiles": len(tiles), "bytes": off,
                   "attribution": "© OpenStreetMap-Mitwirkende (ODbL), Overture Maps Foundation"}, f, indent=1)
    print(f"roads.bin: {len(tiles)} Kacheln, roh {raw / 1e6:.1f} MB, Datei {off / 1e6:.1f} MB")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default="out")
    ap.add_argument("--release", default="")
    ap.add_argument("--measure", action="append", default=[])
    ap.add_argument("--band", default="")
    ap.add_argument("--merge", default="")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    rel = a.release or latest_release()
    print("Overture-Release:", rel, flush=True)
    if a.merge:
        do_merge(a.merge, a.out, rel)
        return
    con = connect()
    if a.band:
        x0, x1 = [int(v) for v in a.band.split(",")]
        do_band(con, rel, x0, x1, a.out)
    if a.measure:
        rep = [f"Overture {rel}"]
        for spec in a.measure:
            rep += do_measure(con, rel, spec)
        print("\n".join(rep))
        open(f"{a.out}/report.txt", "w").write("\n".join(rep) + "\n")


if __name__ == "__main__":
    main()
