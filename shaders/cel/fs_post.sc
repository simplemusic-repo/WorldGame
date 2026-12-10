$input v_info

// ─────────────────────────────────────────────────────────────
//  Bild-Nachbearbeitung: Szenenbild auf den Bildschirm
//  1. weiche Kantenglättung (FXAA-Verfahren): findet harte Helligkeits-
//     sprünge, folgt der Kante ein Stück und mischt quer dazu – glättet
//     auch, was MSAA nicht erfasst (ausgestanzte Ränder, Shader-Kanten)
//  2. beim Hochskalieren (Auflösung < 100 %) leicht nachschärfen
// ─────────────────────────────────────────────────────────────

#include <bgfx_shader.sh>

SAMPLER2D(s_scene, 0);
SAMPLER2D(s_blur, 1);  // stark weichgezeichnetes Bild (¼ Größe): Glanz und Tiefenwirkung
uniform vec4 u_post;   // xy = Größe eines Szenen-Pixels (uv), z = Kantenglättung an, w = Nachschärfen
uniform vec4 u_grade;  // x = Farbstimmung an (0/1), y = Glanz, z = Tiefenwirkung (lokaler Kontrast), w = Vignette
uniform vec4 u_water;  // x = Kamera unter Wasser (0…1), y = Zeit (s), z = Tiefe der Kamera unter der Oberfläche (m)

float lumaOf(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }
vec3  tap(vec2 uv)   { return texture2DLod(s_scene, uv, 0.0).rgb; }

