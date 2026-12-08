#!/usr/bin/env python3
"""
Sternenhimmel aus dem Yale Bright Star Catalog (BSC5, gemeinfrei, ~9100 Sterne
bis Helligkeit 6,5) als abstandstreue Himmelskarte:
  x = Rektaszension 0…24 h (nach rechts zunehmend), y = Deklination +90° … -90°
Farbe aus der Temperatur (K), Größe/Helligkeit aus der scheinbaren Helligkeit.

Aufruf: python3 tools/sky/make_stars.py bsc5-short.json assets/textures/stars.png
Quelle: https://github.com/brettonw/YaleBrightStarCatalog
"""
import json, math, re, sys
import numpy as np
from PIL import Image

W, H = 4096, 2048

def ra_deg(s):
    h, m, sec = [float(x) for x in re.findall(r"[\d.]+", s)[:3]]
    return (h + m / 60 + sec / 3600) * 15.0

def dec_deg(s):
    sign = -1 if s.strip().startswith("-") else 1
    d, m, sec = [float(x) for x in re.findall(r"[\d.]+", s)[:3]]
    return sign * (d + m / 60 + sec / 3600)

def kelvin_rgb(k):
    # grobe Farbe eines schwarzen Strahlers, sanft (BotW: zarte Töne)
    k = max(2000.0, min(k, 30000.0)) / 100.0
    r = 255 if k <= 66 else 329.7 * (k - 60) ** -0.1332
    g = 99.47 * math.log(k) - 161.1 if k <= 66 else 288.1 * (k - 60) ** -0.0755
    b = 255 if k >= 66 else (0 if k <= 19 else 138.5 * math.log(k - 10) - 305.0)
    c = np.clip(np.array([r, g, b]) / 255.0, 0, 1)
    return 0.55 * c + 0.45   # entsättigt

def main(src, dst):
    stars = json.load(open(src))
    img = np.zeros((H, W, 3), np.float32)
    for s in stars:
        try:
            ra, dec, v = ra_deg(s["RA"]), dec_deg(s["Dec"]), float(s["V"])
        except (KeyError, ValueError, IndexError):
            continue
        k = float(s.get("K", 6000) or 6000)
        bright = 10 ** (-0.4 * (v - 1.0))              # relativ zu Helligkeit 1
        amp = min(1.6, 0.20 + bright * 0.9)
        sigma = 0.55 + 0.9 * min(1.0, bright ** 0.35)  # Pixel
        x = ra / 360.0 * W
        y = (90.0 - dec) / 180.0 * H
        sx = sigma / max(math.cos(math.radians(dec)), 0.05)   # an den Polen breiter (Karte gestreckt)
        col = kelvin_rgb(k) * amp
        x0, x1 = int(x - 4 * sx) - 1, int(x + 4 * sx) + 2
        y0, y1 = max(int(y - 4 * sigma) - 1, 0), min(int(y + 4 * sigma) + 2, H)
        xs = np.arange(x0, x1); ys = np.arange(y0, y1)
        gx = np.exp(-0.5 * ((xs + 0.5 - x) / sx) ** 2)
        gy = np.exp(-0.5 * ((ys + 0.5 - y) / sigma) ** 2)
        g = gy[:, None] * gx[None, :]
        img[y0:y1][:, xs % W] += g[:, :, None] * col
    img = np.clip(img, 0, 1) ** 0.8
    Image.fromarray((img * 255).astype(np.uint8)).save(dst, optimize=True)
    print(f"{len(stars)} Sterne → {dst}")

if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
