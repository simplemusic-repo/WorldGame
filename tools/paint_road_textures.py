#!/usr/bin/env python3
"""Platzhalter-Texturen für Straßen und Gleise (nahtlos, 512 px): asphalt.jpg, steel.jpg.
Eigene Tilesets ersetzen sie über ein Thema (assets/themes/LIESMICH.txt)."""
import numpy as np
from PIL import Image, ImageFilter
import os, sys

N = 512
rng = np.random.default_rng(7)
out = sys.argv[1] if len(sys.argv) > 1 else "assets/textures"


def tile_noise(scale, seed):
    """periodisches Rauschen (FFT-Tiefpass auf weißem Rauschen) → von Natur aus nahtlos"""
    r = np.random.default_rng(seed)
    f = np.fft.fft2(r.random((N, N)))
    ky = np.fft.fftfreq(N)[:, None]
    kx = np.fft.fftfreq(N)[None, :]
    f *= np.exp(-((kx ** 2 + ky ** 2) * (scale * 2.2) ** 2))
    a = np.real(np.fft.ifft2(f))
    a -= a.min()
    return a / max(a.max(), 1e-6)


# Asphalt: dunkles Grau, grobe Flecken, feine helle Körnung, leicht kühl
base = 0.30 + 0.06 * (tile_noise(64, 1) - 0.5) + 0.04 * (tile_noise(16, 2) - 0.5)
grain = rng.random((N, N))
base += np.where(grain > 0.985, 0.18, 0.0) + np.where(grain < 0.02, -0.07, 0.0)
img = np.stack([base * 0.98, base * 1.0, base * 1.05], -1)
im = Image.fromarray((np.clip(img, 0, 1) * 255).astype(np.uint8))
im.save(os.path.join(out, "asphalt.jpg"), quality=92)

# Stahl: kühles Mittelgrau mit Längsstreifen und Rostflecken
st = 0.52 + 0.08 * (tile_noise(8, 3) - 0.5)
streak = np.tile(0.05 * np.sin(np.linspace(0, 40 * np.pi, N))[None, :], (N, 1))
st = st + streak
rust = np.clip((tile_noise(24, 4) - 0.80) * 2.0, 0, 1)
img = np.stack([st + rust * 0.20, st * 1.0 - rust * 0.05, st * 1.06 - rust * 0.18], -1)
Image.fromarray((np.clip(img, 0, 1) * 255).astype(np.uint8)).save(os.path.join(out, "steel.jpg"), quality=92)
print("asphalt.jpg, steel.jpg geschrieben")