void main()
{
    vec2  uv = v_info;
    vec2  px = u_post.xy;
    // unter Wasser: das Bild wabbert langsam (zwei sanfte, gegenläufige Wellen)
    float uw = u_water.x;
    if (uw > 0.001)
    {
        float t = u_water.y;
        uv += vec2(sin(uv.y * 11.0 + t * 1.15) + 0.5 * sin(uv.y * 23.0 - t * 0.8),
                   cos(uv.x * 9.0 + t * 0.95) + 0.5 * cos(uv.x * 19.0 + t * 1.3)) * 0.0032 * uw;
    }
    vec3  cM = tap(uv);
    vec3  col = cM;

    if (u_post.z > 0.5)
    {
        float lM = lumaOf(cM);
        float lN = lumaOf(tap(uv + vec2(0.0, -px.y)));
        float lS = lumaOf(tap(uv + vec2(0.0,  px.y)));
        float lW = lumaOf(tap(uv + vec2(-px.x, 0.0)));
        float lE = lumaOf(tap(uv + vec2( px.x, 0.0)));
        float lMin = min(lM, min(min(lN, lS), min(lW, lE)));
        float lMax = max(lM, max(max(lN, lS), max(lW, lE)));
        float range = lMax - lMin;
        // nur echte Kanten (dunkle Bereiche empfindlicher)
        if (range > max(0.0312, lMax * 0.125))
        {
            float lNW = lumaOf(tap(uv + vec2(-px.x, -px.y)));
            float lNE = lumaOf(tap(uv + vec2( px.x, -px.y)));
            float lSW = lumaOf(tap(uv + vec2(-px.x,  px.y)));
            float lSE = lumaOf(tap(uv + vec2( px.x,  px.y)));
            // waagerechte oder senkrechte Kante?
            float edgeH = abs(lNW + lNE - 2.0 * lN) + 2.0 * abs(lW + lE - 2.0 * lM) + abs(lSW + lSE - 2.0 * lS);
            float edgeV = abs(lNW + lSW - 2.0 * lW) + 2.0 * abs(lN + lS - 2.0 * lM) + abs(lNE + lSE - 2.0 * lE);
            bool  horz  = edgeH >= edgeV;
            float l1 = horz ? lN : lW;
            float l2 = horz ? lS : lE;
            float g1 = abs(l1 - lM), g2 = abs(l2 - lM);
            bool  first = g1 >= g2;
            float gScaled = 0.25 * max(g1, g2);
            float stepL = horz ? px.y : px.x;
            float lLocal = 0.5 * (first ? l1 + lM : l2 + lM);
            if (first) stepL = -stepL;
            vec2 cur = uv;
            if (horz) cur.y += stepL * 0.5; else cur.x += stepL * 0.5;
            // der Kante in beide Richtungen folgen
            vec2 off = horz ? vec2(px.x, 0.0) : vec2(0.0, px.y);
            vec2 p1 = cur - off, p2 = cur + off;
            float e1 = lumaOf(tap(p1)) - lLocal, e2 = lumaOf(tap(p2)) - lLocal;
            bool  d1 = abs(e1) >= gScaled, d2 = abs(e2) >= gScaled;
            float stepsQ[6];
            stepsQ[0] = 1.5; stepsQ[1] = 2.0; stepsQ[2] = 2.0; stepsQ[3] = 2.0; stepsQ[4] = 4.0; stepsQ[5] = 8.0;
            for (int i = 0; i < 6; ++i)
            {
                if (d1 && d2) break;
                if (!d1) { p1 -= off * stepsQ[i]; e1 = lumaOf(tap(p1)) - lLocal; d1 = abs(e1) >= gScaled; }
                if (!d2) { p2 += off * stepsQ[i]; e2 = lumaOf(tap(p2)) - lLocal; d2 = abs(e2) >= gScaled; }
            }
            float dist1 = horz ? uv.x - p1.x : uv.y - p1.y;
            float dist2 = horz ? p2.x - uv.x : p2.y - uv.y;
            bool  near1 = dist1 < dist2;
            float distF = min(dist1, dist2);
            float edgeLen = dist1 + dist2;
            float pixOff = -distF / edgeLen + 0.5;
            bool  lCenterSmaller = lM < lLocal;
            bool  correct = ((near1 ? e1 : e2) < 0.0) != lCenterSmaller;
            float finalOff = correct ? pixOff : 0.0;
            // Unterpixel-Glättung (einzelne helle/dunkle Pünktchen)
            float lAvg = (2.0 * (lN + lS + lW + lE) + lNW + lNE + lSW + lSE) / 12.0;
            float sub = clamp(abs(lAvg - lM) / range, 0.0, 1.0);
            sub = (-2.0 * sub + 3.0) * sub * sub;
            finalOff = max(finalOff, sub * sub * 0.75);
            vec2 fuv = uv;
            if (horz) fuv.y += finalOff * stepL; else fuv.x += finalOff * stepL;
            col = tap(fuv);
        }
    }
    // beim Hochskalieren dezent nachschärfen (kleines Kreuz)
    if (u_post.w > 0.001)
    {
        vec3 blur = (tap(uv + vec2(px.x, 0.0)) + tap(uv - vec2(px.x, 0.0)) + tap(uv + vec2(0.0, px.y)) + tap(uv - vec2(0.0, px.y))) * 0.25;
        col = clamp(col + (cM - blur) * u_post.w, 0.0, 1.0);
    }

    // ── Ferne weichzeichnen (Alpha der Szene = Schärfe; Himmel bleibt scharf) ──
    if (u_grade.x > 0.5)
    {
        float sharp = texture2DLod(s_scene, uv, 0.0).a;
        vec3  far   = texture2D(s_blur, uv).rgb;
        col = mix(col, far, 1.0 - sharp);   // im Dunst ganz weich (nur Silhouetten)
    }
    // ── Farbstimmung wie in gemalten Abenteuerspielen ──────────
    if (u_grade.x > 0.5)
    {
        vec3  blur = texture2D(s_blur, uv).rgb;
        float L    = lumaOf(col);
        float Lb   = lumaOf(blur);
        // Tiefenwirkung: lokaler Kontrast (Dinge heben sich vom Hintergrund ab,
        // Ecken und Spalten werden dunkler – wie Umgebungsverdeckung)
        // vor allem abdunkeln (Spalten, Ränder), kaum aufhellen → keine hellen Säume
        float detail = clamp(L - Lb, -0.12, 0.05);   // dunkle Dinge vor hellem Grund nicht zu stark abdunkeln
        col *= 1.0 + detail * u_grade.z * (detail < 0.0 ? 2.4 : 1.0);
        // Glanz: helle Flächen strahlen weich über ihre Ränder
        vec3 glow = max(blur - vec3_splat(0.58), vec3_splat(0.0));
        col += glow * glow * u_grade.y * 2.4 + blur * u_grade.y * 0.05;
        // Kontrast: S-Kurve (tiefe Schatten, helle Lichter)
        col = clamp(col * 0.80, 0.0, 1.0);   // dunkler belichtet wie im Vorbild: Farben tief statt grell
        col = mix(col, col * col * (3.0 - 2.0 * col), 0.7);
        // Schatten türkis-blau, Licht warm-golden
        L = lumaOf(col);
        float sh = 1.0 - smoothstep(0.0, 0.5, L);
        float hi = smoothstep(0.45, 1.0, L);
        col *= mix(vec3_splat(1.0), vec3(0.90, 0.99, 1.06), sh * 0.45);
        // warmes Licht – aber Weiß (Schnee, Wolken) bleibt weiß
        float satH = max(col.r, max(col.g, col.b)) - min(col.r, min(col.g, col.b));
        col *= mix(vec3_splat(1.0), vec3(1.07, 1.01, 0.88), hi * 0.6 * smoothstep(0.04, 0.2, satH));
        // satter (gedeckte Farben mehr als schon satte)
        float sat = max(col.r, max(col.g, col.b)) - min(col.r, min(col.g, col.b));
        col = mix(vec3_splat(lumaOf(col)), col, 0.92 + 0.12 * (1.0 - sat) - 0.12 * sat);
        // grelles Gelbgrün dämpfen (tiefes Grün wie im Vorbild)
        float yg = clamp((col.g - col.b) * 1.5, 0.0, 1.0) * clamp((col.r - col.b) * 2.0, 0.0, 1.0);
        col = mix(col, col * vec3(0.84, 0.88, 0.96), yg * 0.65);
        // dunkle Bildecken
        vec2  vq  = uv - 0.5;
        float vig = 1.0 - dot(vq, vq) * u_grade.w * 1.6;
        col *= clamp(vig, 0.0, 1.0);
    }
    // unter Wasser: leichter blaugrüner Stich, etwas gedämpft, zum Rand dunkler
    if (uw > 0.001)
    {
        float l = dot(col, vec3(0.299, 0.587, 0.114));
        vec3  w = mix(vec3_splat(l), col, 0.55) * vec3(0.62, 0.92, 0.88) + vec3(0.02, 0.07, 0.08);
        float vg = 1.0 - 0.35 * dot(uv - 0.5, uv - 0.5) * 2.0;
        col = mix(col, w * vg, 0.75 * uw);
        // je tiefer, desto dunkler – rundum, auch die Oberfläche darüber verschwindet langsam
        float deep = 1.0 - exp(-max(u_water.z - 1.5, 0.0) / 22.0);
        col = mix(col, col * vec3(0.10, 0.20, 0.26) + vec3(0.003, 0.012, 0.02), deep * 0.94 * uw);
    }
    gl_FragColor = vec4(clamp(col, 0.0, 1.0), 1.0);
}
