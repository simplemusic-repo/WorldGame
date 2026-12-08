#!/usr/bin/env python3
"""
WorldGame — World Baker v2
==========================

Erzeugt aus echten Geodaten eine möglichst kleine Fantasy-Erde ("was wäre,
wenn es nie Menschen gegeben hätte"). Gespeichert wird nur, was sich NICHT
im Spiel herleiten lässt. Alles andere (Strand, Fels, Almwiese, Schnee,
Meerestiefe, Gras, Bäume) erzeugt das Spiel zur Laufzeit.

Quellen (alle frei):
  * Höhen:   NOAA ETOPO 2022, 60 arc-second, Ice Surface
  * Klima:   Beck et al. (2023) Köppen-Geiger 1991–2020, figshare 21789074
  * Wasser:  Natural Earth 10m (Ozean, Seen ohne Stauseen, Flüsse ohne Kanäle)
  * Vegetation: Hengl et al. (2018) potenzielle natürliche Vegetation, 1 km
             (Vegetation ohne menschlichen Einfluss), Gletscher aus Natural Earth

Aufruf:
  python bake.py --data data --out out              (echte Daten, ~20 min)
  python bake.py --synthetic --arcmin 10 --out out  (Schnelltest ohne Download)

-------------------------------------------------------------------------------
Dateiformat  world_<N>min.bin   (alles little-endian)
-------------------------------------------------------------------------------
Header (64 Byte):
  char[4] magic        "WGW2"
  u32     version      2
  u32     width        Zellen in Ost-West-Richtung (Länge -180 → +180)
  u32     height       Zellen in Nord-Süd-Richtung (Breite +90 → -90)
  u32     chunk        Zellen pro Chunk-Kante (ein Chunk = 4° × 4°)
  u32     chunks_x, chunks_y
  f32     cell_deg     Zellgröße in Grad
  u32     index_offset Offset der Chunk-Tabelle
  u32     climate_offset, climate_size   (zstd)
  u32     climate_w, climate_h
  u32     rivers_offset, rivers_size     (zstd)
  u32     ext_offset   Offset der Erweiterungs-Tabelle (0 = keine)

Erweiterungs-Tabelle (ältere Spielversionen ignorieren sie):
  u32 anzahl; je Eintrag 20 Byte: char[4] tag, u32 offset, u32 size, u32 w, u32 h
  "VEGE": natürliche Vegetation (zstd, w × h Bytes, 4 Bogenminuten, wie Klima ausgerichtet)
  "TREE": echte Wälder heute (zstd, w × h Bytes, 2 Bogenminuten): obere 4 Bit = Baumbedeckung
          0…15 (≈ 0…100 %), untere 4 Bit = Anteil Nadelbäume 0…15
          Quelle: EarthEnv Global 1-km Consensus Land Cover (Tuanmu & Jetz 2014, CC BY-NC 4.0),
          Klassen 1–4 (Nadelbäume, immergrüne / sommergrüne Laubbäume, Misch-/sonstige Bäume)
  "DPTH": Meerestiefe (zstd, w × h Bytes, 4 Bogenminuten): Tiefe = (code/255)² × 6000 m,
          0 = kein Meer. Flachwasser an Küsten ist dadurch fein abgestuft.
     0 Wasser  1 Eis  2 Tundra  3 Nadelwald  4 Mischwald  5 Laubwald
     6 Gemäßigter Regenwald  7 Hartlaub/Mediterran  8 Grasland/Steppe
     9 Savanne  10 Trockenbusch  11 Wüste  12 Trop. Regenwald
     13 Trop. Trockenwald  14 Lichter Wald

Zelle (row, col): Mittelpunkt bei
  lon = -180 + (col + 0.5) * cell_deg,  lat = 90 - (row + 0.5) * cell_deg

Chunk-Tabelle: chunks_y × chunks_x Einträge {u32 offset, u32 size}, zeilenweise
  ab Nordwest. size == 0  →  Chunk ist komplett Ozean (Wasser, Höhe 0 m).

Chunk-Inhalt (ein zstd-Frame, entpackt N = chunk² Zellen, zeilenweise):
  u8[N]    low bytes   der Residuen
  u8[N]    high bytes  der Residuen
  u8[N/8]  Wasser-Bits (1 = Wasser), np.packbits-Reihenfolge (erste Zelle = MSB)

  Residuum = zigzag(code - pred), zigzag(r) = (r << 1) ^ (r >> 31)
  pred (MED-Prädiktor, wie JPEG-LS) mit a = links, b = oben, c = oben-links:
     Zeile 0: pred = a ; Spalte 0: pred = b ; Zelle (0,0): pred = 0
     sonst:   c >= max(a,b) → min(a,b);  c <= min(a,b) → max(a,b);  sonst a+b-c

  code → Höhe (Meter) über Segmente (lo, hi, step); code zählt fortlaufend:
     [-500,0) 5 m | [0,200) 2 m | [200,1000) 5 m | [1000,3000) 10 m | [3000,9000) 25 m
  Wasser + Höhe 0 = Ozean. Wasser + andere Höhe = See (flacher Wasserspiegel).
  Land darf unter 0 m liegen (Totes Meer, Senken).

Klima (zstd, climate_w × climate_h Bytes, gleiche Ausrichtung, 0.25°):
  0 Ozean  1 Eis  2 Tundra  3 Borealer Wald  4 Gemäßigt  5 Mediterran
  6 Steppe 7 Wüste  8 Savanne  9 Regenwald

Flüsse (zstd):
  u32 anzahl; je Fluss: u8 scalerank (0 = größter), varint punkte,
  dann punkte × (zigzag-varint dlon, zigzag-varint dlat) in 1/120°,
  erster Punkt absolut ab (-180°, -90°).
"""

import argparse
import glob
import json
import os
import struct
import sys
import time
import urllib.request
import zipfile
from multiprocessing import Pool

