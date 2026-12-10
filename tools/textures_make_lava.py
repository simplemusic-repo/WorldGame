#!/usr/bin/env python3
"""Lava-Kachel im Stil der Tilesets (weich gemalt, kachelbar): dunkle Krustenschollen auf
glühender Schmelze. → assets/textures/tiles/lava.png (256 × 256)."""
import sys
import numpy as np
from PIL import Image, ImageFilter

ROOT = sys.argv[1] if len(sys.argv) > 1 else "."
N = 256
rng = np.random.default_rng(42)
G = 5   # ein Punkt je Rasterfeld: gleichmäßige Schollen
pts = np.array([((i + 0.2 + 0.6 * rng.random()) * N / G, (j + 0.2 + 0.6 * rng.random()) * N / G) for j in range(G) for i in range(G)])
yy, xx = np.mgrid[0:N, 0:N].astype(np.float32)
d1 = np.full((N, N), 1e9, np.float32); d2 = np.full((N, N), 1e9, np.float32); idx = np.zeros((N, N), np.int32)
for i, (px, py) in enumerate(pts):
    dx = np.abs(xx - px); dx = np.minimum(dx, N - dx)   # kachelbar
    dy = np.abs(yy - py); dy = np.minimum(dy, N - dy)
    d = np.sqrt(dx * dx + dy * dy)
    closer = d < d1
    d2 = np.where(closer, d1, np.minimum(d2, d))
    idx = np.where(closer, i, idx)
    d1 = np.where(closer, d, d1)
edge = d2 - d1   # Abstand zur Fuge zwischen zwei Schollen

def noise(scale, seed):   # weiches Wertrauschen, kachelbar (Gitter läuft um)
    n = N // scale
    g = np.random.default_rng(seed).random((n, n)).astype(np.float32)
    fx = xx / scale; fy = yy / scale
    x0 = np.floor(fx).astype(int); y0 = np.floor(fy).astype(int)
    tx = fx - x0; ty = fy - y0
    tx = tx * tx * (3 - 2 * tx); ty = ty * ty * (3 - 2 * ty)
    a = g[y0 % n, x0 % n]; b = g[y0 % n, (x0 + 1) % n]; c = g[(y0 + 1) % n, x0 % n]; d = g[(y0 + 1) % n, (x0 + 1) % n]
    return (a * (1 - tx) + b * tx) * (1 - ty) + (c * (1 - tx) + d * tx) * ty

n1 = noise(32, 1); n2 = noise(8, 2)
width = 7.0 + 5.0 * n1                     # Breite der glühenden Fugen
molten = np.clip(1.0 - edge / width, 0, 1) ** 1.4
molten = np.maximum(molten, np.clip((noise(64, 3) - 0.62) / 0.12, 0, 1))   # dazu offene Schmelze ohne Kruste
# Schmelze: innen hellgelb, zum Rand orange und tiefrot
hot = np.stack([np.full_like(molten, 255), 120 + 120 * molten, 30 + 90 * molten ** 3], 2)
# Kruste: dunkler Basalt, zur Fuge hin rot glühend, leicht schattiert
shade = 0.55 + 0.35 * n2 + 0.25 * np.clip(1 - d1 / 30.0, 0, 1)
crust = np.stack([60 * shade, 34 * shade, 30 * shade], 2)
glowEdge = np.clip(1.0 - edge / (width * 2.2), 0, 1)
crust = crust + np.stack([170 * glowEdge, 40 * glowEdge, 0 * glowEdge], 2)
m = np.clip((molten - 0.05) / 0.25, 0, 1)[..., None]
img = crust * (1 - m) + hot * m
img = Image.fromarray(np.clip(img, 0, 255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(0.8))
img.save(f"{ROOT}/assets/textures/tiles/lava.png")
print("lava.png geschrieben")
