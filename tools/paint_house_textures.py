#!/usr/bin/env python3
"""Malt die Texturen für Häuser im Stil der Tilesets (weich, gemalt, leicht gesättigt).

Ergebnis in assets/textures/:
  planks.jpg       Holzbretter (waagerecht)          – 2 × 2 Blöcke je Bild
  plaster.jpg      heller Putz (Fachwerk)            – 2 × 2 Blöcke
  stonebrick.jpg   Mauerstein                        – 2 × 2 Blöcke
  roof_red.jpg     Dachziegel rot                    – 2 × 2 Blöcke
  roof_slate.jpg   Schieferdach                      – 2 × 2 Blöcke
  window.png       Fenster mit Rahmen                – 1 Block je Bild
  door_bottom.png  Tür unten (mit Griff)             – 1 Block
  door_top.png     Tür oben (kleines Fenster)        – 1 Block
Aufruf: python3 tools/paint_house_textures.py
"""
import os
import numpy as np
from PIL import Image, ImageFilter

N = 512
OUT = os.path.join(os.path.dirname(__file__), "..", "assets", "textures")
rng = np.random.default_rng(7)


def noise(scale, seed, octaves=4):
    """Kachelbares Wertrauschen 0..1 (wiederholt sich nahtlos)."""
    r = np.random.default_rng(seed)
    out = np.zeros((N, N))
    amp, tot = 1.0, 0.0
    for o in range(octaves):
        cells = max(2, int(scale * (2 ** o)))
        g = r.random((cells, cells))
        g = np.pad(g, ((0, 1), (0, 1)), mode="wrap")
        y = np.linspace(0, cells, N, endpoint=False)
        x = np.linspace(0, cells, N, endpoint=False)
        yi, xi = np.floor(y).astype(int), np.floor(x).astype(int)
        fy, fx = (y - yi)[:, None], (x - xi)[None, :]
        fy, fx = fy * fy * (3 - 2 * fy), fx * fx * (3 - 2 * fx)
        a = g[yi][:, xi]; b = g[yi][:, xi + 1]; c = g[yi + 1][:, xi]; d = g[yi + 1][:, xi + 1]
        out += amp * (a * (1 - fx) * (1 - fy) + b * fx * (1 - fy) + c * (1 - fx) * fy + d * fx * fy)
        tot += amp
        amp *= 0.5
    return out / tot


def save(img, name, soft=1.2):
    im = Image.fromarray(np.clip(img * 255, 0, 255).astype(np.uint8))
    im = im.filter(ImageFilter.GaussianBlur(soft))   # gemalt: keine harten Pixel
    path = os.path.join(OUT, name)
    im.save(path, quality=92) if name.endswith(".jpg") else im.save(path)
    print("  ", name)


def rgb(c):
    return np.array(c, dtype=float) / 255.0


Y, X = np.mgrid[0:N, 0:N] / N


def planks():
    boards = 8                                    # 8 Bretter je Bild (25 cm)
    row = np.floor(Y * boards)
    v = (Y * boards) % 1
    grain = noise(3, 1) * 0.6 + noise(24, 2) * 0.4
    streak = np.sin((X * 18 + noise(2, 3) * 4 + row * 1.7) * np.pi) * 0.5 + 0.5
    base = rgb((176, 122, 70)) * (0.82 + 0.25 * grain[..., None]) * (0.92 + 0.12 * streak[..., None])
    tint = (np.sin(row * 2.3) * 0.5 + 0.5)[..., None] * 0.12   # Bretter leicht unterschiedlich
    base = base * (0.94 + tint)
    groove = np.clip(1 - np.minimum(v, 1 - v) / 0.06, 0, 1)
    # Stoßfugen versetzt
    seg = (X * 2 + (row % 2) * 0.5) % 1
    joint = np.clip(1 - np.minimum(seg, 1 - seg) / 0.012, 0, 1)
    base = base * (1 - 0.55 * np.maximum(groove, joint)[..., None])
    base += np.clip(0.06 - np.abs(v - 0.12), 0, 1)[..., None] * 1.2 * rgb((255, 220, 170))   # Kante oben hell
    return base


def plaster():
    n = noise(4, 11) * 0.5 + noise(30, 12) * 0.5
    base = rgb((236, 226, 200)) * (0.90 + 0.14 * n[..., None])
    spots = np.clip((noise(6, 13) - 0.68) * 4, 0, 1)
    base = base * (1 - 0.10 * spots[..., None]) + rgb((210, 190, 150)) * 0.05 * spots[..., None]
    return base


