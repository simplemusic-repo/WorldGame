#!/usr/bin/env python3
"""Erzeugt das Schaum-Muster für Uferwellen (assets/textures/foam.png, nahtlos):
feines Netz aus Schaumfäden (Zellränder) mit Bläschen, wie Gischt auf
Strandwellen. Graustufen: hell = Schaum."""
import numpy as np
from PIL import Image, ImageFilter

N = 512
rng = np.random.default_rng(7)

def voronoi_edges(cells):
    pts = (np.stack(np.meshgrid(np.arange(cells), np.arange(cells), indexing='ij'), -1) + rng.random((cells, cells, 2))) / cells
    y, x = np.mgrid[0:N, 0:N] / N
    d1 = np.full((N, N), 9.0); d2 = np.full((N, N), 9.0)
    for oy in (-1, 0, 1):
        for ox in (-1, 0, 1):
            for p in pts.reshape(-1, 2):
                dx = x - (p[1] + ox); dy = y - (p[0] + oy)
                d = np.sqrt(dx * dx + dy * dy)
                m = d < d1
                d2 = np.where(m, d1, np.minimum(d2, d))
                d1 = np.where(m, d, d1)
    e = (d2 - d1) * cells          # 0 an den Rändern
    return np.exp(-(e / 0.10) ** 2)

a = voronoi_edges(9)
b = voronoi_edges(17)
foam = np.clip(a * 0.75 + b * 0.45, 0, 1)
# Bläschen
bub = np.zeros((N, N))
for _ in range(900):
    cy, cx = rng.integers(0, N, 2); r = rng.uniform(0.8, 2.6)
    yy, xx = np.ogrid[-4:5, -4:5]
    blob = np.exp(-((yy ** 2 + xx ** 2) / (r * r)))
    ys = (cy + np.arange(-4, 5)) % N; xs = (cx + np.arange(-4, 5)) % N
    bub[np.ix_(ys, xs)] = np.maximum(bub[np.ix_(ys, xs)], blob * rng.uniform(0.4, 1.0))
foam = np.clip(foam + bub * 0.6, 0, 1)
img = Image.fromarray((foam * 255).astype(np.uint8))
# weich (gemalt), Rand nahtlos durch Kacheln vor dem Weichzeichnen
big = Image.new('L', (N * 3, N * 3))
for i in range(3):
    for j in range(3): big.paste(img, (i * N, j * N))
big = big.filter(ImageFilter.GaussianBlur(1.2))
big.crop((N, N, 2 * N, 2 * N)).save('assets/textures/foam.png', optimize=True)
print('foam.png')
