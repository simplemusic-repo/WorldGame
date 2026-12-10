#!/usr/bin/env python3
"""Kulissen für Charakterauswahl und -erstellung (eigene Malerei, Pixel-Stil):
backdrop_gnome.jpg (Tüftler-Werkstatt) und backdrop_dwarf.jpg (Bergfeste), 1920 × 1080.
Gemalt in 480 × 270 und hart hochskaliert, damit es zur Blockwelt passt."""
import math, random, sys
from PIL import Image, ImageDraw, ImageFilter

W, H = 480, 270
PODX, PODY = W // 2, int(H * 0.80)


def lerp(a, b, t):
    return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(3))


def vgrad(img, top, bottom, y0=0, y1=H):
    d = ImageDraw.Draw(img)
    for y in range(y0, y1):
        d.line([(0, y), (W, y)], fill=lerp(top, bottom, (y - y0) / max(1, y1 - y0 - 1)))


def glow(img, cx, cy, r, col, strength):
    g = Image.new("RGB", (W, H), (0, 0, 0))
    d = ImageDraw.Draw(g)
    for k in range(r, 0, -2):
        t = (1 - k / r) ** 2 * strength
        d.ellipse([cx - k, cy - k * 0.8, cx + k, cy + k * 0.8], fill=tuple(int(c * t) for c in col))
    return Image.fromarray(__import__("numpy").minimum(__import__("numpy").asarray(img).astype(int) + __import__("numpy").asarray(g).astype(int), 255).astype("uint8"))


def gear(d, cx, cy, r, teeth, col, dark, hole=True, ang=0.0):
    pts = []
    for i in range(teeth * 2):
        a = ang + i * math.pi / teeth
        rr = r if i % 2 == 0 else r * 0.82
        for j in (-0.18, 0.18):
            pts.append((cx + math.cos(a + j * math.pi / teeth) * rr, cy + math.sin(a + j * math.pi / teeth) * rr))
    d.polygon(pts, fill=col, outline=dark)
    d.ellipse([cx - r * 0.62, cy - r * 0.62, cx + r * 0.62, cy + r * 0.62], outline=dark, width=2)
    if hole:
        d.ellipse([cx - r * 0.2, cy - r * 0.2, cx + r * 0.2, cy + r * 0.2], fill=dark)


def podium(img, top, side, rim, light):
    d = ImageDraw.Draw(img)
    rx, ry = 92, 16
    d.ellipse([PODX - rx, PODY - ry + 9, PODX + rx, PODY + ry + 9], fill=side)
    d.rectangle([PODX - rx, PODY, PODX + rx, PODY + 9], fill=side)
    d.ellipse([PODX - rx, PODY - ry, PODX + rx, PODY + ry], fill=top, outline=rim, width=2)
    d.ellipse([PODX - 40, PODY - 7, PODX + 40, PODY + 7], fill=lerp(top, (0, 0, 0), 0.35))   # weicher Schatten der Figur
    return glow(img, PODX, PODY - 70, 150, light, 0.55)


def gnome():
    random.seed(7)
    img = Image.new("RGB", (W, H))
    vgrad(img, (20, 44, 58), (44, 70, 74), 0, int(H * 0.72))
    vgrad(img, (70, 48, 32), (40, 26, 18), int(H * 0.72), H)            # Holzboden
    d = ImageDraw.Draw(img)
    for y in range(int(H * 0.72), H, 7):                                  # Dielen
        d.line([(0, y), (W, y)], fill=(34, 22, 15))
        for x in range(random.randint(0, 40), W, random.randint(50, 90)):
            d.line([(x, y), (x, y + 7)], fill=(34, 22, 15))
    # Wand: Holzpaneele mit Nieten
    for x in range(0, W, 40):
        d.line([(x, 0), (x, int(H * 0.72))], fill=(16, 34, 44))
    # große Zahnräder hinten
    gear(d, 60, 70, 58, 14, (92, 60, 34), (48, 30, 18))
    gear(d, 128, 34, 30, 10, (120, 76, 40), (56, 34, 18))
    gear(d, 420, 92, 64, 16, (92, 60, 34), (48, 30, 18))
    gear(d, 358, 30, 26, 9, (120, 76, 40), (56, 34, 18))
    # Rohre mit Flanschen
    for y, c in ((150, (140, 86, 44)), (162, (110, 66, 34))):
        d.rectangle([0, y, W, y + 6], fill=c)
        for x in range(10, W, 46):
            d.rectangle([x, y - 2, x + 4, y + 8], fill=(180, 120, 64))
    d.rectangle([22, 0, 30, 150], fill=(120, 76, 40)); d.rectangle([450, 0, 458, 150], fill=(120, 76, 40))
    # Werkbänke links/rechts mit Werkzeug
    for x0 in (14, 360):
        d.rectangle([x0, 168, x0 + 106, 176], fill=(98, 64, 38)); d.rectangle([x0 + 6, 176, x0 + 12, 196], fill=(70, 44, 26))
        d.rectangle([x0 + 94, 176, x0 + 100, 196], fill=(70, 44, 26))
        for k in range(5):
            xx = x0 + 14 + k * 18
            d.rectangle([xx, 160 - k % 3 * 3, xx + 8, 168], fill=random.choice([(150, 96, 48), (80, 120, 130), (170, 140, 70)]))
    # Hängelampen
    for lx in (150, 330):
        d.line([(lx, 0), (lx, 46)], fill=(30, 24, 20), width=2)
        d.polygon([(lx - 10, 46), (lx + 10, 46), (lx + 6, 40), (lx - 6, 40)], fill=(150, 96, 48))
        img = glow(img, lx, 52, 46, (255, 196, 110), 0.9); d = ImageDraw.Draw(img)
        d.ellipse([lx - 4, 46, lx + 4, 54], fill=(255, 236, 170))
    img = podium(img, (150, 104, 62), (96, 62, 36), (200, 140, 80), (255, 214, 150))
    return img


