#!/usr/bin/env python3
"""
Stadt-Baker – Bebauung der Städte (ab 20.000 Einwohnern) als grobes Raster aus Overture Maps
buildings (© OpenStreetMap-Mitwirkende, ODbL, und weitere Quellen siehe Overture). Gespeichert wird
keine einzelne Hauslage, nur je Zelle (1/1000° ≈ 110 m) ein paar Kennzahlen; das Spiel füllt damit die
Blöcke an den echten Straßen mit passenden Häusern.

Zwei Schritte (für parallele Jobs):
  --band x0,x1   Längenband backen → out/band_<x0>.bin   (Zeilen: i32 cy, i32 cx, 4 Byte Werte)
  --merge        alle band_*.bin → out/citygrid.bin + citygrid_info.json

citygrid.bin:
  "WGCG" u32 version=1 | u32 tileCount | f32 tileDeg (1°) | u32 cellsPerDeg (1000) | index[tileCount]
  (i32 tx, i32 ty, u64 off, u32 size)
  Kachel (zstd): varint anzahl; je Zelle: varint Abstand zum vorigen Zellindex (Index = zy*1000+zx in der
  Kachel, aufsteigend; der erste ab 0), dann 4 Byte:
    u8 dichte    bebauter Flächenanteil × 255 (Grundflächen)
    u8 stockwerke mittlere Stockwerke × 8 (0 = unbekannt)
    u8 größe     mittlere Grundfläche: round(log2(m²) × 16)
    u8 gewerbe   Anteil Gewerbe/Industrie × 255
"""
import argparse, glob, json, math, os, struct, urllib.request
from collections import defaultdict

CPD = 1000   # Zellen je Grad


def latest_release():
    try:
        with urllib.request.urlopen("https://stac.overturemaps.org/catalog.json", timeout=30) as r:
            rel = json.load(r).get("latest")
            if rel:
                return rel
    except Exception as e:
        print("STAC nicht erreichbar:", e)
    return "2026-11-18.0"


def varint(v):
    out = bytearray()
    while True:
        b = v & 0x7F
        v >>= 7
        if v:
            out.append(b | 0x80)
        else:
            out.append(b)
            return bytes(out)


def city_radius_km(pop):
    # Stadtgebiet grob nach Einwohnern: 20.000 → ~2 km, 1 Mio. → ~11 km, 4 Mio. → ~20 km
    return max(1.6, min(24.0, 1.7 * math.sqrt(pop / 20000.0) ** 0.9))


def connect():
    import duckdb
    con = duckdb.connect()
    for ext in ("httpfs", "spatial"):
        con.execute(f"INSTALL {ext}; LOAD {ext};")
    con.execute("SET s3_region='us-west-2';")
    con.execute("SET memory_limit='5GB'; SET preserve_insertion_order=false;")
    return con


