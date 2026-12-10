#!/usr/bin/env python3
"""
Siedlungs-Baker – Orte (Weiler, Dorf, Stadt, Großstadt) aus Overture Maps divisions
(© OpenStreetMap-Mitwirkende, ODbL; weitere Quellen siehe Overture). Das Spiel baut daraus
seine Dörfer und Städte selbst (Häuser, Ortsstraßen) – gespeichert wird nur Lage, Art und Größe.

settlements.bin:
  "WGST" u32 version=2 | u32 tileCount | f32 tileDeg (1°) | f32 unitsPerDeg | index[tileCount] (i32 tx, i32 ty, u64 off, u32 size)
  Kachel (zstd): varint anzahl; je Ort: zickzack-varint dx, dy (Einheiten, Differenz zum vorigen Ort,
  der erste zur Kachelecke), u8 klasse (0 Weiler, 1 Dorf, 2 Stadt, 3 Großstadt, 4 Megastadt),
  varint einwohner/10 (0 = unbekannt), u8 namenslänge + Name (UTF-8, deutsch wenn vorhanden, sonst
  der Landesname; höchstens 60 Byte)
"""
import argparse, json, os, struct, urllib.request
from collections import defaultdict

CLASSES = {"hamlet": 0, "village": 1, "town": 2, "city": 3, "megacity": 4}
Q = 1e4   # 1e-4° ≈ 11 m


def latest_release():
    try:
        with urllib.request.urlopen("https://stac.overturemaps.org/catalog.json", timeout=30) as r:
            rel = json.load(r).get("latest")
            if rel:
                return rel
    except Exception as e:
        print("STAC nicht erreichbar:", e)
    return "2026-11-18.0"


def search_key(name):
    """Suchschlüssel: klein, Umlaute als ae/oe/ue, ß als ss, Akzente weg (é → e)."""
    import unicodedata
    t = name.lower().replace("ä", "ae").replace("ö", "oe").replace("ü", "ue").replace("ß", "ss")
    t = unicodedata.normalize("NFKD", t)
    return "".join(c for c in t if not unicodedata.combining(c))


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


def zz(v):
    return (v << 1) ^ (v >> 63)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default="out")
    ap.add_argument("--bbox", default="")   # Test: xmin,ymin,xmax,ymax
    a = ap.parse_args()
    import duckdb, zstandard
    rel = latest_release()
    print("Overture", rel)
    con = duckdb.connect()
    for ext in ("httpfs", "spatial"):
        con.execute(f"INSTALL {ext}; LOAD {ext};")
    con.execute("SET s3_region='us-west-2';")
    where = ""
    if a.bbox:
        x0, y0, x1, y1 = map(float, a.bbox.split(","))
        where = f" AND bbox.xmin >= {x0} AND bbox.xmax < {x1} AND bbox.ymin >= {y0} AND bbox.ymax < {y1}"
    rows = con.execute(f"""
        SELECT ST_X(geometry) AS x, ST_Y(geometry) AS y, class, population,
               COALESCE(map_extract(names.common, 'de')[1], names.primary) AS name
        FROM read_parquet('s3://overturemaps-us-west-2/release/{rel}/theme=divisions/type=division/*', hive_partitioning=1)
        WHERE subtype = 'locality' AND ST_GeometryType(geometry) = 'POINT' {where}
    """).fetchall()
    print("Orte:", len(rows))
    tiles = defaultdict(list)
    stats = defaultdict(int)
    for x, y, cls, pop, name in rows:
        if x is None or y is None:
            continue
        c = CLASSES.get(cls or "", 1 if (pop or 0) < 5000 else 2)
        stats[c] += 1
        nb = (name or "").encode("utf-8")[:60]
        while nb:   # nicht mitten in einem Zeichen abschneiden
            try:
                nb.decode("utf-8"); break
            except UnicodeDecodeError:
                nb = nb[:-1]
        tiles[(int(x // 1), int(y // 1))].append((int(round(x * Q)), int(round(y * Q)), c, int((pop or 0) // 10), nb))
    print("Klassen:", dict(stats))
    # Suchliste: Städte, Großstädte und größere Dörfer der ganzen Welt (Name → Lage)
    search = []
    for x, y, cls, pop, name in rows:
        if not name or x is None or y is None:
            continue
        c = CLASSES.get(cls or "", 1)
        if c >= 2 or (pop or 0) >= 1000:
            search.append((search_key(name), name.replace("\t", " ").replace("\n", " "), y, x, c, pop or 0))
    search.sort()
    import zstandard as _z
    txt = "".join(f"{k}\t{n}\t{la:.4f}\t{lo:.4f}\t{c}\t{p}\n" for k, n, la, lo, c, p in search).encode("utf-8")
    os.makedirs(a.out, exist_ok=True)
    with open(os.path.join(a.out, "places_search.zst"), "wb") as f:
        f.write(_z.ZstdCompressor(level=19).compress(txt))
    print(f"Suchliste: {len(search)} Orte, {os.path.getsize(os.path.join(a.out, 'places_search.zst')) / 1e6:.1f} MB")
    cctx = zstandard.ZstdCompressor(level=19)
    blobs = []
    for (tx, ty), pts in sorted(tiles.items()):
        pts.sort()
        buf = bytearray(varint(len(pts)))
        px, py = int(tx * Q), int(ty * Q)
        for x, y, c, p, nb in pts:
            buf += varint(zz(x - px)) + varint(zz(y - py)) + bytes([c]) + varint(p) + bytes([len(nb)]) + nb
            px, py = x, y
        blobs.append((tx, ty, cctx.compress(bytes(buf))))
    os.makedirs(a.out, exist_ok=True)
    head = 20 + 20 * len(blobs)
    with open(os.path.join(a.out, "settlements.bin"), "wb") as f:
        f.write(b"WGST" + struct.pack("<IIff", 2, len(blobs), 1.0, Q))
        off = head
        for tx, ty, b in blobs:
            f.write(struct.pack("<iiQI", tx, ty, off, len(b)))
            off += len(b)
        for _, _, b in blobs:
            f.write(b)
    size = os.path.getsize(os.path.join(a.out, "settlements.bin"))
    with open(os.path.join(a.out, "settlements_info.json"), "w") as f:
        json.dump({"overture": rel, "tiles": len(blobs), "places": len(rows), "bytes": size,
                   "attribution": "© OpenStreetMap-Mitwirkende (ODbL), Overture Maps Foundation"}, f, indent=1)
    print(f"settlements.bin: {size / 1e6:.1f} MB, {len(blobs)} Kacheln")


if __name__ == "__main__":
    main()
