#!/usr/bin/env python3
"""
Wandelt das Gnom-Modell (GLB ohne Skelett, z. B. aus Tripo/Meshy) in das
Spielformat um und gibt ihm ein einfaches Skelett ("Auto-Rig"):

  - Ausrichtung: Blick nach +z, Füße auf y = 0, Höhe 1.0
  - Gewichte je Knochen aus dem Abstand zu Knochen-Strecken
    (Becken, Oberkörper, Kopf, Ober-/Unterschenkel, Ober-/Unterarm)
  - Farbtextur verkleinert auf 1024 px (JPEG)

Jede Figur hat eigene Proportionen → eigene Knochen-Strecken und
Drehpunkte (PRESETS unten).

Ausgabe: assets/models/<id>.wgm  +  assets/models/<id>_color.jpg

Format .wgm (little endian):
  char[4] "WGM2", u32 vertexCount, u32 indexCount, u32 boneCount
  f32 pivot[boneCount][3]        Drehpunkt je Knochen (Modellraum)
  vertex: f32 pos[3], f32 normal[3], f32 uv[2], u8 bone[4], u8 weight[4]
  u16 index[indexCount]

Aufruf: python3 tools/models/convert_gnome.py tools/models/source/gnome.glb assets/models gnome
        python3 tools/models/convert_gnome.py tools/models/source/gnomin.glb assets/models gnomin
"""
import io, json, struct, sys
import numpy as np
from PIL import Image

# Knochen (Reihenfolge = Index im Spiel, siehe src/character/GnomeModel.h)
BONES = ["pelvis", "spine", "head",
         "thighL", "shinL", "thighR", "shinR",
         "upperArmL", "foreArmL", "upperArmR", "foreArmR",
         "footL", "footR", "hair"]

# Proportionen je Figur (Höhe = 1, x = links(+), y = oben, z = vorne)
PRESETS = {
    # Gnom mit Bart: lange Beine, Bart gehört zum Kopf
    "gnome": dict(pelvis=(0.30, 0.40), spine=(0.42, 0.62), neck=0.64, headRigid=0.70,
                  hipX=0.10, hipY=0.34, kneeY=0.18, shoulder=(0.15, 0.58), elbow=(0.215, 0.43), hand=(0.28, 0.24),
                  hairPivot=0.88, hairFrom=0.90, hairTo=0.99, hairSideFrom=None),
    # Gnomin mit Rock und Zöpfen: kürzere Beine, tiefere Schultern
    "gnomin": dict(pelvis=(0.22, 0.32), spine=(0.34, 0.57), neck=0.60, headRigid=0.64,
                   hipX=0.075, hipY=0.27, kneeY=0.13, shoulder=(0.15, 0.53), elbow=(0.21, 0.40), hand=(0.27, 0.24),
                   hairPivot=0.86, hairFrom=0.93, hairTo=1.0, hairSideFrom=(0.10, 0.19, 0.78, 0.85)),
}

def segments(c):
    s = {}
    s["pelvis"] = [((0, c["pelvis"][0], 0), (0, c["pelvis"][1], 0))]
    s["spine"]  = [((0, c["spine"][0], 0), (0, c["spine"][1], 0))]
    s["head"]   = [((0, c["neck"] + 0.02, 0), (0, 0.92, 0))]
    s["hair"]   = [((0, 2.0, 0), (0, 2.0, 0))]   # Gewichte werden unten gesetzt
    hx, hy, ky = c["hipX"], c["hipY"], c["kneeY"]
    (shx, shy), (ex, ey), (hdx, hdy) = c["shoulder"], c["elbow"], c["hand"]
    for side, sx in (("L", 1), ("R", -1)):
        s["thigh" + side]    = [((hx * sx, hy - 0.01, 0), (hx * sx, ky + 0.01, 0))]
        s["shin" + side]     = [((hx * sx, ky - 0.01, 0), (hx * sx, 0.075, 0))]
        # Fuß: vom Knöchel über die Ferse bis zur Spitze (kippt mit dem Boden)
        s["foot" + side]     = [((hx * sx, 0.045, -0.03), (hx * sx, 0.03, 0.10))]
        s["upperArm" + side] = [((shx * sx, shy, 0), ((ex - 0.005) * sx, ey + 0.01, 0))]
        s["foreArm" + side]  = [((ex * sx, ey - 0.01, 0), (hdx * sx, hdy, 0))]
    return s

def pivots(c):
    hx, hy, ky = c["hipX"], c["hipY"], c["kneeY"]
    (shx, shy), (ex, ey) = c["shoulder"], c["elbow"]
    return [(0, (c["pelvis"][0] + c["pelvis"][1]) * 0.5 + 0.01, 0), (0, c["spine"][0] - 0.01, 0), (0, c["neck"], 0),
            (hx, hy, 0), (hx, ky, 0), (-hx, hy, 0), (-hx, ky, 0),
            (shx, shy, 0), (ex, ey, 0), (-shx, shy, 0), (-ex, ey, 0),
            (hx, 0.06, 0), (-hx, 0.06, 0), (0, c["hairPivot"], 0)]