def bricks(col, rows=6, cols=3, mortar=(120, 112, 100), seed=21):
    row = np.floor(Y * rows)
    v = (Y * rows) % 1
    u = (X * cols + (row % 2) * 0.5) % 1
    bid = np.floor(X * cols + (row % 2) * 0.5) + row * 7
    n = noise(5, seed) * 0.6 + noise(32, seed + 1) * 0.4
    var = (np.sin(bid * 12.9898) * 43758.5453) % 1
    base = rgb(col) * (0.80 + 0.22 * n[..., None]) * (0.88 + 0.18 * var[..., None])
    edge = np.minimum(np.minimum(u, 1 - u) * cols * 0.5, np.minimum(v, 1 - v))
    m = np.clip(1 - edge / 0.07, 0, 1)
    shade = np.clip((v - 0.5) * 0.6, -0.2, 0.2)       # Stein gewölbt: oben hell, unten dunkel
    base = base * (1 - shade[..., None])
    return base * (1 - m[..., None]) + rgb(mortar) * m[..., None] * (0.85 + 0.2 * n[..., None])


def roof(col, dark, rows=8, seed=31):
    row = np.floor(Y * rows)
    v = (Y * rows) % 1
    u = (X * 4 + (row % 2) * 0.5) % 1
    n = noise(6, seed) * 0.6 + noise(40, seed + 1) * 0.4
    tid = np.floor(X * 4 + (row % 2) * 0.5) + row * 5
    var = (np.sin(tid * 78.233) * 12345.678) % 1
    base = rgb(col) * (0.82 + 0.20 * n[..., None]) * (0.90 + 0.16 * var[..., None])
    base = base * (0.78 + 0.32 * v[..., None])        # untere Ziegelkante liegt im Schatten der nächsten Reihe
    gap = np.clip(1 - np.minimum(u, 1 - u) / 0.03, 0, 1)
    lip = np.clip(1 - (1 - v) / 0.08, 0, 1)
    d = rgb(dark)
    return base * (1 - 0.7 * np.maximum(gap, lip)[..., None]) + d * 0.7 * np.maximum(gap, lip)[..., None]


def window():
    wood = planks()[::4, ::4].repeat(4, 0).repeat(4, 1) * 0.85
    glass = rgb((92, 150, 182)) * (0.75 + 0.35 * (1 - Y))[..., None]
    refl = np.clip(1 - np.abs((X + Y * 0.6) - 0.55) / 0.07, 0, 1) * 0.35   # Lichtreflex
    glass = glass + refl[..., None]
    frame = (X < 0.12) | (X > 0.88) | (Y < 0.12) | (Y > 0.88) | (np.abs(X - 0.5) < 0.04) | (np.abs(Y - 0.5) < 0.04)
    out = np.where(frame[..., None], wood, glass)
    sill = (Y > 0.86)
    out = np.where(sill[..., None], wood * 1.12, out)
    return out


def door(top):
    boards = 5
    u = (X * boards) % 1
    n = noise(3, 41) * 0.6 + noise(24, 42) * 0.4
    base = rgb((150, 98, 52)) * (0.80 + 0.25 * n[..., None])
    groove = np.clip(1 - np.minimum(u, 1 - u) / 0.07, 0, 1)
    base = base * (1 - 0.5 * groove[..., None])
    frame = (X < 0.07) | (X > 0.93)
    base = np.where(frame[..., None], base * 0.7, base)
    if top:
        frame = frame | (Y < 0.07)
        base = np.where(frame[..., None], base * 0.7, base)
        win = (np.abs(X - 0.5) < 0.22) & (Y > 0.22) & (Y < 0.62)
        glass = rgb((110, 160, 190)) * (0.8 + 0.3 * (1 - Y))[..., None]
        base = np.where(win[..., None], glass, base)
    else:
        band = (np.abs(Y - 0.25) < 0.04) | (np.abs(Y - 0.75) < 0.04)   # Eisenbeschläge
        base = np.where(band[..., None], rgb((70, 62, 56)) * (0.9 + 0.2 * n[..., None]), base)
        knob = ((X - 0.78) ** 2 + (Y - 0.12) ** 2) < 0.0035
        base = np.where(knob[..., None], rgb((214, 170, 80)), base)
    return base


if __name__ == "__main__":
    os.makedirs(OUT, exist_ok=True)
    save(planks(), "planks.jpg")
    save(plaster(), "plaster.jpg")
    save(bricks((150, 146, 138)), "stonebrick.jpg")
    save(roof((178, 82, 60), (90, 40, 30)), "roof_red.jpg")
    save(roof((92, 100, 118), (46, 50, 62), seed=51), "roof_slate.jpg")
    save(window(), "window.png", soft=0.8)
    save(door(False), "door_bottom.png", soft=0.8)
    save(door(True), "door_top.png", soft=0.8)


