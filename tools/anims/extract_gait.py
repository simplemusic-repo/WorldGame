#!/usr/bin/env python3
"""
Überträgt Laufanimationen (Quaternius-Skelett, GLB, CC0) auf das einfache
Gnom-Skelett. Statt Knochen 1:1 zu kopieren (die Proportionen sind ganz
anders) werden die Bewegungs-Kurven herausgemessen, die unser Rig versteht:

  hip    Oberschenkel vor/zurück (Grad, + = nach vorn), gegen die Senkrechte
  knee   Kniebeugung (Grad)
  abd    Oberschenkel seitlich (Grad, + = nach außen), um den Mittelwert
  arm    Oberarm vor/zurück (Grad, + = nach hinten), um den Mittelwert
  elbow  Ellbogenbeugung (Grad), um den Mittelwert
  bob    Beckenhöhe (Anteil der Beinlänge), um den Mittelwert
  twist  Becken-Drehung um die Hochachse (Grad)
  sway   Becken seitlich kippen (Grad)
  lean   Oberkörper vor/zurück (Grad), um den Mittelwert

Alles für das linke Bein / den linken Arm; rechts = halber Zyklus versetzt
(links und rechts werden dafür gemittelt → sauber symmetrisch).
Phase 0 = Fersenaufsatz links (wie im Spiel).

Aufruf: extract_gait.py walk_loop.glb jog_loop.glb jump_loop.glb > src/character/GaitData.h
"""
import json, struct, sys
import numpy as np

N = 48  # Stützpunkte je Zyklus


def load(path):
    f = open(path, 'rb').read()
    jl, = struct.unpack('<I', f[12:16])
    j = json.loads(f[20:20 + jl])
    off = 20 + jl
    bl, = struct.unpack('<I', f[off:off + 4])
    binb = f[off + 8:off + 8 + bl]

    def acc(i):
        a = j['accessors'][i]
        bv = j['bufferViews'][a['bufferView']]
        n = {'SCALAR': 1, 'VEC3': 3, 'VEC4': 4, 'MAT4': 16}[a['type']]
        o = bv.get('byteOffset', 0) + a.get('byteOffset', 0)
        return np.frombuffer(binb, dtype=np.float32, count=a['count'] * n, offset=o).reshape(a['count'], n)
    return j, acc


def qmat(q):
    x, y, z, w = q
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def slerp(a, b, t):
    d = np.dot(a, b)
    if d < 0: b, d = -b, -d
    if d > 0.9995:
        r = a + (b - a) * t
        return r / np.linalg.norm(r)
    th = np.arccos(d)
    return (np.sin((1 - t) * th) * a + np.sin(t * th) * b) / np.sin(th)


def clip_poses(path):
    j, acc = load(path)
    nodes = j['nodes']
    name = {n['name']: i for i, n in enumerate(nodes)}
    parent = {}
    for i, n in enumerate(nodes):
        for c in n.get('children', []): parent[c] = i
    anim = j['animations'][0]
    tracks = {}
    for c in anim['channels']:
        s = anim['samplers'][c['sampler']]
        tracks[(c['target']['node'], c['target']['path'])] = (acc(s['input'])[:, 0], acc(s['output']))
    dur = max(t[0][-1] for t in tracks.values())

    def sample(node, path, t):
        if (node, path) not in tracks:
            n = nodes[node]
            v = n.get(path)
            if v is None: v = [0, 0, 0, 1] if path == 'rotation' else [0, 0, 0]
            return np.array(v, float)
        ts, vs = tracks[(node, path)]
        k = np.searchsorted(ts, t) - 1
        k = int(np.clip(k, 0, len(ts) - 2))
        u = np.clip((t - ts[k]) / max(ts[k + 1] - ts[k], 1e-6), 0, 1)
        if path == 'rotation': return slerp(vs[k].astype(float), vs[k + 1].astype(float), u)
        return vs[k] * (1 - u) + vs[k + 1] * u

    def world(t, bind=False):
        cache = {}
        def w(i):
            if i in cache: return cache[i]
            if bind:
                n = nodes[i]
                R = qmat(np.array(n.get('rotation', [0, 0, 0, 1]), float))
                T = np.array(n.get('translation', [0, 0, 0]), float)
            else:
                R = qmat(sample(i, 'rotation', t)); T = sample(i, 'translation', t)
            if i in parent:
                PR, PT = w(parent[i]); R, T = PR @ R, PR @ T + PT
            cache[i] = (R, T)
            return R, T
        return {k: w(v) for k, v in name.items()}
    return dur, world


def angle_in(d, fwd, up):
    """Winkel des Knochens (Richtung d) in der Ebene fwd/up, 0 = senkrecht nach unten."""
    return np.degrees(np.arctan2(np.dot(d, fwd), -np.dot(d, up)))