def seg_dist(P, a, b):
    a, b = np.array(a, float), np.array(b, float)
    ab = b - a
    t = np.clip(((P - a) @ ab) / max(ab @ ab, 1e-12), 0, 1)
    return np.linalg.norm(P - (a + t[:, None] * ab), axis=1)

def load_glb(path):
    f = open(path, "rb").read()
    jl, = struct.unpack("<I", f[12:16])
    j = json.loads(f[20:20 + jl])
    bo = 20 + jl
    bl, = struct.unpack("<I", f[bo:bo + 4])
    blob = f[bo + 8:bo + 8 + bl]
    def acc(i):
        a = j["accessors"][i]
        ct = {5126: np.float32, 5125: np.uint32, 5123: np.uint16}[a["componentType"]]
        n = {"SCALAR": 1, "VEC2": 2, "VEC3": 3}[a["type"]]
        v = j["bufferViews"][a["bufferView"]]
        off = v.get("byteOffset", 0) + a.get("byteOffset", 0)
        x = np.frombuffer(blob, ct, a["count"] * n, off)
        return x.reshape(-1, n) if n > 1 else x
    prim = j["meshes"][0]["primitives"][0]
    P = acc(prim["attributes"]["POSITION"]).astype(np.float64)
    N = acc(prim["attributes"]["NORMAL"]).astype(np.float64)
    T = acc(prim["attributes"]["TEXCOORD_0"]).astype(np.float32)
    I = acc(prim["indices"]).astype(np.uint32)
    mat = j["materials"][prim.get("material", 0)]
    img = j["images"][j["textures"][mat["pbrMetallicRoughness"]["baseColorTexture"]["index"]]["source"]]
    v = j["bufferViews"][img["bufferView"]]
    color = Image.open(io.BytesIO(blob[v.get("byteOffset", 0):v.get("byteOffset", 0) + v["byteLength"]])).convert("RGB")
    return P, N, T, I, color