def leaves_tex():
    """Laub aus einzelnen Blättern: RGB = Farbe, Alpha = Blatt (1) / Lücke (0). Kachelbar."""
    out = np.zeros((N, N, 4))
    out[..., :3] = rgb((60, 96, 34)) * 0.7          # dunkles Inneres zwischen den Blättern
    r = np.random.default_rng(77)
    yy, xx = np.mgrid[0:N, 0:N]
    for i in range(560):
        cx, cy = r.random() * N, r.random() * N
        ang = r.random() * np.pi
        L = 20 + r.random() * 12; Wd = L * (0.78 + r.random() * 0.22)   # breit wie Eiche/Buche
        shade = 0.75 + r.random() * 0.45
        col = rgb((132, 186, 64)) * shade
        for ox in (-N, 0, N):                     # nahtlos kacheln
            for oy in (-N, 0, N):
                dx, dy = xx - (cx + ox), yy - (cy + oy)
                u = dx * np.cos(ang) + dy * np.sin(ang)
                v = -dx * np.sin(ang) + dy * np.cos(ang)
                t = np.clip(u / L, -1, 1)
                half = Wd * 0.5 * (1 - t * t) ** 0.55   # rundliches, vorn spitzes Blatt
                inside = (np.abs(u) < L) & (np.abs(v) < half)
                if not inside.any():
                    continue
                vein = np.clip(1 - np.abs(v) / 2.2, 0, 1) * (np.abs(u) < L * 0.85)
                light = 0.85 + 0.35 * np.clip(-v / (Wd * 0.5) * 0.5 + 0.5 - t * 0.2, 0, 1)
                c = col * light[..., None] * (1 - 0.18 * vein[..., None])
                edge = np.clip((half - np.abs(v)) / 2.5, 0, 1)   # dunkle Kontur am Blattrand (Comic)
                c = c * (0.45 + 0.55 * edge[..., None])
                out[inside, :3] = c[inside]
                out[inside, 3] = 1.0
    return out


if __name__ == "__main__":
    lt = leaves_tex()
    im = Image.fromarray(np.clip(lt * 255, 0, 255).astype(np.uint8), "RGBA")
    rgbim = im.convert("RGB").filter(ImageFilter.GaussianBlur(0.7))
    a = im.getchannel("A").filter(ImageFilter.GaussianBlur(0.6))
    rgbim.putalpha(a)
    rgbim.save(os.path.join(OUT, "leaves.png"))
    print("   leaves.png")


def needles_tex():
    """Nadelzweige: Zweig mit Nadeln zu beiden Seiten; Alpha = Nadel/Zweig, Lücken dazwischen. Kachelbar."""
    img = Image.new("RGBA", (N * 3, N * 3), (0, 0, 0, 0))
    from PIL import ImageDraw
    d = ImageDraw.Draw(img)
    r = np.random.default_rng(91)
    for i in range(150):
        cx, cy = N + r.random() * N, N + r.random() * N
        ang = r.random() * np.pi * 2
        L = 70 + r.random() * 60
        dx, dy = np.cos(ang), np.sin(ang)
        shade = 0.75 + r.random() * 0.4
        for ox in (-N, 0, N):
            for oy in (-N, 0, N):
                x0, y0 = cx + ox, cy + oy
                steps = int(L / 4)
                for k in range(steps):
                    t = k / steps
                    px, py = x0 + dx * L * t, y0 + dy * L * t
                    nl = 14 * (1 - t * 0.6) + r.random() * 4
                    for sgn in (-1, 1):
                        a2 = ang + sgn * (1.0 + r.random() * 0.25)
                        ex, ey = px + np.cos(a2) * nl, py + np.sin(a2) * nl
                        c = np.array((58, 104, 70)) * shade * (0.85 + 0.3 * r.random())
                        d.line([(px, py), (ex, ey)], fill=(int(c[0] * 0.55), int(c[1] * 0.55), int(c[2] * 0.55), 255), width=4)
                        d.line([(px, py), (ex, ey)], fill=(int(c[0]), int(c[1]), int(c[2]), 255), width=2)
                d.line([(x0, y0), (x0 + dx * L, y0 + dy * L)], fill=(84, 66, 44, 255), width=3)
    img = img.crop((N, N, 2 * N, 2 * N))
    rgbim = img.convert("RGB").filter(ImageFilter.GaussianBlur(0.5))
    rgbim.putalpha(img.getchannel("A").filter(ImageFilter.GaussianBlur(0.5)))
    bg = Image.new("RGB", (N, N), (30, 56, 38))
    base = Image.composite(rgbim.convert("RGB"), bg, img.getchannel("A"))
    base.putalpha(img.getchannel("A"))
    base.save(os.path.join(OUT, "needles.png"))
    print("   needles.png")


if __name__ == "__main__":
    needles_tex()
