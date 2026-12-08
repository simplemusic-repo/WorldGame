#!/usr/bin/env python3
"""Macht Texturen nahtlos kachelbar (keine sichtbaren Linien beim Wiederholen).
Mischt das Bild mit einer um eine halbe Breite verschobenen Kopie; zum Rand hin
zählt nur die Kopie, deren Mitte dort liegt -> Ränder passen exakt aneinander.
Aufruf: textures_make_seamless.py bild.jpg [...]"""
import sys
import numpy as np
from PIL import Image

for path in sys.argv[1:]:
    a = np.asarray(Image.open(path).convert('RGB')).astype(np.float32)
    h, w, _ = a.shape
    b = np.roll(a, (h // 2, w // 2), axis=(0, 1))
    y = np.abs(np.linspace(-1, 1, h))[:, None]
    x = np.abs(np.linspace(-1, 1, w))[None, :]
    d = np.maximum(x, y)                      # 0 Mitte, 1 Rand
    m = 1.0 - np.clip((d - 0.35) / 0.6, 0, 1)
    m = m * m * (3 - 2 * m)
    out = a * m[..., None] + b * (1 - m[..., None])
    Image.fromarray(np.clip(out + 0.5, 0, 255).astype(np.uint8)).save(path, quality=92)
    print(path, 'nahtlos')
