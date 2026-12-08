#!/usr/bin/env python3
"""Erzeugt die Farbkarte für Berge (assets/textures/macro.png, nahtlos).
Wird sehr groß über die Landschaft gelegt (km-Maßstab) und färbt Fels und
Geröll hin und wieder um:
  R = Dunkelheit (hellgrau … dunkelgrau/fast schwarz, mit Gesteinsbändern)
  G = Farbton (0 = warm/bräunlich, 0.5 = neutral, 1 = kühl bläulich-grau)
  B = Nässe/Glätte (hoch = feucht glänzend, niedrig = trocken stumpf)"""
import numpy as np
from PIL import Image

N = 512
rng = np.random.default_rng(1234)

def periodic_noise(cells):
    g = rng.random((cells, cells))
    x = np.arange(N) * cells / N
    i = np.floor(x).astype(int); f = x - i; f = f * f * (3 - 2 * f)
    i1 = (i + 1) % cells
    a = g[i][:, i] * (1 - f)[None, :] + g[i][:, i1] * f[None, :]
    b = g[i1][:, i] * (1 - f)[None, :] + g[i1][:, i1] * f[None, :]
    return a * (1 - f)[:, None] + b * f[:, None]

def fbm(base, oct=5):
    s = 0; a = 1; t = 0
    for o in range(oct):
        s += periodic_noise(base * 2 ** o) * a; t += a; a *= 0.5
    return s / t

def norm(a):
    return (a - a.min()) / (a.max() - a.min())

dark = norm(fbm(4))
# Gesteinsbänder: leicht gewellte Streifen
y = np.arange(N)[:, None] / N
warp = fbm(3, 3)
bands = 0.5 + 0.5 * np.sin(2 * np.pi * (y * 6 + warp * 2.5))
dark = np.clip(dark ** 1.3 * 0.8 + bands * 0.25 * norm(fbm(6, 3)), 0, 1)
hue = norm(fbm(3))
wet = np.clip((norm(fbm(5)) - 0.45) * 2.2, 0, 1)
img = np.stack([dark, hue, wet], -1)
Image.fromarray((img * 255 + 0.5).astype(np.uint8)).save('assets/textures/macro.png', optimize=True)
print('macro.png', img.shape)
