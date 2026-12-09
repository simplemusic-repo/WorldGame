#!/usr/bin/env python3
"""Eigene Sandstein-Textur für Tafelberge/Canyons (prozedural, keine Fotos).
Gewellte Gesteinsschichten in Orange-, Creme- und Rottönen, Kreuzschichtung,
vorstehende Kanten mit Schattenlinie darunter; zum Schluss weich verwaschen.
Nahtlos in x (waagerecht) und y. Aufruf: textures_make_canyon.py ausgabe.jpg"""
import sys
import numpy as np
from PIL import Image, ImageFilter

W, H = 512, 1024
rng = np.random.default_rng(7)
x = np.arange(W)[None, :] / W
y = np.arange(H)[:, None] / H

def pnoise(fx, fy, n=6, seed=0):
    """Periodische Summe von Sinuswellen (nahtlos)."""
    r = np.random.default_rng(seed)
    out = np.zeros((H, W))
    for _ in range(n):
        kx, ky = r.integers(1, fx + 1), r.integers(0, fy + 1)
        ph = r.random() * 6.283
        out += np.sin(6.283 * (kx * x + ky * y) + ph) / (kx + ky)
    return out / n

# Schichtfläche gewellt + Kreuzschichtung (schräge Bögen in Paketen)
warp = pnoise(3, 2, 8, 1) * 0.035 + pnoise(9, 4, 8, 2) * 0.008
cross = np.sin(6.283 * (x * 6 + y * 3)) * 0.004 * (pnoise(2, 3, 4, 5) > 0)
v = y + warp + cross

# Bänder mit unterschiedlicher Dicke: Schichtgrenzen zufällig
nb = 26
edges = np.sort(rng.random(nb))
edges = np.concatenate([edges, [edges[0] + 1]])
palette = np.array([
    [0.90, 0.58, 0.32], [0.95, 0.74, 0.50], [0.84, 0.46, 0.26], [0.97, 0.84, 0.66],
    [0.78, 0.40, 0.24], [0.92, 0.65, 0.40], [0.70, 0.36, 0.24], [0.96, 0.78, 0.58],
])
cols = palette[rng.integers(0, len(palette), nb)]
vf = np.mod(v, 1.0)
idx = np.searchsorted(edges[:-1], vf, side='right') - 1
idx = np.mod(idx, nb)
img = cols[idx]
# innerhalb jeder Schicht: fein gestreift und nach unten etwas dunkler (Kante oben steht vor)
lo = edges[idx]; hi = edges[np.mod(idx + 1, nb)] + (idx + 1 >= nb)
t = np.clip((vf - lo) / np.maximum(hi - lo, 1e-3), 0, 1)
shade = 1.0 - 0.18 * t ** 2
fine = 1.0 + 0.06 * np.sin(6.283 * (v * 140 + pnoise(5, 2, 5, 9) * 3))
ledge = 1.0 - 0.35 * np.exp(-((t - 0.97) / 0.03) ** 2)   # Schattenlinie unter der Kante
img = img * (shade * fine * ledge)[..., None]
# großflächige Verfärbung (Wüstenlack, hellere Flecken)
stain = pnoise(4, 3, 8, 11)
img *= (1.0 + 0.10 * stain)[..., None]
img = np.clip(img, 0, 1)

out = Image.fromarray((img * 255).astype(np.uint8))
# verwaschen wie gemalt (nahtlos: kacheln, weichzeichnen, Mitte ausschneiden)
big = Image.new('RGB', (W * 3, H * 3))
for i in range(3):
    for j in range(3):
        big.paste(out, (i * W, j * H))
big = big.filter(ImageFilter.GaussianBlur(3.0))
out = big.crop((W, H, 2 * W, 2 * H))
out.save(sys.argv[1], quality=90)
print(sys.argv[1], 'erzeugt')
