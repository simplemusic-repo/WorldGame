#!/usr/bin/env python3
"""Schneidet Pflanzen (Blumen, Grasbüschel, Kräuter) aus den Tileset-Bildern
des Nutzers aus und legt sie in einen Atlas mit Alphakanal (8×8 Felder à 128 px).
Hintergrund (dunkles Blau) wird per Farbabstand freigestellt, Rand weich.
Aufruf: textures_make_plants.py vorschau|atlas ausgabe.png wald.png wueste.png winter.png [auswahl]"""
import sys
import numpy as np
from PIL import Image, ImageDraw, ImageFilter
from scipy import ndimage

def comps(path, ymin, ymax, xmax=2000):
    im = Image.open(path).convert('RGB')
    a = np.asarray(im).astype(int)
    bg = a[a.shape[0] - 9, 5]
    d = np.abs(a - bg).sum(2)
    fg = d > 60
    fg[:430, :760] = False
    lab, n = ndimage.label(ndimage.binary_closing(fg, iterations=2))
    out = []
    for i, sl in enumerate(ndimage.find_objects(lab)):
        h = sl[0].stop - sl[0].start; w = sl[1].stop - sl[1].start
        if 30 < h < 130 and 25 < w < 130 and ymin <= sl[0].start <= ymax and sl[1].start <= xmax:
            out.append((sl[0].start, sl[1].start, sl, i + 1))
    out.sort()
    res = []
    for y, x, sl, li in out:
        y0, y1 = max(sl[0].start - 3, 0), sl[0].stop + 3
        x0, x1 = max(sl[1].start - 3, 0), sl[1].stop + 3
        crop = a[y0:y1, x0:x1]
        dd = np.abs(crop - bg).sum(2).astype(float)
        alpha = np.clip((dd - 80) / 50, 0, 1)          # weicher Rand, Glühen weg
        mask = (lab[y0:y1, x0:x1] == li)
        mask = ndimage.binary_dilation(mask, iterations=2)
        alpha *= mask
        rgba = np.dstack([crop, alpha * 255]).astype(np.uint8)
        res.append(Image.fromarray(rgba, 'RGBA'))
    return res

wald, wueste, winter = sys.argv[3], sys.argv[4], sys.argv[5]
sets = [comps(wald, 655, 900, 1190), comps(wueste, 690, 900, 1440), comps(winter, 690, 900, 1300)]
allc = [c for s in sets for c in s]
if sys.argv[1] == 'vorschau':
    S = 96; cols = 16
    rows = (len(allc) + cols - 1) // cols
    o = Image.new('RGBA', (cols * S, rows * S), (90, 90, 90, 255)); d = ImageDraw.Draw(o)
    for k, c in enumerate(allc):
        c2 = c.copy(); c2.thumbnail((S - 4, S - 14))
        o.alpha_composite(c2, ((k % cols) * S + 2, (k // cols) * S + 12))
        d.text(((k % cols) * S + 2, (k // cols) * S), str(k), fill=(255, 255, 0, 255))
    o.save(sys.argv[2])
    print(len(sets[0]), len(sets[1]), len(sets[2]))
else:
    pick = [int(v) for v in sys.argv[6].split(',')]
    # Felder 62/63: Seerosenblätter und Seerose (liegen flach auf Tümpeln)
    lily = comps(wald, 900, 1000, 420)
    allc += [lily[0], lily[1]]
    pick = pick[:62] + [len(allc) - 2, len(allc) - 1]
    C = 128; atlas = Image.new('RGBA', (8 * C, 8 * C), (0, 0, 0, 0))
    for k, idx in enumerate(pick[:64]):
        c = allc[idx]
        c2 = c.copy(); c2.thumbnail((C - 6, C - 4), Image.LANCZOS)
        # unten bündig (Fuß der Pflanze am Zellenrand)
        x = (k % 8) * C + (C - c2.width) // 2; y = (k // 8) * C + (C - 2 - c2.height)
        atlas.alpha_composite(c2, (x, y))
    # Farben in transparente Ränder ausbluten (keine dunklen Säume bei Mipmaps)
    arr = np.asarray(atlas).astype(float)
    rgb, al = arr[..., :3], arr[..., 3:] / 255
    pre = Image.fromarray(np.dstack([rgb * al, al * 255]).clip(0, 255).astype(np.uint8), 'RGBA')
    bl = np.asarray(pre.filter(ImageFilter.GaussianBlur(6))).astype(float)
    fill = bl[..., :3] / np.maximum(bl[..., 3:] / 255, 1e-3)
    rgb = np.where(al > 0.5, rgb, np.where(al > 0.02, rgb * al + fill * (1 - al), fill))
    out = np.dstack([rgb, al * 255]).clip(0, 255).astype(np.uint8)
    Image.fromarray(out, 'RGBA').save(sys.argv[2])
    print('Atlas', len(pick))
