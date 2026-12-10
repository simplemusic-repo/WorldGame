#!/usr/bin/env python3
"""
Küsten-Baker – feine Land-/Wasser-Karte für Küsten und Seen.

Die Weltdaten kennen Wasser nur in Zellen von ~1,9 km; flache Küstenorte liegen dadurch im Meer. Diese Karte
(Raster 1/720° ≈ 155 m) sagt je Feld: Land, Meer oder See. Gespeichert werden nur 1°-Kacheln, in denen beides
vorkommt (Küste, Seeufer); überall sonst gilt, was die Weltdaten sagen.

Quellen: OSM-Landflächen (osmdata.openstreetmap.de, © OpenStreetMap-Mitwirkende, ODbL),
Seen aus Overture Maps base/water (© OpenStreetMap-Mitwirkende, ODbL).

coastmask.bin:
  "WGCM" u32 version=1 | u32 tileCount | f32 tileDeg (1°) | u32 pxPerDeg (720) | index[tileCount]
  (i32 tx, i32 ty, u64 off, u32 size)
  Kachel (zstd): pxPerDeg² Felder, Zeile für Zeile von Norden nach Süden, je Feld 2 Bit
  (0 Land, 1 Meer, 2 See), 4 Felder je Byte (das erste in den unteren Bits).

  --band x0,x1   Band rastern → out/cm_<x0>.bin  (Kacheln: i32 tx, i32 ty, u32 len, Daten)
  --merge        alle cm_*.bin → out/coastmask.bin
"""
import argparse, glob, json, os, struct, subprocess, urllib.request

PPD = 720


def latest_release():
    try:
        with urllib.request.urlopen("https://stac.overturemaps.org/catalog.json", timeout=30) as r:
            rel = json.load(r).get("latest")
            if rel:
                return rel
    except Exception as e:
        print("STAC nicht erreichbar:", e)
    return "2026-11-18.0"


def bake_band(a):
    import zstandard
    import numpy as np
    x0, x1 = map(int, a.band.split(","))
    W, H = (x1 - x0) * PPD, 180 * PPD
    land = a.land   # Shapefile der OSM-Landflächen (land_polygons.shp)
    ras = os.path.join(a.out, f"band_{x0}.tif")
    # Meer überall (1), Land darüber (0)
    subprocess.run(["gdal_rasterize", "-q", "-init", "1", "-burn", "0", "-ot", "Byte", "-te", str(x0), "-90", str(x1), "90",
                    "-ts", str(W), str(H), "-co", "COMPRESS=DEFLATE", "-co", "BIGTIFF=YES",
                    land, ras], check=True)
    # Seen (Overture base/water: lake, reservoir; ab ~0,3 km²) als 2 einbrennen
    lakes = os.path.join(a.out, f"lakes_{x0}.geojson")
    try:
        import duckdb
        con = duckdb.connect()
        for ext in ("httpfs", "spatial"):
            con.execute(f"INSTALL {ext}; LOAD {ext};")
        con.execute("SET s3_region='us-west-2';")
        rel = latest_release()
        cur = con.execute(f"""
            SELECT ST_AsGeoJSON(geometry) FROM read_parquet('s3://overturemaps-us-west-2/release/{rel}/theme=base/type=water/*', hive_partitioning=1)
            WHERE subtype IN ('lake', 'reservoir') AND ST_GeometryType(geometry) IN ('POLYGON', 'MULTIPOLYGON')
              AND bbox.xmax >= {x0} AND bbox.xmin < {x1}
              AND (bbox.xmax - bbox.xmin) * (bbox.ymax - bbox.ymin) > 0.00003""")
        n = 0
        with open(lakes, "w") as f:   # GeoJSON von Hand (Länge/Breite, wie GDAL es erwartet)
            f.write('{"type":"FeatureCollection","features":[')
            while True:
                rows = cur.fetchmany(2000)
                if not rows:
                    break
                for (g,) in rows:
                    f.write((',' if n else '') + '{"type":"Feature","properties":{},"geometry":' + g + '}')
                    n += 1
            f.write(']}')
        print("Seen:", n)
        if n:
            subprocess.run(["gdal_rasterize", "-q", "-burn", "2", lakes, ras], check=True)
    except Exception as e:
        print("Seen übersprungen:", e)
    from osgeo import gdal
    ds = gdal.Open(ras)
    band = ds.GetRasterBand(1)
    cctx = zstandard.ZstdCompressor(level=19)
    out = open(os.path.join(a.out, f"cm_{x0}.bin"), "wb")
    n = 0; total = 0
    for ty in range(89, -91, -1):          # Kachel ty: Breite ty … ty+1
        row0 = (90 - (ty + 1)) * PPD
        strip = band.ReadAsArray(0, row0, W, PPD)
        for i in range(x1 - x0):
            t = strip[:, i * PPD:(i + 1) * PPD]
            mn, mx = int(t.min()), int(t.max())
            if mn == mx:
                continue   # einheitlich: Weltdaten genügen
            f = t.reshape(-1).astype(np.uint8)
            packed = (f[0::4] | (f[1::4] << 2) | (f[2::4] << 4) | (f[3::4] << 6)).astype(np.uint8).tobytes()
            blob = cctx.compress(packed)
            out.write(struct.pack("<iiI", x0 + i, ty, len(blob)))
            out.write(blob)
            n += 1; total += len(blob)
    out.close()
    print(f"Band {x0}..{x1}: {n} Kacheln, {total / 1e6:.1f} MB")


def merge(a):
    tiles = []
    for fn in sorted(glob.glob(os.path.join(a.out, "cm_*.bin"))):
        d = open(fn, "rb").read()
        p = 0
        while p < len(d):
            tx, ty, n = struct.unpack_from("<iiI", d, p); p += 12
            tiles.append((tx, ty, d[p:p + n])); p += n
    tiles.sort(key=lambda t: (t[1], t[0]))
    head = b"WGCM" + struct.pack("<IIfI", 1, len(tiles), 1.0, PPD)
    off = len(head) + 20 * len(tiles)
    path = os.path.join(a.out, "coastmask.bin")
    with open(path, "wb") as f:
        f.write(head)
        for tx, ty, b in tiles:
            f.write(struct.pack("<iiQI", tx, ty, off, len(b))); off += len(b)
        for _, _, b in tiles:
            f.write(b)
    size = os.path.getsize(path)
    print(f"coastmask.bin: {len(tiles)} Kacheln, {size / 1e6:.1f} MB")
    json.dump({"tiles": len(tiles), "bytes": size, "pxPerDeg": PPD}, open(os.path.join(a.out, "coastmask_info.json"), "w"))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default="out")
    ap.add_argument("--band", default="")
    ap.add_argument("--land", default="land/land-polygons-complete-4326/land_polygons.shp")
    ap.add_argument("--merge", action="store_true")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    merge(a) if a.merge else bake_band(a)


if __name__ == "__main__":
    main()
