#!/usr/bin/env python3
"""Kisten-Atlas aus den beiden gelieferten Kisten-Tilesets bauen.

  assets/skins/chest_tiles_single.jpg  – 8 Materialien × 8 Kacheln (Einzelkiste)
  assets/skins/chest_tiles_double.jpg  – 8 Materialien, je breite Flächen aus zwei Kacheln (Doppelkiste)
  →  assets/skins/chests.png  (2048 × 1024)

Atlas: links Einzelkisten (Zeile = Material, Spalte = Kachel, je 128 px),
rechts Doppelkisten je Zeile: Vorderseite (256), Deckel (256), Rückseite (256), Seite (128), Extra (128).
Der dunkle Streifen in der Mitte der breiten Flächen wird entfernt; das Schloss
(das über dem Streifen liegt) bleibt erhalten: nur Pixel in Hintergrundfarbe werden
aus den Nachbarn links und rechts ergänzt. Hintergrund am Rand wird mit Randfarbe gefüllt.
"""
import sys
import numpy as np
from PIL import Image

ROOT = sys.argv[1] if len(sys.argv) > 1 else "."


def segs(v, th=0.2):
    out, s = [], None
    for i, x in enumerate(v):
        if x > th and s is None:
            s = i
        if x <= th and s is not None:
            out.append((s, i)); s = None
    if s is not None:
        out.append((s, len(v)))
    return out


def load(name):
    a = np.asarray(Image.open(f"{ROOT}/assets/skins/{name}").convert("RGB")).astype(np.float32)
    bg = a[4:12, 4:12].reshape(-1, 3).mean(0)
    isbg = np.abs(a - bg).sum(2) < 48
    obj = ~isbg
    return a, isbg, segs(obj.mean(1)), segs(obj.mean(0))


def fill_outer(t, bgm):
    """Hintergrund, der mit dem Rand verbunden ist, mit der Farbe der Nachbarn füllen."""
    h, w = bgm.shape
    out = np.zeros_like(bgm)
    stack = [(y, x) for y in range(h) for x in (0, w - 1)] + [(y, x) for x in range(w) for y in (0, h - 1)]
    while stack:
        y, x = stack.pop()
        if y < 0 or x < 0 or y >= h or x >= w or out[y, x] or not bgm[y, x]:
            continue
        out[y, x] = True
        stack += [(y + 1, x), (y - 1, x), (y, x + 1), (y, x - 1)]
    t = t.copy(); bad = out.copy()
    for _ in range(200):
        if not bad.any():
            break
        acc = np.zeros_like(t); n = np.zeros(bad.shape, np.float32)
        good = ~bad
        for dy in (-1, 0, 1):
            for dx in (-1, 0, 1):
                g = np.roll(np.roll(good, dy, 0), dx, 1)
                acc += np.roll(np.roll(t, dy, 0), dx, 1) * g[..., None]
                n += g
        upd = bad & (n > 0)
        t[upd] = acc[upd] / n[upd][:, None]
        bad = bad & ~upd
    return t