def dwarf():
    random.seed(11)
    img = Image.new("RGB", (W, H))
    vgrad(img, (22, 20, 24), (54, 46, 44), 0, int(H * 0.72))
    vgrad(img, (66, 60, 58), (34, 30, 30), int(H * 0.72), H)
    d = ImageDraw.Draw(img)
    # Quadermauer
    for row, y in enumerate(range(0, int(H * 0.72), 14)):
        off = 0 if row % 2 == 0 else 14
        for x in range(-off, W, 28):
            c = random.randint(38, 58)
            d.rectangle([x + 1, y + 1, x + 27, y + 13], fill=(c, c - 4, c - 2))
    # Bögen links und rechts (dunkle Gänge)
    for cx in (70, 410):
        d.rectangle([cx - 34, 70, cx + 34, 194], fill=(14, 12, 14))
        d.ellipse([cx - 34, 40, cx + 34, 100], fill=(14, 12, 14))
        d.arc([cx - 40, 34, cx + 40, 106], 180, 360, fill=(86, 78, 72), width=6)
    # Schmiedeglut in den Gängen
    for cx in (70, 410):
        img = glow(img, cx, 180, 60, (255, 120, 40), 0.9)
    d = ImageDraw.Draw(img)
    for _ in range(60):   # Funken
        x = random.choice((70, 410)) + random.randint(-30, 30); y = random.randint(110, 190)
        d.point((x, y), fill=(255, random.randint(150, 220), 80))
    # Banner mit Goldrand
    for bx in (150, 306):
        d.rectangle([bx, 18, bx + 24, 120], fill=(128, 26, 28)); d.rectangle([bx, 18, bx + 24, 21], fill=(210, 168, 70))
        d.polygon([(bx, 120), (bx + 12, 132), (bx + 24, 120)], fill=(128, 26, 28))
        d.rectangle([bx - 3, 14, bx + 27, 18], fill=(110, 80, 40))
        d.rectangle([bx + 4, 52, bx + 20, 60], fill=(210, 168, 70)); d.rectangle([bx + 10, 60, bx + 14, 84], fill=(210, 168, 70))   # Hammerzeichen (Kopf oben, Stiel)
    # Bodenplatten
    for y in range(int(H * 0.72), H, 10):
        d.line([(0, y), (W, y)], fill=(28, 26, 26))
        for x in range((y // 10) % 2 * 20, W, 40):
            d.line([(x, y), (x, y + 10)], fill=(28, 26, 26))
    # Fackeln an der Wand
    for tx in (126, 354):
        d.rectangle([tx, 92, tx + 4, 110], fill=(80, 54, 30))
        img = glow(img, tx + 2, 88, 36, (255, 170, 70), 1.0); d = ImageDraw.Draw(img)
        d.polygon([(tx - 2, 92), (tx + 6, 92), (tx + 2, 80)], fill=(255, 210, 110))
    img = podium(img, (112, 104, 98), (70, 64, 60), (200, 170, 90), (255, 200, 140))
    return img


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else "assets/textures"
    for name, fn in (("backdrop_gnome.jpg", gnome), ("backdrop_dwarf.jpg", dwarf)):
        img = fn().resize((W * 4, H * 4), Image.NEAREST)
        img.save(f"{out}/{name}", quality=90)
        print(name)


if __name__ == "__main__":
    main()
