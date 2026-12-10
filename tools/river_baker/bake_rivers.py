#!/usr/bin/env python3
"""Flüsse für WorldGame backen: RiverATLAS (HydroATLAS, CC-BY 4.0) → rivers.bin (Release "river-data").

Nur Flüsse ab MIN_UPLAND km² Einzugsgebiet (keine Bäche). Jede Linie läuft flussabwärts
(Richtung Meer bzw. abflussloser See); Breite und Tiefe aus dem mittleren Abfluss geschätzt.

Ausgabe: "WGRV", u32 Version, u32 Anzahl Kacheln, f32 Kachelgröße (1°), dann je Kachel
(i32 tx, i32 ty, u64 Versatz, u32 Größe) und die zstd-gepackten Kacheln. Eine Kachel:
  u32 Linien; je Linie: u32 id, u32 nachId (0 = Mündung), u16 Breite (m), u16 Tiefe (cm),
  u8 Merkmale (1 = abflusslos), u16 Punkte, dann je Punkt i32-Deltas in 1e-6° (Länge, Breite) –
  der erste relativ zur Kachelecke (Süd-West) – und i16 Wasserspiegel (echte Meter über NN).

Wasserspiegel: aus der tiefsten Höhe jedes Einzugsgebiets (RiverATLAS ele_mt_cmn) über das ganze
Netz von der Quelle zur Mündung so berechnet, dass er nie flussabwärts steigt.
"""
import argparse, glob, json, math, os, struct, sys
from collections import defaultdict

MIN_UPLAND = 1000.0   # km² – Iller/Schussen-Größe; kleinere Gewässer sind Bäche
TILE = 1.0


def width_depth(q):
    """Hydraulische Geometrie (typische Faustformeln): Breite ~ Q^0,5, Tiefe ~ Q^0,35."""
    q = max(q, 0.5)
    w = min(max(5.0 * math.sqrt(q), 8.0), 2500.0)
    d = min(max(0.35 * q ** 0.35, 0.8), 30.0)
    return w, d


def find_field(defn, name):
    for i in range(defn.GetFieldCount()):
        if defn.GetFieldDefn(i).GetName().upper() == name:
            return defn.GetFieldDefn(i).GetName()
    return None


def read_reaches(paths):
    from osgeo import ogr
    reaches = {}
    for p in paths:
        ds = ogr.Open(p)
        if ds is None:
            print("kann nicht öffnen:", p); continue
        for li in range(ds.GetLayerCount()):
            lay = ds.GetLayer(li)
            d = lay.GetLayerDefn()
            f_id, f_next, f_up = find_field(d, "HYRIV_ID"), find_field(d, "NEXT_DOWN"), find_field(d, "UPLAND_SKM")
            f_q, f_endo = find_field(d, "DIS_AV_CMS"), find_field(d, "ENDORHEIC")
            f_emin, f_eavg = find_field(d, "ELE_MT_CMN"), find_field(d, "ELE_MT_CAV")
            if li == 0 and p == paths[0]:
                print("Felder:", ", ".join(d.GetFieldDefn(i).GetName() for i in range(min(d.GetFieldCount(), 40))), "…")
            if not (f_id and f_next and f_up):
                print("Ebene ohne Flussfelder:", p, lay.GetName()); continue
            if f_q is None:
                f_q = find_field(d, "DIS_M3_PYR")
            lay.SetAttributeFilter(f"{f_up} >= {MIN_UPLAND}")
            n = 0
            for ft in lay:
                g = ft.GetGeometryRef()
                if g is None:
                    continue
                pts = []
                gs = [g.GetGeometryRef(k) for k in range(g.GetGeometryCount())] if g.GetGeometryCount() > 0 else [g]
                for s in gs:
                    for k in range(s.GetPointCount()):
                        x, y = s.GetX(k), s.GetY(k)
                        if not pts or pts[-1] != (x, y):
                            pts.append((x, y))
                if len(pts) < 2:
                    continue
                rid = int(ft.GetField(f_id))
                reaches[rid] = {
                    "next": int(ft.GetField(f_next) or 0),
                    "q": float(ft.GetField(f_q) or 0.0) if f_q else 0.0,
                    "up": float(ft.GetField(f_up) or 0.0),
                    "endo": int(ft.GetField(f_endo) or 0) if f_endo else 0,
                    "emin": float(ft.GetField(f_emin)) if f_emin and ft.GetField(f_emin) is not None else None,
                    "eavg": float(ft.GetField(f_eavg)) if f_eavg and ft.GetField(f_eavg) is not None else None,
                    "pts": pts,
                }
                n += 1
            print(f"{os.path.basename(p)} / {lay.GetName()}: {n} Abschnitte")
    return reaches


