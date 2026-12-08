#!/usr/bin/env python3
"""
Software-Vorschau einer Szene aus dump_scene (Boden + Gnom), mit derselben
Beleuchtung wie die Spiel-Shader (fs_terrain.sc / fs_char.sc).

  ./dump_scene world_1min.bin 47.75 9.60 > scene.txt
  python render_scene.py scene.txt preview_scene.png
"""
import sys
import numpy as np
from PIL import Image

W, H = 1280, 720
LIGHT = -np.array([-0.5, -0.75, 0.45]); LIGHT /= np.linalg.norm(LIGHT)
SUN = np.array([1.0, 0.96, 0.88])
SKY = np.array([0x9D, 0xD3, 0xF5]) / 255.0


def sat(lit, k):
    lum = lit @ np.array([0.299, 0.587, 0.114])
    return np.clip(lum[:, None] + (lit - lum[:, None]) * k, 0, 1)


def shade_terrain(col, n, v, dist):
    ndl = n @ LIGHT
    band = np.where(ndl > 0.55, 1.0, np.where(ndl > 0.2, 0.8, np.where(ndl > -0.1, 0.62, 0.5)))
    band = band + (ndl - 0.6) * 0.35
    lit = sat(col * (SUN * band[:, None] + 0.55 * 0.35), 1.25)
    fog = np.clip((dist - 60000) / 420000, 0, 1)[:, None] * 0.85
    return lit * (1 - fog) + SKY * fog


def shade_char(col, n, v, dist):
    ndl = n @ LIGHT
    band = np.where(ndl > 0.45, 1.0, np.where(ndl > 0.05, 0.78, 0.58))
    lit = col * (SUN * band[:, None] + 0.55 * 0.35)
    ndv = np.sum(n * v, axis=1)
    rim = np.clip((1 - np.maximum(ndv, 0) - 0.62) / 0.1, 0, 1) * (ndl > 0)
    lit = lit + rim[:, None] * 0.22 * SUN
    edge = 1 - np.clip((np.abs(ndv) - 0.12) / 0.08, 0, 1)
    lit = lit * (1 - edge[:, None]) + col * 0.22 * edge[:, None]
    return sat(lit, 1.2)


def main():
    data = np.loadtxt(sys.argv[1])
    P = data[:, :18].reshape(-1, 3, 6)
    pos, nrm = P[:, :, :3], P[:, :, 3:]
    col = data[:, 18:21] / 255.0
    mat = data[:, 21].astype(int)

    g = pos[mat == 0][:, :, 1].min()          # Füße des Gnoms
    eye = np.array([0.0, g + 2.3, -5.0])
    tgt = np.array([0.0, g + 0.9, 3.0])
    f = tgt - eye; f /= np.linalg.norm(f)
    r = np.cross(f, [0, 1, 0]); r /= np.linalg.norm(r)
    u = np.cross(r, f)
    R = np.array([r, u, -f])

    cam = (pos - eye) @ R.T
    zf = -cam[:, :, 2]
    s = (H / 2) / np.tan(np.radians(60 / 2))
    keep = (zf > 0.05).all(axis=1)
    sx = W / 2 + cam[:, :, 0] / np.maximum(zf, 1e-3) * s
    sy = H / 2 - cam[:, :, 1] / np.maximum(zf, 1e-3) * s

    img = np.ones((H, W, 3)) * SKY
    zbuf = np.full((H, W), np.inf)
    for i in np.flatnonzero(keep):
        x0, y0 = int(max(np.floor(sx[i].min()), 0)), int(max(np.floor(sy[i].min()), 0))
        x1, y1 = int(min(np.ceil(sx[i].max()), W - 1)), int(min(np.ceil(sy[i].max()), H - 1))
        if x1 < x0 or y1 < y0:
            continue
        px, py = np.meshgrid(np.arange(x0, x1 + 1) + 0.5, np.arange(y0, y1 + 1) + 0.5)
        (ax, bx, cx), (ay, by, cy) = sx[i], sy[i]
        d = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy)
        if abs(d) < 1e-9:
            continue
        w0 = ((by - cy) * (px - cx) + (cx - bx) * (py - cy)) / d
        w1 = ((cy - ay) * (px - cx) + (ax - cx) * (py - cy)) / d
        w2 = 1 - w0 - w1
        m = (w0 >= 0) & (w1 >= 0) & (w2 >= 0)
        if not m.any():
            continue
        z = w0 * zf[i, 0] + w1 * zf[i, 1] + w2 * zf[i, 2]
        sub = zbuf[y0:y1 + 1, x0:x1 + 1]
        upd = m & (z < sub)
        if not upd.any():
            continue
        n = (w0[..., None] * nrm[i, 0] + w1[..., None] * nrm[i, 1] + w2[..., None] * nrm[i, 2])[upd]
        n /= np.linalg.norm(n, axis=1, keepdims=True)
        wp = (w0[..., None] * pos[i, 0] + w1[..., None] * pos[i, 1] + w2[..., None] * pos[i, 2])[upd]
        v = eye - wp
        dist = np.linalg.norm(v, axis=1)
        v /= dist[:, None]
        c = np.tile(col[i], (len(n), 1))
        sub[upd] = z[upd]
        shade = shade_char if mat[i] == 0 else shade_terrain
        img[y0:y1 + 1, x0:x1 + 1][upd] = shade(c, n, v, dist)

    Image.fromarray((np.clip(img, 0, 1) * 255).astype(np.uint8)).save(sys.argv[2])
    print("gespeichert:", sys.argv[2])


if __name__ == "__main__":
    main()