def extract(path, hip_mean):
    dur, world = clip_poses(path)
    rest = world(0.0, bind=True)             # Grundhaltung des Skeletts (aufrecht)
    # Achsen nach der Umrechnung ins Y-oben-System: vorn = +Z (Laufrichtung),
    # oben = +Y, links = +X (dort sitzt der linke Oberschenkel)
    up = np.array([0., 1., 0.]); fw = np.array([0., 0., 1.]); lt = np.array([1., 0., 0.])
    assert rest['thigh_l'][1][0] > rest['thigh_r'][1][0]
    legLen = np.linalg.norm(rest['calf_l'][1] - rest['thigh_l'][1]) + np.linalg.norm(rest['foot_l'][1] - rest['calf_l'][1])

    M = 240
    ts = np.linspace(0, dur, M, endpoint=False)
    out = {k: np.zeros(M) for k in ['hipL', 'hipR', 'kneeL', 'kneeR', 'abdL', 'abdR', 'armL', 'armR',
                                     'elbL', 'elbR', 'footL', 'footR', 'bob', 'twist', 'sway', 'lean']}
    def footPitch(W, R, S):   # Fuß (Knöchel → Ballen) gegen die Waagerechte, + = Spitze hoch, relativ zur Grundhaltung
        f = W['ball_' + S][1] - W['foot_' + S][1]
        b = R['ball_' + S][1] - R['foot_' + S][1]
        return np.degrees(np.arctan2(f[1], f[2])) - np.degrees(np.arctan2(b[1], b[2]))
    P0 = rest['pelvis'][0]
    for i, t in enumerate(ts):
        W = world(t)
        # Körperrahmen des Beckens (Drehung gegenüber der Ruhehaltung)
        B = W['pelvis'][0] @ P0.T
        bf, bu, bl = B @ fw, B @ up, B @ lt
        for s, S in (('L', 'l'), ('R', 'r')):
            th = W['calf_' + S][1] - W['thigh_' + S][1]; th /= np.linalg.norm(th)
            ca = W['foot_' + S][1] - W['calf_' + S][1]; ca /= np.linalg.norm(ca)
            # unser Becken kippt nicht nach vorn → Winkel gegen die Senkrechte messen
            out['hip' + s][i] = angle_in(th, fw, up)
            out['knee' + s][i] = np.degrees(np.arccos(np.clip(np.dot(th, ca), -1, 1)))
            side = lt if s == 'L' else -lt
            out['abd' + s][i] = angle_in(th, side, up)
            ua = W['lowerarm_' + S][1] - W['upperarm_' + S][1]; ua /= np.linalg.norm(ua)
            fa = W['hand_' + S][1] - W['lowerarm_' + S][1]; fa /= np.linalg.norm(fa)
            Sb = W['spine_03'][0] @ rest['spine_03'][0].T
            out['arm' + s][i] = -angle_in(ua, Sb @ fw, Sb @ up)          # + = nach hinten
            out['elb' + s][i] = np.degrees(np.arccos(np.clip(np.dot(ua, fa), -1, 1)))
            out['foot' + s][i] = footPitch(W, rest, S)
        out['bob'][i] = np.dot(W['pelvis'][1], up) / legLen
        # Becken: Drehung um die Hochachse und seitliches Kippen
        out['twist'][i] = np.degrees(np.arctan2(np.dot(bf, lt), np.dot(bf, fw)))
        out['sway'][i] = np.degrees(np.arctan2(np.dot(bl, up), np.dot(bl, lt)))
        sp = W['neck_01'][1] - W['spine_01'][1]; sp /= np.linalg.norm(sp)
        out['lean'][i] = np.degrees(np.arctan2(np.dot(sp, fw), np.dot(sp, up)))

    # Phase 0 = Fersenaufsatz links: nach dem weitesten Vorschwingen des
    # linken Oberschenkels streckt sich das Knie → dort setzt die Ferse auf
    kmax = int(np.argmax(out['hipL']))
    win = [(kmax + d) % M for d in range(M // 3)]
    k0 = min(win, key=lambda k: out['kneeL'][k])
    roll = lambda a, k: np.roll(a, -k)
    h = M // 2
    res = {}
    for key in ['hip', 'knee', 'abd', 'arm', 'elb', 'foot']:
        L = roll(out[key + 'L'], k0); R = roll(out[key + 'R'], k0 + h)
        res[key] = (L + R) / 2
    for key in ['bob', 'twist', 'sway', 'lean']:
        a = roll(out[key], k0)
        # Körperkurven: Grundschwingung mit doppelter Frequenz bzw. gegengleich symmetrisieren
        if key in ('bob', 'lean'): a = (a + np.roll(a, -h)) / 2
        else: a = (a - np.roll(a, -h)) / 2
        res[key] = a
    for key in ['abd', 'arm', 'elb', 'bob', 'twist', 'sway', 'lean']:
        res[key] = res[key] - res[key].mean()
    # Das Quaternius-Becken ist nach vorn gekippt, der Oberkörper gleicht das
    # aus. Unser Gnom steht aufrecht → Beinschwung um eine natürliche Mitte
    # legen (Ganganalyse: Gehen ~8°, Rennen ~15° mittlere Hüftbeugung)
    res['hip'] = res['hip'] - res['hip'].mean() + hip_mean
    # auf N Stützpunkte herunterrechnen
    idx = (np.arange(N) * M) // N
    return dur, {k: v[idx] for k, v in res.items()}


def extract_jump(path, M=24):
    """Sprung (Flugphase, Schleife): Pose je Seite, absolute Winkel in Grad."""
    dur, world = clip_poses(path)
    rest = world(0.0, bind=True)
    up = np.array([0., 1., 0.]); fw = np.array([0., 0., 1.]); lt = np.array([1., 0., 0.])
    keys = ['hipL', 'hipR', 'kneeL', 'kneeR', 'abdL', 'abdR', 'armL', 'armR', 'armAbdL', 'armAbdR',
            'elbL', 'elbR', 'footL', 'footR', 'lean']
    out = {k: np.zeros(M) for k in keys}
    for i, t in enumerate(np.linspace(0, dur, M, endpoint=False)):
        W = world(t)
        Sb = W['spine_03'][0] @ rest['spine_03'][0].T
        for s, S in (('L', 'l'), ('R', 'r')):
            side = lt if s == 'L' else -lt
            th = W['calf_' + S][1] - W['thigh_' + S][1]; th /= np.linalg.norm(th)
            ca = W['foot_' + S][1] - W['calf_' + S][1]; ca /= np.linalg.norm(ca)
            out['hip' + s][i] = angle_in(th, fw, up)
            out['knee' + s][i] = np.degrees(np.arccos(np.clip(np.dot(th, ca), -1, 1)))
            out['abd' + s][i] = np.degrees(np.arcsin(np.clip(np.dot(th, side), -1, 1)))
            ua = W['lowerarm_' + S][1] - W['upperarm_' + S][1]; ua /= np.linalg.norm(ua)
            fa = W['hand_' + S][1] - W['lowerarm_' + S][1]; fa /= np.linalg.norm(fa)
            out['arm' + s][i] = -np.degrees(np.arcsin(np.clip(np.dot(ua, Sb @ fw), -1, 1)))
            out['armAbd' + s][i] = angle_in(ua, Sb @ side, Sb @ up)
            out['elb' + s][i] = np.degrees(np.arccos(np.clip(np.dot(ua, fa), -1, 1)))
            f = W['ball_' + S][1] - W['foot_' + S][1]; b = rest['ball_' + S][1] - rest['foot_' + S][1]
            out['foot' + s][i] = np.degrees(np.arctan2(f[1], f[2])) - np.degrees(np.arctan2(b[1], b[2]))
        sp = W['neck_01'][1] - W['spine_01'][1]; sp /= np.linalg.norm(sp)
        out['lean'][i] = np.degrees(np.arctan2(np.dot(sp, fw), np.dot(sp, up)))
    return dur, out


def main():
    names = ['Walk', 'Jog']
    print('#pragma once')
    print('// Automatisch erzeugt von tools/anims/extract_gait.py – nicht von Hand ändern.')
    print('// Quelle: Quaternius-Animationen (walk_loop, jog_fwd_loop), CC0 1.0.')
    print('// Je Kurve %d Werte über einen Doppelschritt, Phase 0 = Fersenaufsatz links.' % N)
    print('namespace wg::gait {')
    print('constexpr int kN = %d;' % N)
    for nm, path, hm in zip(names, sys.argv[1:3], (8.0, 15.0)):
        dur, r = extract(path, hm)
        print('// %s: Zyklus %.3f s' % (nm, dur))
        print('constexpr float k%sDuration = %.4ff;' % (nm, dur))
        for key in ['hip', 'knee', 'abd', 'arm', 'elb', 'foot', 'bob', 'twist', 'sway', 'lean']:
            fmt = '%.4ff' if key == 'bob' else '%.2ff'
            vals = ', '.join(fmt % v for v in r[key])
            print('constexpr float k%s_%s[kN] = { %s };' % (nm, key, vals))
            print('// %s %s: min %.2f max %.2f' % (nm, key, r[key].min(), r[key].max()), file=sys.stderr)
    if len(sys.argv) > 3:
        dur, r = extract_jump(sys.argv[3])
        print('// Sprung (Flugphase, Schleife): Zyklus %.3f s, absolute Winkel je Seite' % dur)
        print('constexpr int kJumpN = %d;' % len(r['hipL']))
        print('constexpr float kJumpDuration = %.4ff;' % dur)
        for key, v in r.items():
            print('constexpr float kJump_%s[kJumpN] = { %s };' % (key, ', '.join('%.2ff' % x for x in v)))
            print('// Jump %s: min %.1f max %.1f' % (key, v.min(), v.max()), file=sys.stderr)
    print('} // namespace wg::gait')


if __name__ == '__main__':
    main()