import numpy as np
import zstandard as zstd
from scipy import ndimage

# rasterio erst bei Bedarf (für --synthetic ebenfalls benötigt)
import rasterio
from rasterio.features import rasterize
from rasterio.transform import from_origin
from rasterio.warp import Resampling, reproject

# ─────────────────────────────────────────────────────────────────────────────
#  Konstanten
# ─────────────────────────────────────────────────────────────────────────────

ETOPO_URLS = [
    "https://www.ngdc.noaa.gov/thredds/fileServer/global/ETOPO2022/60s/"
    "60s_surface_elev_gtif/ETOPO_2022_v1_60s_N90W180_surface.tif",
    "https://www.ngdc.noaa.gov/mgg/global/relief/ETOPO2022/data/60s/"
    "60s_surface_elev_gtif/ETOPO_2022_v1_60s_N90W180_surface.tif",
]
KOPPEN_FIGSHARE_ARTICLE = 21789074
NE_BASE = ("https://raw.githubusercontent.com/nvkelso/"
           "natural-earth-vector/master/geojson/")
UA = {"User-Agent": "WorldGame-Baker/2.0 (github.com/simplemusic-repo/WorldGame)"}

PNV_DATAVERSE_DOI = "doi:10.7910/DVN/QQHCIK"
VEG_ARCMIN = 4
DEPTH_ARCMIN = 4          # Raster der Meerestiefe (wie Vegetation; spart Platz)
DEPTH_MAX_M = 6000.0
_BATHY = None

CHUNK_DEG = 4
CLIMATE_DEG = 0.25
OCEAN_DIST_CELLS = 1          # Land so nah am Ozean wird mind. 1 m hoch
INLAND_SEA_MIN_KM2 = 50_000   # abflusslose Becken < -30 m ab dieser Fläche = See

HEIGHT_SEGMENTS = [(-500, 0, 5), (0, 200, 2), (200, 1000, 5),
                   (1000, 3000, 10), (3000, 9000, 25)]

CLIMATE_NAMES = ["Ozean", "Eis", "Tundra", "Boreal", "Gemäßigt",
                 "Mediterran", "Steppe", "Wüste", "Savanne", "Regenwald"]

# Köppen-Geiger (Beck V2, 1..30) → Fantasy-Klimazone
_K = {1: 9, 2: 9, 3: 8,                     # Af Am Aw
      4: 7, 5: 7, 6: 6, 7: 6,               # BWh BWk BSh BSk
      8: 5, 9: 5, 10: 5,                    # Cs*
      11: 4, 12: 4, 13: 4, 14: 4, 15: 4, 16: 4,   # Cw* Cf*
      17: 4, 18: 4, 19: 3, 20: 3,           # Ds*
      21: 4, 22: 4, 23: 3, 24: 3,           # Dw*
      25: 4, 26: 4, 27: 3, 28: 3,           # Df*
      29: 2, 30: 1}                         # ET EF
KOPPEN_LUT = np.zeros(256, np.uint8)
for k, v in _K.items():
    KOPPEN_LUT[k] = v


VEG_NAMES = ["Wasser", "Eis", "Tundra", "Nadelwald", "Mischwald", "Laubwald",
             "Gem. Regenwald", "Mediterran", "Grasland", "Savanne", "Trockenbusch",
             "Wüste", "Trop. Regenwald", "Trop. Trockenwald", "Lichter Wald"]

# Hengl et al. 2018 (BIOME 6000) → Fantasy-Vegetation. Unbekannte Werte
# fallen auf die Köppen-Ableitung zurück (siehe build_vegetation).
_PNV = {1: 12, 2: 12, 3: 13, 4: 4, 7: 6, 8: 3, 9: 4, 13: 5, 14: 3, 15: 3,
        16: 7, 17: 14, 18: 9, 20: 10, 22: 8, 27: 11, 28: 2, 30: 2, 31: 2, 32: 2}
PNV_LUT = np.full(256, 255, np.uint8)
for k, v in _PNV.items():
    PNV_LUT[k] = v
# Klimazone (1..9) → Vegetation, als Rückfall
CLIMATE_TO_VEG = np.array([0, 1, 2, 3, 5, 7, 8, 11, 9, 12], np.uint8)


def log(msg):
    print(f"[{time.strftime('%H:%M:%S')}] {msg}", flush=True)


# ─────────────────────────────────────────────────────────────────────────────
#  Höhen-Codierung
# ─────────────────────────────────────────────────────────────────────────────

def _build_height_luts():
    dec = []
    for lo, hi, step in HEIGHT_SEGMENTS:
        dec.extend(range(lo, hi, step))
    dec = np.array(dec, np.int32)                 # code → Meter
    meters = np.arange(-500, 9000, dtype=np.int32)
    enc = np.searchsorted(dec, meters, side="right") - 1   # floor-Code
    # zum nächstgelegenen Code runden
    nxt = np.minimum(enc + 1, len(dec) - 1)
    better = np.abs(dec[nxt] - meters) < np.abs(dec[enc] - meters)
    enc = np.where(better, nxt, enc).astype(np.uint16)
    return enc, dec


HEIGHT_ENC, HEIGHT_DEC = _build_height_luts()
CODE_SEA_LEVEL = int(HEIGHT_ENC[500])            # Code für 0 m


def height_to_code(h):
    hi = np.clip(np.rint(h), -500, 8999).astype(np.int32) + 500
    return HEIGHT_ENC[hi]


# ─────────────────────────────────────────────────────────────────────────────
#  Prädiktion / Chunk-Codierung
# ─────────────────────────────────────────────────────────────────────────────