def main(src, outdir, mid="gnome"):
    cfg = PRESETS[mid]
    P, N, T, I, color = load_glb(src)
    # Modell schaut nach +x → drehen, damit es nach +z schaut
    rot = lambda V: np.stack([-V[:, 2], V[:, 1], V[:, 0]], 1)
    P, N = rot(P), rot(N)
    P[:, 1] -= P[:, 1].min()
    P /= P[:, 1].max()
    P[:, 0] -= (P[:, 0].max() + P[:, 0].min()) * 0.5
    P[:, 2] -= (P[:, 2].max() + P[:, 2].min()) * 0.5

    segs = segments(cfg)
    D = np.stack([np.min([seg_dist(P, a, b) for a, b in segs[name]], axis=0) for name in BONES], 1)
    # Seiten nie vermischen: linke Gliedmaßen nur für x > -0.02 usw.
    side = np.array([0, 0, 0, 1, 1, -1, -1, 1, 1, -1, -1, 1, -1, 0])
    for k, sgn in enumerate(side):
        if sgn: D[sgn * P[:, 0] < -0.015, k] = 1e3
    # Rumpf-Flanken unter den Achseln gehören zum Oberkörper, nie zum Arm
    # (sonst wird der Körper breiter, wenn die Arme hochgehen)
    shx, shy = cfg["shoulder"]
    flank = (np.abs(P[:, 0]) < shx - 0.015) & (P[:, 1] < shy - 0.01)
    for k in (BONES.index("upperArmL"), BONES.index("upperArmR"), BONES.index("foreArmL"), BONES.index("foreArmR")):
        D[flank, k] = 1e3
    # Neben dem herabhängenden Arm: was zwischen Arm-Achse und Körper liegt und
    # nach AUSSEN zeigt (Normale), ist Jacke/Flanke → nie Arm. Nur die Innenseite
    # des Arms zeigt zum Körper. So bleibt der Körper beim Armheben unverändert.
    (ex, ey) = cfg["elbow"]; (hdx, hdy) = cfg["hand"]
    for sgn, ua, fa in ((1, "upperArmL", "foreArmL"), (-1, "upperArmR", "foreArmR")):
        x = P[:, 0] * sgn; y = P[:, 1]; nx = N[:, 0] * sgn
        # Achse des Arms in dieser Höhe (Schulter → Ellbogen → Hand)
        axU = shx + (shy - y) / max(shy - ey, 1e-3) * (ex - shx)
        axF = ex + (ey - y) / max(ey - hdy, 1e-3) * (hdx - ex)
        ax = np.where(y > ey, axU, axF)
        # Hand mit Fingern (bis unter den Handpunkt) bleibt Arm
        hy0, hy1 = hdy + 0.03, hdy - 0.12
        ty = np.clip((hy0 - y) / (hy0 - hy1), 0, 1)
        dHand = np.sqrt((x - hdx) ** 2 + (y - (hy0 + (hy1 - hy0) * ty)) ** 2)
        body = (y < shy - 0.03) & (y > hdy - 0.10) & (x < ax - 0.03) & (nx > 0.1) & (dHand > 0.065)
        # Abstand zur Arm-Achse quer zum Arm (zum Körper/nach unten hin): was
        # deutlich unter bzw. innen neben dem Arm liegt, ist Jacke/Weste → Körper
        def perp(ax0, ay0, ax1, ay1):
            dx, dy = ax1 - ax0, ay1 - ay0
            L = max(np.hypot(dx, dy), 1e-6); dx, dy = dx / L, dy / L
            return (x - ax0) * (-dy) * -1 + (y - ay0) * dx * -1   # + = zur Körperseite/unten
        sU = perp(shx, shy, ex, ey)
        sF = perp(ex, ey, hdx, hdy)
        sPerp = np.where(y > ey, sU, sF)
        body |= (y < shy + 0.01) & (sPerp > 0.052) & (dHand > 0.05)
        # tiefer innen (unterhalb des Ellbogens): Rock, Taschen, Rollen gehören zum Körper
        body |= (y < ey - 0.04) & (y > hdy - 0.10) & (x < ax - 0.05) & (dHand > 0.05)
        for k in (BONES.index(ua), BONES.index(fa)):
            D[body, k] = 1e3
        print(f"Seite {sgn}: {int(body.sum())} Punkte der Flanke vom Arm gelöst")
    # Kopf bekommt alles oberhalb des Halses fest, nichts darunter außer dem Bart
    hr = cfg["headRigid"]
    D[P[:, 1] > hr, :] = 1e3; D[P[:, 1] > hr, 2] = 0.0
    W = 1.0 / np.maximum(D, 0.004) ** 6
    # Unterhalb der Schulter nie zwischen Arm und Körper mischen (sonst ziehen
    # sich Fäden/Spitzen, wenn der Arm sich hebt): jeder Punkt gehört ganz
    # zum Arm oder ganz zum Körper
    arm = np.zeros(len(BONES), bool)
    for nme in ("upperArmL", "foreArmL", "upperArmR", "foreArmR"): arm[BONES.index(nme)] = True
    below = P[:, 1] < shy - 0.05
    domArm = arm[np.argmax(W, 1)]
    W[np.ix_(below & domArm, ~arm)] = 0.0
    W[np.ix_(below & ~domArm, arm)] = 0.0
    W = np.maximum(W, 1e-12)
    # Haare: Spitzen (bzw. Zöpfe) hängen weich am Haar-Knochen und wippen beim Laufen
    def sm(a, b, v): t = np.clip((v - a) / (b - a), 0, 1); return t * t * (3 - 2 * t)
    hw = sm(cfg["hairFrom"], cfg["hairTo"], P[:, 1])
    if cfg["hairSideFrom"]:
        x0, x1, y0, y1 = cfg["hairSideFrom"]
        hw = np.maximum(hw, sm(x0, x1, np.abs(P[:, 0])) * sm(y0, y1, P[:, 1]))
    hw *= (P[:, 1] > hr)
    hi, he = BONES.index("hair"), BONES.index("head")
    m = hw > 0.01
    W[m, :] = 1e-12
    W[m, he] = 1.0 - hw[m] + 1e-6
    W[m, hi] = hw[m]
    order = np.argsort(-W, axis=1)[:, :4]
    w4 = np.take_along_axis(W, order, 1)
    w4 /= w4.sum(1, keepdims=True)
    wq = np.round(w4 * 255).astype(int)
    wq[:, 0] += 255 - wq.sum(1)     # Summe genau 255

    vcount, icount = len(P), len(I)
    out = io.BytesIO()
    out.write(b"WGM2" + struct.pack("<III", vcount, icount, len(BONES)))
    out.write(np.array(pivots(cfg), "<f4").tobytes())
    vt = np.zeros(vcount, dtype=[("p", "<f4", 3), ("n", "<f4", 3), ("uv", "<f4", 2), ("b", "u1", 4), ("w", "u1", 4)])
    vt["p"], vt["n"], vt["uv"], vt["b"], vt["w"] = P, N, T, order.astype(np.uint8), wq.astype(np.uint8)
    out.write(vt.tobytes())
    out.write(I.astype("<u2").tobytes())
    open(f"{outdir}/{mid}.wgm", "wb").write(out.getvalue())
    color.resize((1024, 1024), Image.LANCZOS).save(f"{outdir}/{mid}_color.jpg", quality=90)
    print(f"{vcount} Ecken, {icount // 3} Dreiecke, {len(BONES)} Knochen")
    return P, T, I, order, w4

if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2], sys.argv[3] if len(sys.argv) > 3 else "gnome")