def bake_band(a):
    x0, x1 = map(float, a.band.split(","))
    rel = latest_release()
    print("Overture", rel, "Band", x0, x1)
    con = connect()
    pad = 0.5   # Stadtgebiete reichen über die Bandgrenze
    # Städte ab 20.000 Einwohnern (Mittelpunkt + Radius)
    cities = con.execute(f"""
        SELECT ST_Y(geometry) AS y, ST_X(geometry) AS x, population
        FROM read_parquet('s3://overturemaps-us-west-2/release/{rel}/theme=divisions/type=division/*', hive_partitioning=1)
        WHERE subtype = 'locality' AND ST_GeometryType(geometry) = 'POINT' AND population >= 20000
          AND bbox.xmin >= {x0 - pad} AND bbox.xmin < {x1 + pad}
    """).fetchall()
    print("Städte:", len(cities))
    if not cities:
        open(os.path.join(a.out, f"band_{int(x0)}.bin"), "wb").close()
        return
    # Zellen innerhalb eines Stadtgebiets (in Grad-Buckets von 0,1° nachschlagen)
    bucket = defaultdict(list)
    for (y, x, pop) in cities:
        r = city_radius_km(pop)
        dy = r / 111.32
        dx = r / (111.32 * max(0.1, math.cos(math.radians(y))))
        for by in range(math.floor((y - dy) * 10), math.floor((y + dy) * 10) + 1):
            for bx in range(math.floor((x - dx) * 10), math.floor((x + dx) * 10) + 1):
                bucket[(by, bx)].append((y, x, r))
    # Gebäude zu Zellen zusammenfassen (nur die nötigen Spalten; die Dateien sind räumlich sortiert)
    con.execute(f"""
        CREATE TABLE cells AS
        SELECT CAST(floor((bbox.ymin + bbox.ymax) * 0.5 * {CPD}) AS INTEGER) AS cy,
               CAST(floor((bbox.xmin + bbox.xmax) * 0.5 * {CPD}) AS INTEGER) AS cx,
               count(*) AS n,
               sum((bbox.xmax - bbox.xmin) * (bbox.ymax - bbox.ymin)) AS a,
               avg(COALESCE(CAST(num_floors AS DOUBLE), height / 3.2)) AS fl,
               sum(CASE WHEN subtype IN ('industrial', 'commercial', 'agricultural', 'transportation') THEN 1 ELSE 0 END) AS ind
        FROM read_parquet('s3://overturemaps-us-west-2/release/{rel}/theme=buildings/type=building/*', hive_partitioning=1)
        WHERE bbox.xmin >= {x0} AND bbox.xmin < {x1}
        GROUP BY 1, 2
    """)
    total = con.execute("SELECT count(*) FROM cells").fetchone()[0]
    print("Zellen mit Gebäuden:", total)
    out = open(os.path.join(a.out, f"band_{int(x0)}.bin"), "wb")
    kept = 0
    cur = con.execute("SELECT cy, cx, n, a, fl, ind FROM cells")
    while True:
        rows = cur.fetchmany(500000)
        if not rows:
            break
        for (cy, cx, n, area, fl, ind) in rows:
            lat = (cy + 0.5) / CPD
            lon = (cx + 0.5) / CPD
            inside = False
            for (y, x, r) in bucket.get((math.floor(lat * 10), math.floor(lon * 10)), ()):
                dkm = math.hypot((lat - y) * 111.32, (lon - x) * 111.32 * math.cos(math.radians(y)))
                if dkm <= r:
                    inside = True
                    break
            if not inside:
                continue
            cl = math.cos(math.radians(lat))
            cell_m2 = (111320.0 / CPD) ** 2 * cl
            area_m2 = area * 111320.0 * 111320.0 * cl * 0.78   # Hüllrechteck → ungefähre Grundfläche
            dens = min(255, int(round(area_m2 / cell_m2 * 255)))
            floors = 0 if fl is None else min(255, max(1, int(round(fl * 8))))
            avg = max(1.0, area_m2 / max(n, 1))
            size = min(255, int(round(math.log2(avg) * 16)))
            indu = min(255, int(round(ind / max(n, 1) * 255)))
            if dens < 10:   # unter ~4 % bebaut: Streubebauung/Rand – das Spiel improvisiert dort
                continue
            out.write(struct.pack("<iiBBBB", cy, cx, dens, floors, size, indu))
            kept += 1
    out.close()
    print("Zellen im Stadtgebiet:", kept)


def merge(a):
    import zstandard
    tiles = defaultdict(list)
    n = 0
    for fn in sorted(glob.glob(os.path.join(a.out, "band_*.bin"))):
        data = open(fn, "rb").read()
        for i in range(0, len(data), 12):
            cy, cx, d, f, s, g = struct.unpack_from("<iiBBBB", data, i)
            # gröber stufen (sieht im Spiel gleich aus, packt sich viel besser): Dichte 32 Stufen,
            # Stockwerke in halben, Hausgröße in √2-Schritten, Gewerbe 8 Stufen – Format bleibt gleich
            d = min(255, round(round(d / 255 * 31) / 31 * 255))
            f = 0 if f == 0 else min(252, max(4, round(f / 4) * 4))
            s = min(248, round(s / 8) * 8)
            g = min(255, round(round(g / 255 * 7) / 7 * 255))
            ty, tx = cy // CPD, cx // CPD
            tiles[(tx, ty)].append(((cy - ty * CPD) * CPD + (cx - tx * CPD), d, f, s, g))
            n += 1
    print("Zellen gesamt:", n, "Kacheln:", len(tiles))
    cctx = zstandard.ZstdCompressor(level=19)
    keys = sorted(tiles)
    blobs = []
    for k in keys:
        cells = sorted(set(tiles[k]))
        dedup = {}
        for c in cells:
            dedup[c[0]] = c   # doppelte Zellen (Bandgrenze): letzte gilt
        cells = [dedup[i] for i in sorted(dedup)]
        raw = bytearray(varint(len(cells)))
        prev = 0
        for (idx, d, f, s, g) in cells:
            raw += varint(idx - prev)
            prev = idx
            raw += bytes((d, f, s, g))
        blobs.append(cctx.compress(bytes(raw)))
    head = b"WGCG" + struct.pack("<IIfI", 1, len(keys), 1.0, CPD)
    idx_size = len(keys) * (4 + 4 + 8 + 4)
    off = len(head) + idx_size
    index = bytearray()
    for k, b in zip(keys, blobs):
        index += struct.pack("<iiQI", k[0], k[1], off, len(b))
        off += len(b)
    path = os.path.join(a.out, "citygrid.bin")
    with open(path, "wb") as f:
        f.write(head)
        f.write(index)
        for b in blobs:
            f.write(b)
    size = os.path.getsize(path)
    print(f"citygrid.bin: {size / 1e6:.1f} MB")
    json.dump({"cells": n, "tiles": len(keys), "bytes": size}, open(os.path.join(a.out, "citygrid_info.json"), "w"))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default="out")
    ap.add_argument("--band", default="")
    ap.add_argument("--merge", action="store_true")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    if a.merge:
        merge(a)
    else:
        bake_band(a)


if __name__ == "__main__":
    main()