def heal_gap(t, bgm, g0, g1, c0, c1):
    """Mittelstreifen: Zeilen ohne Schloss über die ganze Breite (mit Saum) glatt überbrücken,
    Zeilen mit Schloss nur dort, wo Hintergrund ist."""
    t = t.copy()
    h = t.shape[0]
    for y in range(h):
        row = bgm[y]
        lw = t[y, max(g0 - 14, 0):g0 - 2] @ np.array([0.30, 0.59, 0.11], np.float32)
        rw = t[y, g1 + 2:g1 + 14] @ np.array([0.30, 0.59, 0.11], np.float32)
        plain = len(lw) and len(rw) and lw.std() < 14 and rw.std() < 14 and abs(lw.mean() - rw.mean()) < 30
        if row[c0:c1].mean() > 0.8 and plain:   # glatte Fläche ohne Schloss: ganz überbrücken, keine Naht
            l, r = g0 - 2, g1 + 2
            cl = t[y, max(l - 2, 0):l + 1].mean(0); cr = t[y, r:min(r + 3, t.shape[1])].mean(0)
            for x in range(l + 1, r):
                k = (x - l) / (r - l)
                t[y, x] = cl * (1 - k) + cr * k
            bgm[y, l + 1:r] = False
            continue
        xs = [x for x in range(g0, g1) if row[x]]
        if not xs:
            continue
        # zusammenhängende Läufe einzeln überbrücken (ein Schlossbügel kann den Streifen teilen)
        runs, s = [], xs[0]
        for a, b in zip(xs, xs[1:] + [None]):
            if b != a + 1:
                runs.append((s, a)); s = b
        for a, b in runs:
            l, r = a - 1, b + 1
            while l > 0 and row[l]: l -= 1
            while r < t.shape[1] - 1 and row[r]: r += 1
            cl, cr = t[y, max(l - 1, 0)], t[y, min(r + 1, t.shape[1] - 1)]
            for x in range(a, b + 1):
                k = (x - l) / max(r - l, 1)
                t[y, x] = cl * (1 - k) + cr * k
            bgm[y, a:b + 1] = False
            # Nahtstellen weich: die beiden Pixel am Übergang mit den Nachbarn mitteln
            for x in (a - 1, a, b, b + 1):
                if 1 <= x < t.shape[1] - 1:
                    t[y, x] = (t[y, x - 1] + 2 * t[y, x] + t[y, x + 1]) / 4
    return t


def to_img(t, w, h):
    return Image.fromarray(np.clip(t, 0, 255).astype(np.uint8)).resize((w, h), Image.LANCZOS)


atlas = Image.new("RGBA", (2048, 2048), (40, 30, 24, 255))   # Zweierpotenz (Mipmaps)

a, isbg, rows, cols = load("chest_tiles_single.jpg")
assert len(rows) == 8 and len(cols) == 8, (rows, cols)
for r, (y0, y1) in enumerate(rows):
    for c, (x0, x1) in enumerate(cols):
        t = fill_outer(a[y0:y1, x0:x1], isbg[y0:y1, x0:x1].copy())
        atlas.paste(to_img(t, 128, 128), (c * 128, r * 128))

a, isbg, rows, cols = load("chest_tiles_double.jpg")
assert len(rows) == 8 and len(cols) == 8, (rows, cols)
for r, (y0, y1) in enumerate(rows):
    for k, (ca, cb, dx) in enumerate([(0, 1, 0), (2, 3, 256), (4, 5, 512)]):
        x0, x1 = cols[ca][0], cols[cb][1]
        bgm = isbg[y0:y1, x0:x1].copy()
        c0, c1 = cols[ca][1] - x0, cols[cb][0] - x0   # Streifen
        # Ränder des Streifens (JPEG-Saum): dunkle Pixel dort ebenfalls ersetzen – die Mitte (Schlüsselloch) bleibt
        blk = a[y0:y1, x0:x1]
        lum = blk @ np.array([0.30, 0.59, 0.11], np.float32)
        dist = np.abs(blk - a[4:12, 4:12].reshape(-1, 3).mean(0)).sum(2)
        for x in list(range(c0 - 4, c0 + 1)) + list(range(c1 - 1, c1 + 4)):
            bgm[:, x] |= (dist[:, x] < 120) & (lum[:, x] < 95)
        g0, g1 = c0 - 4, c1 + 4
        t = heal_gap(a[y0:y1, x0:x1], bgm, g0, g1, c0, c1)
        t = fill_outer(t, bgm)
        atlas.paste(to_img(t, 256, 128), (1024 + dx, r * 128))
    for k, c in enumerate((6, 7)):
        x0, x1 = cols[c]
        t = fill_outer(a[y0:y1, x0:x1], isbg[y0:y1, x0:x1].copy())
        atlas.paste(to_img(t, 128, 128), (1024 + 768 + k * 128, r * 128))