def med_residual(x):
    x = x.astype(np.int32)
    a = np.zeros_like(x); a[:, 1:] = x[:, :-1]
    b = np.zeros_like(x); b[1:, :] = x[:-1, :]
    c = np.zeros_like(x); c[1:, 1:] = x[:-1, :-1]
    mx, mn = np.maximum(a, b), np.minimum(a, b)
    p = np.where(c >= mx, mn, np.where(c <= mn, mx, a + b - c))
    p[0, :] = a[0, :]
    p[:, 0] = b[:, 0]
    p[0, 0] = 0
    r = x - p
    return ((r << 1) ^ (r >> 31)).astype(np.uint32)


def decode_chunk(payload, n):
    """Referenz-Decoder (langsam, nur zur Prüfung). Liefert codes, water."""
    N = n * n
    raw = np.frombuffer(payload, np.uint8)
    z = raw[:N].astype(np.uint32) | (raw[N:2 * N].astype(np.uint32) << 8)
    r = ((z >> 1).astype(np.int64) ^ -(z & 1).astype(np.int64)).reshape(n, n)
    water = np.unpackbits(raw[2 * N:2 * N + N // 8 + (1 if N % 8 else 0)])[:N]
    x = np.zeros((n, n), np.int64)
    for i in range(n):
        for j in range(n):
            if i == 0 and j == 0:
                p = 0
            elif i == 0:
                p = x[0, j - 1]
            elif j == 0:
                p = x[i - 1, 0]
            else:
                a, b, c = x[i, j - 1], x[i - 1, j], x[i - 1, j - 1]
                if c >= max(a, b):
                    p = min(a, b)
                elif c <= min(a, b):
                    p = max(a, b)
                else:
                    p = a + b - c
            x[i, j] = p + r[i, j]
    return x, water.reshape(n, n).astype(bool)


_G = {}   # globale Arrays für Worker (per fork geteilt)


def _encode_chunk_row(cy):
    codes, water, n, cx_count = _G["codes"], _G["water"], _G["n"], _G["cx"]
    cctx = zstd.ZstdCompressor(level=19)
    out = []
    for cx in range(cx_count):
        cc = codes[cy * n:(cy + 1) * n, cx * n:(cx + 1) * n]
        ww = water[cy * n:(cy + 1) * n, cx * n:(cx + 1) * n]
        if ww.all() and (cc == CODE_SEA_LEVEL).all():
            out.append(b"")
            continue
        z = med_residual(cc)
        if z.max() > 0xFFFF:
            raise ValueError("Residuum zu groß")
        payload = ((z & 0xFF).astype(np.uint8).tobytes()
                   + (z >> 8).astype(np.uint8).tobytes()
                   + np.packbits(ww.ravel()).tobytes())
        out.append(cctx.compress(payload))
    return cy, out


# ─────────────────────────────────────────────────────────────────────────────
#  Downloads
# ─────────────────────────────────────────────────────────────────────────────

def download(url, path, retries=3):
    if os.path.exists(path) and os.path.getsize(path) > 0:
        log(f"  Cache: {os.path.basename(path)}")
        return path
    tmp = path + ".part"
    for attempt in range(1, retries + 1):
        try:
            log(f"  Lade {url}")
            req = urllib.request.Request(url, headers=UA)
            with urllib.request.urlopen(req, timeout=120) as r, open(tmp, "wb") as f:
                total = 0
                while True:
                    buf = r.read(1 << 20)
                    if not buf:
                        break
                    f.write(buf)
                    total += len(buf)
            os.replace(tmp, path)
            log(f"  fertig: {total / 1e6:.1f} MB")
            return path
        except Exception as e:
            log(f"  Fehler (Versuch {attempt}): {e}")
            time.sleep(5 * attempt)
    raise RuntimeError(f"Download fehlgeschlagen: {url}")


def fetch_etopo(data_dir):
    path = os.path.join(data_dir, "etopo_60s_surface.tif")
    if os.path.exists(path):
        return path
    for url in ETOPO_URLS:
        try:
            return download(url, path)
        except RuntimeError:
            continue
    raise RuntimeError("ETOPO 2022 konnte von keiner Adresse geladen werden")


def fetch_koppen(data_dir):
    out = os.path.join(data_dir, "koppen_1991_2020.tif")
    if os.path.exists(out):
        return out
    zpath = os.path.join(data_dir, "koppen_geiger_tif.zip")
    if not os.path.exists(zpath):
        req = urllib.request.Request(
            f"https://api.figshare.com/v2/articles/{KOPPEN_FIGSHARE_ARTICLE}", headers=UA)
        meta = json.load(urllib.request.urlopen(req, timeout=60))
        files = {f["name"]: f["download_url"] for f in meta["files"]}
        log(f"  figshare-Dateien: {list(files)}")
        download(files["koppen_geiger_tif.zip"], zpath)
    with zipfile.ZipFile(zpath) as z:
        names = z.namelist()
        legend = [n for n in names if n.endswith("legend.txt")]
        if legend:
            log("  Köppen-Legende:\n" + z.read(legend[0]).decode("utf-8", "replace"))
        cands = [n for n in names if "1991_2020" in n and n.endswith(".tif")]
        # 0.1° reicht für ein 0.25°-Klimaraster und ist klein
        pick = next((n for n in cands if "0p1" in n), None) or sorted(cands)[0]
        log(f"  verwende {pick}")
        with z.open(pick) as src, open(out, "wb") as dst:
            dst.write(src.read())
    return out


def fetch_pnv(data_dir):
    """Potenzielle natürliche Vegetation (Hengl 2018) von Harvard Dataverse.
    Gibt None zurück, wenn es nicht klappt (dann Köppen-Rückfall)."""
    out = os.path.join(data_dir, "pnv_biome.tif")
    if os.path.exists(out):
        return out
    try:
        url = ("https://dataverse.harvard.edu/api/datasets/:persistentId/"
               f"?persistentId={PNV_DATAVERSE_DOI}")
        meta = json.load(urllib.request.urlopen(urllib.request.Request(url, headers=UA), timeout=60))
        files = [f["dataFile"] for f in meta["data"]["latestVersion"]["files"]]
        log("  PNV-Dateien: " + ", ".join(f["filename"] for f in files))
        cands = [f for f in files if "biome" in f["filename"].lower()
                 and f["filename"].lower().endswith(".tif")]
        # harte Klassen-Karte bevorzugen (nicht Wahrscheinlichkeiten je Biom)
        cands.sort(key=lambda f: (("type" not in f["filename"]) + ("_c_" not in f["filename"]),
                                  f.get("filesize", 0)))
        if not cands:
            raise RuntimeError("keine Biom-Karte gefunden")
        pick = cands[0]
        log(f"  verwende {pick['filename']}")
        return download(f"https://dataverse.harvard.edu/api/access/datafile/{pick['id']}", out)
    except Exception as e:
        log(f"  PNV nicht verfügbar ({e}) – Vegetation wird aus dem Klima abgeleitet")
        return None


TREE_ARCMIN = 2
TREE_URL = "https://data.earthenv.org/consensus_landcover/without_DISCover/Consensus_reduced_class_{}.tif"


def fetch_trees(data_dir):
    """Baumbedeckung (EarthEnv, 1 km) – None, wenn der Download scheitert."""
    paths = []
    try:
        for c in (1, 2, 3, 4):
            out = os.path.join(data_dir, f"trees_class_{c}.tif")
            if not os.path.exists(out):
                download(TREE_URL.format(c), out)
            paths.append(out)
        return paths
    except Exception as e:
        log(f"  Baumdaten nicht verfügbar ({e}) – Bäume nach Vegetation")
        return None


def build_trees(paths):
    """Wälder: Bedeckung und Nadelbaum-Anteil je 2-Bogenminuten-Zelle (1 Byte)."""
    deg = TREE_ARCMIN / 60.0
    W, H = int(round(360 / deg)), int(round(180 / deg))
    tr = from_origin(-180, 90, deg, deg)
    cls = [warp_to(p, (H, W), tr, Resampling.average, np.float32) for p in paths]
    needle, ebroad, dbroad, mixed = cls
    total = np.clip(needle + ebroad + dbroad + mixed, 0, 100)
    share = (needle + 0.5 * mixed) / np.maximum(total, 1e-3)
    cover4 = np.clip(np.rint(total / 100.0 * 15), 0, 15).astype(np.uint8)
    share4 = np.clip(np.rint(share * 15), 0, 15).astype(np.uint8)
    code = (cover4 << 4) | np.where(cover4 > 0, share4, 0).astype(np.uint8)
    log(f"Wälder {W}×{H} ({TREE_ARCMIN} Bogenminuten), bewaldet: {(cover4 >= 4).mean() * 100:.1f} %")
    return code.astype(np.uint8)


def fetch_natural_earth(data_dir):
    paths = {}
    for name in ["ne_10m_ocean", "ne_10m_lakes", "ne_10m_rivers_lake_centerlines",
                 "ne_10m_glaciated_areas"]:
        paths[name] = download(NE_BASE + name + ".geojson",
                               os.path.join(data_dir, name + ".geojson"))
    return paths


# ─────────────────────────────────────────────────────────────────────────────
#  Synthetische Testdaten (für schnelle lokale Tests ohne NOAA/figshare)
# ─────────────────────────────────────────────────────────────────────────────

def make_synthetic(data_dir, ne_ocean_path):
    log("Erzeuge synthetische ETOPO/Köppen-Daten (nur Test!)")
    W, H, d = 3600, 1800, 0.1
    tr = from_origin(-180, 90, d, d)
    ocean = load_mask(ne_ocean_path, (H, W), tr)
    rng = np.random.default_rng(1)
    noise = ndimage.gaussian_filter(rng.standard_normal((H, W)), 12) * 4000
    dist = ndimage.distance_transform_edt(~ocean)
    elev = np.where(ocean, -3000.0, np.clip(dist * 8 + noise, 1, 6000)).astype(np.float32)
    lat = 90 - (np.arange(H) + 0.5) * d
    band = np.abs(lat)[:, None].repeat(W, 1)
    kop = np.select([band < 10, band < 20, band < 30, band < 40, band < 55, band < 66, band < 75],
                    [1, 3, 4, 8, 15, 27, 29], 30).astype(np.uint8)
    kop[ocean] = 0
    prof = dict(driver="GTiff", width=W, height=H, count=1, crs="EPSG:4326", transform=tr)
    ep = os.path.join(data_dir, "synthetic_etopo.tif")
    kp = os.path.join(data_dir, "synthetic_koppen.tif")
    with rasterio.open(ep, "w", dtype="float32", **prof) as f:
        f.write(elev, 1)
    with rasterio.open(kp, "w", dtype="uint8", **prof) as f:
        f.write(kop, 1)
    return ep, kp


# ─────────────────────────────────────────────────────────────────────────────
#  Rasterisierung
# ─────────────────────────────────────────────────────────────────────────────

def _geoms(path, keep=None):
    feats = json.load(open(path, encoding="utf-8"))["features"]
    for f in feats:
        if f.get("geometry") is None:
            continue
        if keep is None or keep(f["properties"]):
            yield f["geometry"], f["properties"]


def load_mask(path, shape, transform, keep=None, all_touched=False):
    shapes = [(g, 1) for g, _ in _geoms(path, keep)]
    return rasterize(shapes, out_shape=shape, transform=transform, fill=0,
                     all_touched=all_touched, dtype="uint8").astype(bool)


def warp_to(src_path, shape, transform, resampling, dtype):
    dst = np.zeros(shape, dtype)
    with rasterio.open(src_path) as src:
        log(f"  {os.path.basename(src_path)}: {src.width}×{src.height}, {src.crs}")
        reproject(source=rasterio.band(src, 1), destination=dst,
                  dst_transform=transform, dst_crs="EPSG:4326",
                  resampling=resampling, num_threads=4)
    return dst


# ─────────────────────────────────────────────────────────────────────────────
#  Hauptschritte
# ─────────────────────────────────────────────────────────────────────────────

def build_base_grid(etopo_path, ne, arcmin):
    deg = arcmin / 60.0
    W, H = int(round(360 / deg)), int(round(180 / deg))
    tr = from_origin(-180, 90, deg, deg)
    log(f"Basisraster {W}×{H} ({arcmin} Bogenminute(n), ~{deg * 111.32:.2f} km)")

    log("Höhen einlesen")
    elev = warp_to(etopo_path, (H, W), tr, Resampling.average, np.float32)

    log("Ozean rasterisieren (Natural Earth)")
    ocean = load_mask(ne["ne_10m_ocean"], (H, W), tr)

    log("Seen rasterisieren (ohne Stauseen)")
    lake = load_mask(ne["ne_10m_lakes"], (H, W), tr,
                     keep=lambda p: p.get("featurecla") != "Reservoir") & ~ocean

    # Abflusslose Becken tief unter dem Meeresspiegel (Kaspisches Meer)
    cell_km2 = (deg * 111.32) ** 2 * np.cos(np.radians(90 - (np.arange(H) + 0.5) * deg))
    basin = (elev < -30) & ~ocean & ~lake
    lbl, n = ndimage.label(basin, structure=np.ones((3, 3)))
    if n:
        area = ndimage.sum(np.broadcast_to(cell_km2[:, None], (H, W)), lbl, np.arange(1, n + 1))
        big = np.flatnonzero(area >= INLAND_SEA_MIN_KM2) + 1
        if len(big):
            log(f"  {len(big)} Binnenmeer(e) erkannt, Fläche: {[int(a) for a in area[big - 1]]} km²")
            lake |= np.isin(lbl, big)
    del lbl, basin

    log("Seespiegel bestimmen (Median des Ufers)")
    llbl, nl = ndimage.label(lake, structure=np.ones((3, 3)))
    if nl:
        shore = ndimage.binary_dilation(lake, np.ones((3, 3))) & ~lake & ~ocean
        shore_lbl = np.where(shore, ndimage.maximum_filter(llbl, size=3), 0)
        levels = np.asarray(ndimage.median(elev, shore_lbl, np.arange(1, nl + 1)), np.float64)
        means = np.asarray(ndimage.mean(elev, llbl, np.arange(1, nl + 1)), np.float64)
        levels = np.where(np.isfinite(levels), levels, means)
        lut = np.concatenate([[0.0], levels]).astype(np.float32)
        elev = np.where(lake, lut[llbl], elev)
        log(f"  {nl} Seen")
    del llbl

    # Küsten-Interpretation: Land direkt am Meer liegt nie unter Wasser
    near = ndimage.binary_dilation(ocean, np.ones((3, 3)), iterations=OCEAN_DIST_CELLS)
    elev = np.where(near & ~ocean & ~lake & (elev < 1), 1.0, elev)
    # Meerestiefe merken, bevor das Meer auf 0 gesetzt wird (eigene Erweiterung)
    global _BATHY
    _BATHY = np.where(ocean, np.clip(-elev, 0.5, DEPTH_MAX_M), 0.0).astype(np.float32)
    elev = np.where(ocean, 0.0, elev).astype(np.float32)

    water = ocean | lake
    log(f"  Land: {100 * (~water).mean():.1f} %  Ozean: {100 * ocean.mean():.1f} %  "
        f"Seen: {100 * lake.mean():.2f} %")
    return elev, water, ocean


def downsample2(elev, water, ocean):
    H, W = elev.shape
    e = elev.reshape(H // 2, 2, W // 2, 2)
    w = water.reshape(H // 2, 2, W // 2, 2)
    o = ocean.reshape(H // 2, 2, W // 2, 2)
    nw = w.sum((1, 3))
    nl = 4 - nw
    sw = (e * w).sum((1, 3))
    sl = (e * ~w).sum((1, 3))
    water2 = nw >= 2
    ocean2 = o.sum((1, 3)) >= 2
    elev2 = np.where(water2, sw / np.maximum(nw, 1), sl / np.maximum(nl, 1))
    elev2 = np.where(ocean2, 0.0, elev2)
    water2 |= ocean2
    return elev2.astype(np.float32), water2, ocean2


def coarse_land(ocean_base, H, W):
    """Land-Maske auf einem gröberen Raster (H × W), Abtastung an den Zellmitten
    mit 3 × 3 Unterpunkten → robust für beliebige Größenverhältnisse."""
    hb, wb = ocean_base.shape
    acc = np.zeros((H, W), np.float32)
    for fy in (0.17, 0.5, 0.83):
        r = np.minimum(((np.arange(H) + fy) * hb / H).astype(int), hb - 1)
        for fx in (0.17, 0.5, 0.83):
            c = np.minimum(((np.arange(W) + fx) * wb / W).astype(int), wb - 1)
            acc += ~ocean_base[r[:, None], c[None, :]]
    return acc / 9.0


def build_climate(koppen_path, ocean_base):
    W, H = int(360 / CLIMATE_DEG), int(180 / CLIMATE_DEG)
    tr = from_origin(-180, 90, CLIMATE_DEG, CLIMATE_DEG)
    log(f"Klima {W}×{H} ({CLIMATE_DEG}°)")
    kop = warp_to(koppen_path, (H, W), tr, Resampling.mode, np.uint8)
    zone = KOPPEN_LUT[kop]
    land = coarse_land(ocean_base, H, W) > 0.001
    missing = land & (zone == 0)
    if missing.any():
        idx = ndimage.distance_transform_edt(zone == 0, return_distances=False,
                                             return_indices=True)
        zone = np.where(missing, zone[idx[0], idx[1]], zone)
    zone[~land] = 0
    hist = np.bincount(zone[land], minlength=10)
    log("  " + ", ".join(f"{CLIMATE_NAMES[i]} {100 * hist[i] / max(land.sum(), 1):.1f}%"
                         for i in range(1, 10)))
    return zone.astype(np.uint8)


def build_vegetation(pnv_path, ne, climate, ocean_base):
    W, H = 360 * 60 // VEG_ARCMIN, 180 * 60 // VEG_ARCMIN
    deg = VEG_ARCMIN / 60.0
    tr = from_origin(-180, 90, deg, deg)
    log(f"Vegetation {W}×{H} ({VEG_ARCMIN} Bogenminuten)")
    land = coarse_land(ocean_base, H, W) > 0.5

    # Rückfall: aus den Klimazonen (0,25°) ableiten
    ci = np.minimum((np.arange(H) + 0.5) * deg / CLIMATE_DEG, climate.shape[0] - 1).astype(int)
    cj = np.minimum((np.arange(W) + 0.5) * deg / CLIMATE_DEG, climate.shape[1] - 1).astype(int)
    fallback = CLIMATE_TO_VEG[climate[ci[:, None], cj[None, :]]]

    veg = fallback.copy()
    if pnv_path:
        raw = warp_to(pnv_path, (H, W), tr, Resampling.mode, np.uint8)
        vals, cnt = np.unique(raw[land], return_counts=True)
        log("  PNV-Werte (Wert:Anteil%): " + ", ".join(
            f"{v}:{100 * c / cnt.sum():.1f}" for v, c in zip(vals, cnt) if c / cnt.sum() > 0.001))
        mapped = PNV_LUT[raw]
        unknown = set(int(v) for v in vals) - set(_PNV) - {0, 255}
        if unknown:
            log(f"  unbekannte PNV-Werte → Klima-Rückfall: {sorted(unknown)}")
        veg = np.where(mapped != 255, mapped, fallback)

    glacier = load_mask(ne["ne_10m_glaciated_areas"], (H, W), tr, all_touched=True)
    veg[glacier] = 1
    veg[~land] = 0
    missing = land & (veg == 0)
    veg[missing] = np.maximum(fallback[missing], 2)
    hist = np.bincount(veg[land], minlength=len(VEG_NAMES))
    log("  " + ", ".join(f"{VEG_NAMES[i]} {100 * hist[i] / land.sum():.1f}%"
                         for i in range(1, len(VEG_NAMES)) if hist[i]))
    return veg.astype(np.uint8)


def _varint(v, out):
    while True:
        b = v & 0x7F
        v >>= 7
        if v:
            out.append(b | 0x80)
        else:
            out.append(b)
            return


def build_rivers(path):
    keep = lambda p: p.get("featurecla") == "River"
    out = bytearray()
    count = 0
    lines = []
    for g, p in _geoms(path, keep):
        parts = g["coordinates"] if g["type"] == "MultiLineString" else [g["coordinates"]]
        for part in parts:
            q = []
            for lon, lat in part:
                pt = (int(round((lon + 180) * 120)), int(round((lat + 90) * 120)))
                if not q or q[-1] != pt:
                    q.append(pt)
            if len(q) >= 2:
                lines.append((int(p.get("scalerank") or 0), q))
    out += struct.pack("<I", len(lines))
    for rank, q in lines:
        out.append(min(rank, 255))
        _varint(len(q), out)
        px, py = 0, 0
        for x, y in q:
            for d in (x - px, y - py):
                _varint((d << 1) ^ (d >> 63) if d < 0 else d << 1, out)
            px, py = x, y
        count += len(q)
    log(f"Flüsse: {len(lines)} Linien, {count} Punkte")
    return bytes(out), lines


def build_depth(bathy, arcmin):
    """Meerestiefe auf DEPTH_ARCMIN verkleinern und als Wurzel-Code (u8) ablegen."""
    f = DEPTH_ARCMIN // arcmin
    H, W = bathy.shape
    b = bathy[:H // f * f, :W // f * f].reshape(H // f, f, W // f, f)
    sea = (b > 0).mean(axis=(1, 3))
    d = b.mean(axis=(1, 3)) / np.maximum(sea, 1e-6)          # mittlere Tiefe der Meeresanteile
    code = np.where(sea >= 0.25, np.clip(np.rint(np.sqrt(d / DEPTH_MAX_M) * 255), 1, 255), 0)
    # gröber abstufen (64 Stufen) → deutlich kleinere Datei, Übergänge bleiben weich (bilinear im Spiel)
    code = np.where(code > 0, np.maximum(np.rint(code / 4) * 4, 1), 0)
    log(f"Meerestiefe {W // f}×{H // f} ({DEPTH_ARCMIN} Bogenminuten)")
    return code.astype(np.uint8)


def write_world(path, elev, water, arcmin, climate, rivers_raw, workers, veg=None, depth=None, trees=None):
    deg = arcmin / 60.0
    H, W = elev.shape
    n = int(round(CHUNK_DEG / deg))
    cx, cy = W // n, H // n
    assert cx * n == W and cy * n == H
    codes = height_to_code(elev)
    _G.update(codes=codes, water=water, n=n, cx=cx)
    log(f"Codiere {cx}×{cy} Chunks à {n}×{n} Zellen ({workers} Prozesse)")
    t0 = time.time()
    rows = [None] * cy
    with Pool(workers) as pool:
        for row, blobs in pool.imap_unordered(_encode_chunk_row, range(cy)):
            rows[row] = blobs
    log(f"  fertig in {time.time() - t0:.0f} s")

    cctx = zstd.ZstdCompressor(level=19)
    clim_blob = cctx.compress(climate.tobytes())
    riv_blob = cctx.compress(rivers_raw)
    veg_blob = cctx.compress(veg.tobytes()) if veg is not None else b""
    dep_blob = cctx.compress(depth.tobytes()) if depth is not None else b""
    tree_blob = cctx.compress(trees.tobytes()) if trees is not None else b""

    hdr_size, idx_size = 64, cx * cy * 8
    pos = hdr_size + idx_size
    clim_off = pos; pos += len(clim_blob)
    riv_off = pos; pos += len(riv_blob)
    ext = b""
    ext_off = 0
    entries = []
    if veg is not None:
        veg_off = pos; pos += len(veg_blob)
        entries.append(struct.pack("<4sIIII", b"VEGE", veg_off, len(veg_blob), veg.shape[1], veg.shape[0]))
    if depth is not None:
        dep_off = pos; pos += len(dep_blob)
        entries.append(struct.pack("<4sIIII", b"DPTH", dep_off, len(dep_blob), depth.shape[1], depth.shape[0]))
    if trees is not None:
        tree_off = pos; pos += len(tree_blob)
        entries.append(struct.pack("<4sIIII", b"TREE", tree_off, len(tree_blob), trees.shape[1], trees.shape[0]))
    if entries:
        ext_off = pos
        ext = struct.pack("<I", len(entries)) + b"".join(entries)
        pos += len(ext)
    index = bytearray()
    for r in rows:
        for b in r:
            index += struct.pack("<II", pos if b else 0, len(b))
            pos += len(b)
    header = struct.pack("<4sIIIIIIfIIIIIIII", b"WGW2", 2, W, H, n, cx, cy, deg,
                         hdr_size, clim_off, len(clim_blob),
                         climate.shape[1], climate.shape[0],
                         riv_off, len(riv_blob), ext_off)
    assert len(header) == 64
    with open(path, "wb") as f:
        f.write(header)
        f.write(index)
        f.write(clim_blob)
        f.write(riv_blob)
        f.write(veg_blob)
        f.write(dep_blob)
        f.write(tree_blob)
        f.write(ext)
        for r in rows:
            for b in r:
                f.write(b)
    terrain = sum(len(b) for r in rows for b in r)
    stats = dict(file=os.path.basename(path), arcmin=arcmin, size=os.path.getsize(path),
                 terrain=terrain, climate=len(clim_blob), rivers=len(riv_blob), veg=len(veg_blob),
                 index=idx_size, chunks_ocean=sum(1 for r in rows for b in r if not b))
    log(f"  {stats['file']}: {stats['size'] / 1e6:.2f} MB  (Gelände {terrain / 1e6:.2f} MB, "
        f"Klima {len(clim_blob) / 1e3:.0f} KB, Flüsse {len(riv_blob) / 1e3:.0f} KB, "
        f"Meerestiefe {len(dep_blob) / 1e6:.2f} MB, Wälder {len(tree_blob) / 1e6:.2f} MB)")
    return stats, rows, codes, n


def verify(rows, codes, water, n, samples=12):
    log(f"Prüfe {samples} Chunks durch Zurückdecodieren")
    dctx = zstd.ZstdDecompressor()
    filled = [(y, x) for y, r in enumerate(rows) for x, b in enumerate(r) if b]
    rng = np.random.default_rng(0)
    for k in rng.choice(len(filled), size=min(samples, len(filled)), replace=False):
        y, x = filled[k]
        dec, wat = decode_chunk(dctx.decompress(rows[y][x]), n)
        assert np.array_equal(dec, codes[y * n:(y + 1) * n, x * n:(x + 1) * n]), (y, x)
        assert np.array_equal(wat, water[y * n:(y + 1) * n, x * n:(x + 1) * n]), (y, x)
    log("  OK — verlustfrei")


# ─────────────────────────────────────────────────────────────────────────────
#  Vorschau (so ungefähr interpretiert später auch das Spiel)
# ─────────────────────────────────────────────────────────────────────────────

CLIMATE_COLORS = np.array([
    (0, 0, 0), (236, 242, 248), (168, 170, 132), (52, 98, 66), (86, 146, 62),
    (156, 168, 84), (176, 184, 102), (230, 200, 140), (196, 176, 92), (34, 112, 50)],
    np.float32)


VEG_COLORS = np.array([
    (86, 146, 62), (236, 242, 248), (160, 166, 120), (48, 96, 64), (70, 128, 60),
    (92, 152, 60), (40, 110, 62), (150, 162, 80), (150, 184, 88), (196, 176, 92),
    (176, 160, 96), (230, 200, 140), (30, 110, 48), (120, 150, 64), (120, 160, 80),
    (126, 160, 96)], np.float32)


def render_preview(path, elev, water, ocean, climate, lines, lon0, lat0, deg, max_w, veg=None):
    from PIL import Image, ImageDraw
    H, W = elev.shape
    step = max(1, int(np.ceil(W / max_w)))
    e = elev[::step, ::step]
    w = water[::step, ::step]
    o = ocean[::step, ::step]
    h, wd = e.shape
    d = deg * step
    lat = lat0 - (np.arange(h) + 0.5) * d
    lon = lon0 + (np.arange(wd) + 0.5) * d

    ci = np.clip(((90 - lat) / CLIMATE_DEG).astype(int), 0, climate.shape[0] - 1)
    cj = np.clip(((lon + 180) / CLIMATE_DEG).astype(int), 0, climate.shape[1] - 1)
    zone = climate[ci[:, None], cj[None, :]]
    rgb = CLIMATE_COLORS[zone].copy()
    if veg is not None:
        vd = VEG_ARCMIN / 60.0
        vi = np.clip(((90 - lat) / vd).astype(int), 0, veg.shape[0] - 1)
        vj = np.clip(((lon + 180) / vd).astype(int), 0, veg.shape[1] - 1)
        rgb = VEG_COLORS[veg[vi[:, None], vj[None, :]]].copy()

    alat = np.abs(lat)[:, None]
    snow = np.interp(alat, [0, 30, 45, 60, 70, 90], [5000, 4600, 2900, 1500, 300, -100])
    tree = snow - 900
    km = d * 111.32 * 1000
    gy, gx = np.gradient(e, km)
    gx /= np.maximum(np.cos(np.radians(lat))[:, None], 0.05)
    slope = np.hypot(gx, gy) * step   # grob, nur für die Vorschau
    rgb[(e > tree) & (e <= snow)] = (126, 160, 96)       # Almwiese
    rgb[slope > 0.25] = (136, 128, 118)                   # Fels
    rgb[e > snow] = (244, 247, 250)                       # Schnee
    coast = ndimage.binary_dilation(o, np.ones((3, 3))) & ~w
    rgb[coast & (e < 15) & (zone >= 4)] = (232, 214, 160)  # Strand

    # Hillshade (Licht von Nordwest, leicht überzeichnet → Comic-Look)
    az, alt = np.radians(315), np.radians(40)
    sl = np.arctan(np.hypot(gx, gy) * 6)
    asp = np.arctan2(-gx, gy)
    shade = np.sin(alt) * np.cos(sl) + np.cos(alt) * np.sin(sl) * np.cos(az - asp)
    shade = np.clip(shade / np.sin(alt), 0.55, 1.25)
    rgb *= shade[..., None]

    # Ozean: Tiefe aus Küstenabstand interpretiert (wird nicht gespeichert)
    dist = ndimage.distance_transform_edt(o) * d * 111.32
    t = np.clip(dist / 150.0, 0, 1)[..., None]
    sea = (1 - t) * np.array((92, 186, 214)) + t * np.array((28, 78, 140))
    rgb = np.where(o[..., None], sea, rgb)
    rgb = np.where((w & ~o)[..., None], np.array((70, 150, 210)), rgb)

    img = Image.fromarray(np.clip(rgb, 0, 255).astype(np.uint8))
    draw = ImageDraw.Draw(img)
    for rank, q in lines:
        pts = [((x / 120 - 180 - lon0) / d, (lat0 - (y / 120 - 90)) / d) for x, y in q]
        if any(0 <= px < wd and 0 <= py < h for px, py in pts):
            width = 2 if rank <= 3 and wd > 1500 else 1
            draw.line(pts, fill=(70, 150, 210), width=width)
    img.save(path, optimize=True)
    log(f"Vorschau {path} ({wd}×{h})")


# ─────────────────────────────────────────────────────────────────────────────

def main():
    ap = argparse.ArgumentParser(description="WorldGame World Baker")
    ap.add_argument("--data", default="data")
    ap.add_argument("--out", default="out")
    ap.add_argument("--arcmin", type=int, default=1, help="Basisauflösung in Bogenminuten")
    ap.add_argument("--synthetic", action="store_true", help="Test ohne NOAA/figshare")
    ap.add_argument("--workers", type=int, default=os.cpu_count() or 2)
    args = ap.parse_args()
    os.makedirs(args.data, exist_ok=True)
    os.makedirs(args.out, exist_ok=True)
    t_start = time.time()

    log("Datenquellen")
    ne = fetch_natural_earth(args.data)
    if args.synthetic:
        etopo, koppen = make_synthetic(args.data, ne["ne_10m_ocean"])
    else:
        etopo = fetch_etopo(args.data)
        koppen = fetch_koppen(args.data)
    pnv = None if args.synthetic else fetch_pnv(args.data)

    elev, water, ocean = build_base_grid(etopo, ne, args.arcmin)
    climate = build_climate(koppen, ocean)
    rivers_raw, lines = build_rivers(ne["ne_10m_rivers_lake_centerlines"])
    veg = build_vegetation(pnv, ne, climate, ocean)
    depth = build_depth(_BATHY, args.arcmin) if _BATHY is not None else None
    tree_paths = None if args.synthetic else fetch_trees(args.data)
    trees = build_trees(tree_paths) if tree_paths else None

    results = []
    grids = [(args.arcmin, elev, water, ocean)]
    e2, w2, o2 = downsample2(elev, water, ocean)
    grids.append((args.arcmin * 2, e2, w2, o2))
    for am, e, w, o in grids:
        path = os.path.join(args.out, f"world_{am}min.bin")
        stats, rows, codes, n = write_world(path, e, w, am, climate, rivers_raw, args.workers, veg, depth, trees)
        verify(rows, codes, w, n)
        results.append(stats)

    deg = args.arcmin / 60.0
    render_preview(os.path.join(args.out, "preview_world.png"), e2, w2, o2, climate, lines,
                   -180, 90, deg * 2, 2160, veg)
    # Europa in voller Basisauflösung
    r0, r1 = int((90 - 62) / deg), int((90 - 34) / deg)
    c0, c1 = int((180 - 12) / deg), int((180 + 36) / deg)
    render_preview(os.path.join(args.out, "preview_europe.png"), elev[r0:r1, c0:c1],
                   water[r0:r1, c0:c1], ocean[r0:r1, c0:c1], climate, lines,
                   -12, 62, deg, 2880, veg)

    with open(os.path.join(args.out, "sizes.txt"), "w") as f:
        for s in results:
            f.write(f"{s['file']}: {s['size'] / 1e6:.2f} MB  "
                    f"(Gelände {s['terrain'] / 1e6:.2f} MB, Klima {s['climate'] / 1e3:.0f} KB, "
                    f"Flüsse {s['rivers'] / 1e3:.0f} KB, Vegetation {s['veg'] / 1e3:.0f} KB, reine Ozean-Chunks "
                    f"{s['chunks_ocean']})\n")
    log(open(os.path.join(args.out, "sizes.txt")).read())
    log(f"Gesamtdauer {(time.time() - t_start) / 60:.1f} min")


if __name__ == "__main__":
    main()