def orient(reaches):
    """Jede Linie flussabwärts: das Ende, das näher am nächsten Abschnitt liegt, ist die Mündung."""
    def d2(a, b):
        return (a[0] - b[0]) ** 2 + (a[1] - b[1]) ** 2
    flipped = kept = unknown = 0
    for r in reaches.values():
        nx = reaches.get(r["next"])
        if nx is None:
            unknown += 1
            continue
        p0, p1 = r["pts"][0], r["pts"][-1]
        best_end = min(d2(p1, nx["pts"][0]), d2(p1, nx["pts"][-1]))
        best_start = min(d2(p0, nx["pts"][0]), d2(p0, nx["pts"][-1]))
        if best_start < best_end:
            r["pts"].reverse(); flipped += 1
        else:
            kept += 1
    # Mündungen ohne Nachfolger: so drehen wie die Mehrheit (HydroRIVERS ist talwärts digitalisiert)
    print(f"Richtung: {kept} passten, {flipped} gedreht, {unknown} Mündungen/ohne Nachfolger")
    if flipped > kept:
        print("WARNUNG: die meisten Linien liefen bergauf – Mündungslinien ebenfalls drehen")
        for r in reaches.values():
            if r["next"] not in reaches:
                r["pts"].reverse()


def levels(reaches):
    """Wasserspiegel je Punkt: nie flussabwärts steigend, über das ganze Netz (Quelle → Mündung)."""
    ups = defaultdict(list)
    for rid, r in reaches.items():
        if r["next"] in reaches:
            ups[r["next"]].append(rid)
    end = {}
    order, seen = [], set()
    # Reihenfolge: erst alle Zuflüsse, dann der Abschnitt (ohne Rekursion)
    for root in [rid for rid, r in reaches.items() if r["next"] not in reaches]:
        stack = [(root, False)]
        while stack:
            rid, done = stack.pop()
            if done:
                order.append(rid); continue
            if rid in seen:
                continue
            seen.add(rid)
            stack.append((rid, True))
            for u in ups[rid]:
                stack.append((u, False))
    missing = 0
    for rid in order:
        r = reaches[rid]
        own = r["emin"]
        if own is None or own < -500:
            missing += 1
            own = min((end[u] for u in ups[rid]), default=0.0)
        if ups[rid]:
            start = min(end[u] for u in ups[rid])
        else:
            avg = r["eavg"] if r["eavg"] is not None else own
            start = own + max(0.0, min(avg - own, 60.0)) * 0.5   # Quellabschnitt: etwas höher beginnen
        stop = min(own, start)
        end[rid] = stop
        pts = r["pts"]
        cum = [0.0]
        for k in range(1, len(pts)):
            cum.append(cum[-1] + math.hypot((pts[k][0] - pts[k - 1][0]) * math.cos(math.radians(pts[k][1])), pts[k][1] - pts[k - 1][1]))
        L = cum[-1] or 1.0
        r["lv"] = [start + (stop - start) * (c / L) for c in cum]
    for r in reaches.values():   # nicht erreicht (Zyklen o. ä.): flach
        if "lv" not in r:
            r["lv"] = [r["emin"] or 0.0] * len(r["pts"])
    print(f"Wasserspiegel: {len(order)} Abschnitte geordnet, {missing} ohne Höhenangabe")