# ── Zubehör (unterste Reihe, je 128 px): Kisteninneres, Fackel, Lagerfeuer ──
# Alpha 0 = leuchtet selbst (Flammen, Glut): der Figuren-Shader zeichnet es ohne Licht.
rng = np.random.default_rng(7)


def cell_img(fn, emissive=False):
    yy, xx = np.mgrid[0:128, 0:128].astype(np.float32)
    rgb = fn(xx / 127.0, yy / 127.0, xx, yy)
    a = np.zeros((128, 128, 1), np.float32) if emissive else np.full((128, 128, 1), 255, np.float32)
    return Image.fromarray(np.clip(np.concatenate([rgb, a], 2), 0, 255).astype(np.uint8), "RGBA")


def noise(xx, yy, s, seed):
    g = np.random.default_rng(seed).random((136 // s + 2, 136 // s + 2))
    return g[(yy // s).astype(int), (xx // s).astype(int)]


def interior(u, v, xx, yy):   # dunkles Holz mit Bretterfugen
    c = np.array([58, 38, 24], np.float32) * (0.75 + 0.35 * noise(xx, yy, 8, 1))[..., None]
    c *= np.where((yy % 32) < 3, 0.55, 1.0)[..., None]
    return c


# Farben wie im Licht-Tileset (Lagerfeuer, Fackeln): helle Ziegel mit dunkler Kontur, braune Scheite, Messingbänder
OUT = np.array([52, 46, 42], np.float32)


def px(arr, k):   # grobe Kunstpixel: 128 px Feld, k Pixel je Kunstpixel
    return arr


def wood(u, v, xx, yy):       # Fackelstiel: warmes Holz, Maserung längs, Kontur an den Seiten
    gx = (xx // 8).astype(int)
    k = 0.86 + 0.16 * noise(xx * 0 + gx * 8, yy, 8, 3) + 0.06 * ((gx % 3) == 0)
    c = np.array([150, 96, 56], np.float32) * k[..., None]
    c[(xx < 10) | (xx > 117)] = OUT * 1.3
    return c


def iron(u, v, xx, yy):       # geschmiedetes Eisen mit Nieten
    c = np.array([92, 94, 102], np.float32) * (0.85 + 0.25 * noise(xx, yy, 8, 4))[..., None]
    riv = ((xx % 64 - 32) ** 2 + (yy % 64 - 32) ** 2) < 30
    c[riv] = [160, 162, 170]
    c[(xx < 6) | (xx > 121) | (yy < 6) | (yy > 121)] = OUT * 1.2
    return c


def stone(u, v, xx, yy):      # Ziegel des Steinkranzes: hellgrau, versetzte Reihen, dunkle Fugen, oben heller
    row = (yy // 32).astype(int)
    off = (row % 2) * 32
    bx = ((xx + off) % 64)
    by = yy % 32
    c = np.array([196, 194, 188], np.float32) * (0.92 + 0.08 * noise(xx, yy, 8, 5))[..., None]
    c[by < 6] *= 1.12                        # Lichtkante oben
    c[by > 24] *= 0.82                       # Schatten unten
    joint = (bx < 4) | (by > 28)
    c[joint] = OUT * 1.4
    return np.clip(c, 0, 255)


def bark(u, v, xx, yy):       # Scheit: braun, längs gemasert, dunkle Kontur
    k = 0.82 + 0.2 * noise(xx * 0 + (xx // 10) * 10, yy, 10, 6)
    c = np.array([132, 78, 44], np.float32) * k[..., None]
    c[(yy < 10) | (yy > 117)] = OUT * 1.2
    c[((xx // 16) % 3 == 0) & (yy % 40 < 4)] *= 0.7   # Kerben
    return c


def logend(u, v, xx, yy):     # Schnittfläche: hell, Jahresringe
    r = np.sqrt((u - 0.5) ** 2 + (v - 0.5) ** 2)
    c = np.array([200, 150, 96], np.float32) * (0.88 + 0.12 * (np.floor(r * 10) % 2))[..., None]
    c[r > 0.42] = np.array([120, 72, 40], np.float32)
    c[r > 0.48] = OUT * 1.2
    return c


def ember(u, v, xx, yy):      # Glut
    n = noise(xx, yy, 8, 8)
    return np.stack([255 * (0.7 + 0.3 * n), 90 + 120 * n, 30 * n], 2)


def flame(col):
    def f(u, v, xx, yy):
        n = noise(xx, yy, 16, 9)
        return np.array(col, np.float32) * (0.9 + 0.12 * n)[..., None]
    return f


def soot(u, v, xx, yy):     # Fackelkopf: verkohlte Fasern, dunkel mit grauen Strähnen
    fib = ((xx // 6) % 2) * 0.25 + 0.75
    return np.array([66, 60, 56], np.float32) * (fib * (0.8 + 0.4 * noise(xx, yy, 6, 10)))[..., None]


def brass(u, v, xx, yy):    # Messingband mit Glanz
    c = np.array([196, 150, 70], np.float32) * (0.85 + 0.3 * np.clip(1 - np.abs(yy - 40) / 30.0, 0, 1))[..., None]
    c[(yy < 8) | (yy > 119)] = OUT * 1.3
    return c


cells = [(interior, False), (wood, False), (iron, False), (stone, False), (bark, False), (logend, False),
         (ember, True), (flame([255, 120, 30]), True), (flame([255, 196, 70]), True), (flame([255, 244, 196]), True),
         (soot, False)]
def crystal(col):   # leuchtender Kristall: Facetten, innen heller
    def f(u, v, xx, yy):
        fac = np.abs(((u * 3 + v * 2) % 1.0) - 0.5) * 2
        edge = np.minimum(np.minimum(u, 1 - u), np.minimum(v, 1 - v))
        k = 0.65 + 0.35 * fac + 0.35 * np.clip(edge * 4, 0, 1)
        c = np.array(col, np.float32)
        out = c * k[..., None]
        return out + (255 - c) * (0.35 * np.clip(edge * 3 - 0.2, 0, 1) * fac)[..., None]   # Glanz in der Mitte
    return f


for i, (fn, em) in enumerate(cells):
    atlas.paste(cell_img(fn, em), (i * 128, 1024))
# Kristalle (Zellen 11 … 15): türkis, magenta, violett, grün, gelb
for i, col in enumerate([[60, 230, 255], [255, 70, 200], [170, 90, 255], [90, 255, 140], [255, 210, 60]]):
    atlas.paste(cell_img(crystal(col), True), ((11 + i) * 128, 1024))

# Innenseiten je Material (Zeile 1152, Zelle = Material): einfarbig in der Farbe der Kiste, etwas dunkler, leicht strukturiert
arr = np.asarray(atlas).astype(np.float32)
for m in range(8):
    tile = arr[m * 128 + 24:m * 128 + 104, 24:104, :3]   # Mitte der Vorderseite (Einzelkiste)
    base = np.median(tile.reshape(-1, 3), axis=0) * 0.78
    n = noise(np.mgrid[0:128, 0:128][1].astype(np.float32), np.mgrid[0:128, 0:128][0].astype(np.float32), 8, 20 + m)
    cell = np.clip(base[None, None, :] * (0.92 + 0.12 * n)[..., None], 0, 255)
    img = np.concatenate([cell, np.full((128, 128, 1), 255, np.float32)], 2).astype(np.uint8)
    atlas.paste(Image.fromarray(img, "RGBA"), (m * 128, 1152))

atlas.paste(cell_img(brass), (8 * 128, 1152))   # Messing (Fackelbänder)

atlas.save(f"{ROOT}/assets/skins/chests.png", optimize=True)
print("chests.png geschrieben")
