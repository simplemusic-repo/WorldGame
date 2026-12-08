#!/usr/bin/env python3
"""
Software-Vorschau des Gnoms (ohne Grafikkarte), gleiche Beleuchtung wie
shaders/cel/fs_char.sc: harte Lichtstufen, Randlicht, dunkle Kontur.

  ./dump_gnome > gnome.txt
  python render_gnome.py gnome.txt preview_gnome.png
"""
import sys
import numpy as np
from PIL import Image

W = H = 520
LIGHT = -np.array([-0.5, -0.75, 0.45]); LIGHT /= np.linalg.norm(LIGHT)
SKY = np.array([0x9D, 0xD3, 0xF5]) / 255.0


def look_at(eye, target):
    f = target - eye; f /= np.linalg.norm(f)
    r = np.cross(f, [0, 1, 0]); r /= np.linalg.norm(r)
    u = np.cross(r, f)
    return np.array([r, u, -f]), eye


def shade(col, n, v):
    ndl = n @ LIGHT
    band = np.where(ndl > 0.45, 1.0, np.where(ndl > 0.05, 0.78, 0.58))
    lit = col * (np.array([1.0, 0.96, 0.88]) * band[:, None] + 0.55 * 0.35)
    ndv = np.sum(n * v, axis=1)
    rim = np.clip((1 - np.maximum(ndv, 0) - 0.62) / 0.1, 0, 1) * (ndl > 0)
    lit += rim[:, None] * 0.22
    edge = 1 - np.clip((np.abs(ndv) - 0.12) / 0.08, 0, 1)
    lit = lit * (1 - edge[:, None]) + col * 0.22 * edge[:, None]
    lum = lit @ np.array([0.299, 0.587, 0.114])
    lit = lum[:, None] + (lit - lum[:, None]) * 1.2
    return np.clip(lit, 0, 1)


def render(tris, eye, target, fov=30):
    R, e = look_at(np.array(eye, float), np.array(target, float))
    P = tris[:, :, :3] - e                  # (n,3,3)
    N = tris[:, :, 3:6]
    C = tris[:, 0, 6:9] / 255.0
    cam = P @ R.T                            # Kameraraum, -z = vorne
    zf = -cam[:, :, 2]
    s = (H / 2) / np.tan(np.radians(fov / 2))
    sx = W / 2 + cam[:, :, 0] / zf * s
    sy = H / 2 - cam[:, :, 1] / zf * s

    img = np.ones((H, W, 3)) * SKY
    # Boden: grünes Gras, nach hinten in Dunst
    yy = np.arange(H)[:, None]
    img[yy[:, 0] > H * 0.62] = np.array([0.45, 0.70, 0.34])
    zbuf = np.full((H, W), np.inf)
    # Schatten-Ellipse
    yv, xv = np.mgrid[0:H, 0:W]

    for i in range(len(tris)):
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
        n = (w0[..., None] * N[i, 0] + w1[..., None] * N[i, 1] + w2[..., None] * N[i, 2])[upd]
        n /= np.linalg.norm(n, axis=1, keepdims=True)
        wp = (w0[..., None] * tris[i, 0, :3] + w1[..., None] * tris[i, 1, :3] + w2[..., None] * tris[i, 2, :3])[upd]
        v = e - wp; v /= np.linalg.norm(v, axis=1, keepdims=True)
        sub[upd] = z[upd]
        img[y0:y1 + 1, x0:x1 + 1][upd] = shade(np.tile(C[i], (len(n), 1)), n, v)
    return img


def main():
    data = np.loadtxt(sys.argv[1])
    tris = np.zeros((len(data), 3, 9))
    for k in range(3):
        tris[:, k, :6] = data[:, k * 6:k * 6 + 6]
    tris[:, :, 6:9] = data[:, 18:21][:, None, :]
    views = [
        ("vorne", (1.1, 0.95, 2.2), (0, 0.48, 0)),
        ("WoW-Sicht (hinten oben)", (-0.6, 1.7, -2.4), (0, 0.55, 0)),
        ("Seite", (2.4, 0.8, 0.3), (0, 0.48, 0)),
    ]
    imgs = [render(tris, eye, tgt) for _, eye, tgt in views]
    out = np.concatenate(imgs, axis=1)
    Image.fromarray((out * 255).astype(np.uint8)).save(sys.argv[2])
    print("gespeichert:", sys.argv[2])


if __name__ == "__main__":
    main()