def bake(a):
    paths = sorted(glob.glob(os.path.join(a.src, "**", "*.shp"), recursive=True))
    paths += sorted(glob.glob(os.path.join(a.src, "**", "*.gdb"), recursive=True))
    print("Quellen:", [os.path.basename(p) for p in paths])
    reaches = read_reaches(paths)
    print(f"{len(reaches)} Flussabschnitte ab {MIN_UPLAND:.0f} km²")
    if not reaches:
        sys.exit("keine Flüsse gefunden")
    orient(reaches)
    levels(reaches)
    tiles = defaultdict(list)
    total_km = 0.0
    for rid, r in reaches.items():
        pts = r["pts"]
        w, d = width_depth(r["q"])
        margin = w / 111000.0 + 0.01
        xs = [p[0] for p in pts]; ys = [p[1] for p in pts]
        tx0, tx1 = math.floor(min(xs) - margin), math.floor(max(xs) + margin)
        ty0, ty1 = math.floor(min(ys) - margin), math.floor(max(ys) + margin)
        for k in range(len(pts) - 1):
            dx = (pts[k + 1][0] - pts[k][0]) * 111.0 * math.cos(math.radians(pts[k][1])); dy = (pts[k + 1][1] - pts[k][1]) * 111.0
            total_km += math.hypot(dx, dy)
        nxt = r["next"] if r["next"] in reaches else 0
        for ty in range(ty0, ty1 + 1):
            for tx in range(tx0, tx1 + 1):
                tiles[(tx, ty)].append((rid, nxt, w, d, r["endo"], pts, r["lv"]))
    import zstandard
    cctx = zstandard.ZstdCompressor(level=19)
    blobs = []
    for (tx, ty), lines in sorted(tiles.items(), key=lambda t: (t[0][1], t[0][0])):
        buf = bytearray(struct.pack("<I", len(lines)))
        for rid, nxt, w, d, endo, pts, lv in lines:
            buf += struct.pack("<IIHHBH", rid & 0xFFFFFFFF, nxt & 0xFFFFFFFF, int(round(w)), int(round(d * 100)), 1 if endo else 0, min(len(pts), 65535))
            px, py = int(round(tx * 1e6)), int(round(ty * 1e6))
            for (x, y), h in zip(pts[:65535], lv[:65535]):
                ix, iy = int(round(x * 1e6)), int(round(y * 1e6))
                buf += struct.pack("<iih", ix - px, iy - py, max(-32000, min(32000, int(round(h)))))
                px, py = ix, iy
        blobs.append((tx, ty, cctx.compress(bytes(buf))))
    head = b"WGRV" + struct.pack("<IIf", 1, len(blobs), TILE)
    off = len(head) + 20 * len(blobs)
    os.makedirs(a.out, exist_ok=True)
    path = os.path.join(a.out, "rivers.bin")
    with open(path, "wb") as f:
        f.write(head)
        for tx, ty, b in blobs:
            f.write(struct.pack("<iiQI", tx, ty, off, len(b))); off += len(b)
        for _, _, b in blobs:
            f.write(b)
    size = os.path.getsize(path)
    print(f"rivers.bin: {len(blobs)} Kacheln, {len(reaches)} Abschnitte, {total_km:,.0f} km Fluss, {size / 1e6:.1f} MB")
    json.dump({"tiles": len(blobs), "reaches": len(reaches), "km": round(total_km), "bytes": size, "minUplandKm2": MIN_UPLAND},
              open(os.path.join(a.out, "rivers_info.json"), "w"))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", default="src")
    ap.add_argument("--out", default="out")
    bake(ap.parse_args())


if __name__ == "__main__":
    main()
