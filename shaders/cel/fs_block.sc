$input v_normal, v_color0, v_info, v_worldPos, v_flow

// ─────────────────────────────────────────────────────────────
//  Blockwelt im Comic-Look
//   - gemalte Tilesets (eine Texturebene je Material)
//   - Cel-Licht: harte Kante Licht/Schatten, kühle Schattenfarbe
//   - Umgebungsverdeckung an Kanten und Ecken (wie Minecraft)
//   - gezeichnete dunkle Konturen an den Blockkanten der Silhouette
//   - Gras wächst über die Kante der Erdblöcke, Laub gefleckt,
//     Stämme mit Jahresringen, Trampelpfade aus der Abnutzungskarte
// ─────────────────────────────────────────────────────────────

#include <bgfx_shader.sh>
#include "wg_common.sh"
#include "wg_clouds.sh"
#include "wg_lights.sh"

SAMPLER2DARRAY(s_blocks, 0);
SAMPLER2D(s_wearTex, 11);
uniform vec4 u_wearRect;     // x0, z0, 1/Größe, an
uniform vec4 u_lightDir;
uniform vec4 u_lightColor;
uniform vec4 u_camPos;
uniform vec4 u_fogColor;
uniform vec4 u_fogParams;    // x = Beginn, y = Ende des Dunstes am Rand der Sicht
uniform vec4 u_hl;           // markierter Block (xyz), w = an
uniform vec4 u_uw;
uniform vec4 u_lava;         // x: Texturebene der Lava (glüht, fließt langsam)           // unter Wasser: x = an (0…1), y = Höhe des Wasserspiegels über der Kamera

float bitOf(float v, float b) { return mod(floor(v / b), 2.0); }

void main()
{
    vec3  n     = v_normal;
    vec3  p     = v_worldPos;
    float layer = floor(v_info.x + 0.5);
    float flags = floor(v_info.y + 0.5);
    float ef    = floor(v_flow.x + 0.5);
    float edges = mod(ef, 16.0);
    float S     = exp2(floor(ef / 16.0));          // Blockgröße (m)

    // Flächenkoordinaten (Weltmeter) und Lage im Block (0…1)
    vec2 fuv = abs(n.y) > 0.5 ? p.xz : (abs(n.x) > 0.5 ? p.zy : p.xy);
    vec2 buv = fract(fuv / S + 1e-4);
    vec2 tuv = abs(n.y) > 0.5 ? fuv * 0.5 : vec2(fuv.x, -fuv.y) * 0.5;   // Textur: 2 m, Seiten aufrecht
    float flags0 = floor(v_info.y + 0.5);
    if (mod(floor(flags0 / 64.0), 2.0) > 0.5)                              // Fenster, Tür: ein Bild je Block
        tuv = abs(n.y) > 0.5 ? buv : vec2(buv.x, 1.0 - buv.y);

    vec3 tex = texture2DArray(s_blocks, vec3(tuv, layer)).rgb;
    vec3 tint = v_color0.rgb * 2.0;
    vec3 col  = tex;

    float grassSide = bitOf(flags, 1.0);
    float leaf      = bitOf(flags, 2.0);
    float logTop    = bitOf(flags, 4.0) * step(0.5, abs(n.y));
    float tinted    = bitOf(flags, 8.0);
    float pathF     = bitOf(flags, 16.0);
    float cutF      = bitOf(flags, 32.0);

    if (grassSide > 0.5)
    {
        // Gras hängt gezackt über die Kante (Comic: dunkle Linie darunter)
        float jag  = 0.80 - 0.10 * wg_noise(vec2(fuv.x * 5.0 / S, 3.0)) - 0.06 * step(0.5, fract(fuv.x * 4.0 / S));
        vec3  gr   = texture2DArray(s_blocks, vec3(tuv * 1.3, 0.0)).rgb * tint;
        float g    = step(jag, buv.y);
        float gline = step(jag - 0.035, buv.y) * (1.0 - g);
        col = mix(tex, gr, g);
        col *= 1.0 - 0.45 * gline;
    }
    else
        col *= tint;   // Biomfarbe (Gras) bzw. weicher Übergang der Bodenflecken; sonst 1

    if (leaf > 0.5)
    {
        // Laub aus einzelnen gemalten Blättern (Alpha = Blatt), dunkle Lücken dazwischen;
        // an freien Kanten franst es blattförmig aus (keine harten Würfel)
        float needle = step(23.5, layer);
        // freie Kanten dieses Blocks (Ausfransung) und Abstand dazu
        float e  = mod(floor(v_flow.x + 0.5), 16.0);
        vec4  eb4 = vec4(bitOf(e, 1.0), bitOf(e, 2.0), bitOf(e, 4.0), bitOf(e, 8.0));
        vec4  dd = vec4(buv.x, 1.0 - buv.x, buv.y, 1.0 - buv.y);
        vec4  dm = mix(vec4_splat(1.0), dd, eb4);
        float de = min(min(dm.x, dm.y), min(dm.z, dm.w));
        float band = mix(0.24, 0.36, needle) * (1.0 - smoothstep(30.0 * S, 80.0 * S, length(p - u_camPos.xyz)));
        // Wind: durchgehendes Windfeld in Weltkoordinaten. Die Blätter innen bewegen sich, zu den freien
        // Kanten hin läuft die Bewegung aus – die ausgefransten Ränder benachbarter Flächen stehen still
        // und bleiben an den Ecken genau zusammen
        float tt = u_cloudSh.z;
        vec3  wp = p / S;
        vec2  sway = vec2(sin(tt * 1.7 + dot(wp, vec3(0.83, 0.57, 0.71))) + 0.5 * sin(tt * 2.9 + dot(wp, vec3(1.9, 1.3, -1.7))),
                          cos(tt * 1.3 + dot(wp, vec3(0.61, 0.93, 0.47))) + 0.5 * cos(tt * 2.3 + dot(wp, vec3(-1.5, 2.1, 1.6))))
                   * mix(0.032, 0.018, needle) * smoothstep(0.36, 0.50, de);
        vec4  lt = texture2DArray(s_blocks, vec3(tuv * 1.4 + sway, layer));
        col = mix(lt.rgb * 0.42, lt.rgb, lt.a) * tint;
        if (de < band && lt.a < 0.5) discard;
    }
    if (logTop > 0.5)
    {
        float r    = length(buv - 0.5);
        vec3  wood = vec3(0.82, 0.66, 0.46) * (0.86 + 0.14 * sin(r * 44.0 + wg_noise(buv * 6.0) * 2.0));
        col = mix(wood, tex, smoothstep(0.40, 0.44, r));
    }
    if (cutF > 0.5)   // Zaun, Gleis: durchsichtige Stellen der Kachel ausschneiden
    {
        if (texture2DArray(s_blocks, vec3(tuv, layer)).a < 0.5) discard;
    }

    // Trampelpfade: oft begangenes Gras wird zu Erde
    if (pathF > 0.5 && n.y > 0.5 && u_wearRect.w > 0.5)
    {
        vec2  wuv = (p.xz - u_wearRect.xy) * u_wearRect.z;
        float inR = step(0.0, wuv.x) * step(wuv.x, 1.0) * step(0.0, wuv.y) * step(wuv.y, 1.0);
        float w   = texture2D(s_wearTex, wuv).r * inR;
        vec3  dirt = texture2DArray(s_blocks, vec3(tuv, 2.0)).rgb * vec3(1.05, 0.98, 0.90);
        col = mix(col, dirt, smoothstep(0.30, 0.70, w));
    }

    // ── Relief (Bump-Mapping): die Helligkeit der Textur als Höhe – Fugen tief, Steine erhaben ──
    // Felsen, Steine, Ziegel, Rinde, Kies wirken plastisch; Gras nur leicht, Laub und Wasser gar nicht
    vec3 nb = n;
    {
        float bumpK = (leaf > 0.5) ? 0.0 : (tinted > 0.5 ? 0.35 : 1.0);
        bumpK *= 1.0 - smoothstep(25.0 * S, 70.0 * S, length(p - u_camPos.xyz));   // in der Ferne flach (kein Flimmern)
        if (bumpK > 0.01)
        {
            vec3  lw = vec3(0.30, 0.59, 0.11);
            float tx = 1.0 / 256.0;
            float h0 = dot(texture2DArray(s_blocks, vec3(tuv, layer)).rgb, lw);
            float hx = dot(texture2DArray(s_blocks, vec3(tuv + vec2(tx * 1.5, 0.0), layer)).rgb, lw);
            float hy = dot(texture2DArray(s_blocks, vec3(tuv + vec2(0.0, tx * 1.5), layer)).rgb, lw);
            vec2  g  = vec2(hx - h0, hy - h0) * 5.0 * bumpK;
            // Richtungen der Texturachsen auf der Fläche (oben/unten: x, z; ±x: z, −y; ±z: x, −y)
            vec3 T = abs(n.y) > 0.5 ? vec3(1.0, 0.0, 0.0) : (abs(n.x) > 0.5 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0));
            vec3 B = abs(n.y) > 0.5 ? vec3(0.0, 0.0, 1.0) : vec3(0.0, -1.0, 0.0);
            nb = normalize(n - g.x * T - g.y * B);
        }
    }

    // ── Licht (Cel) ──
    vec3  L   = normalize(-u_lightDir.xyz);
    float ndl = dot(n, L);
    // Relief: im Licht heller zur Sonne geneigte Stellen, dunklere Fugen; im Schatten leicht vom Himmel
    float bumpSun = clamp(1.0 + (dot(nb, L) - ndl) * 1.6, 0.55, 1.45);
    float bumpSky = clamp(1.0 + (nb.y - n.y) * 0.6, 0.75, 1.25);
    float sh  = wg_shadow(p + n * 0.10 * S) * wg_cloudShade(p, L);
    float lit = smoothstep(0.0, 0.06, ndl) * sh;
    vec4  lc  = u_lightColor;
    vec3  sky = vec3_splat(lc.a) * mix(vec3(0.26, 0.28, 0.24), vec3(0.40, 0.43, 0.48), n.y * 0.5 + 0.5);
    vec3  shadowC = lc.rgb * 0.46 * vec3(0.88, 0.92, 1.02) + sky * vec3(0.92, 0.96, 1.04);
    vec3  lightC  = lc.rgb * 1.02 + sky;
    // Minecraft-Seitenhelligkeit: oben hell, Seiten etwas, unten deutlich dunkler
    float faceK = n.y > 0.5 ? 1.0 : (n.y < -0.5 ? 0.62 : (abs(n.z) > 0.5 ? 0.90 : 0.82));
    float ao    = v_color0.a;
    float aoK   = 0.52 + 0.48 * ao;
    // Höhlen: ohne Himmel fast dunkel – dort leuchten nur Fackeln und Feuer
    float skyL  = v_flow.y;
    vec3  amb   = mix(shadowC * bumpSky, lightC * bumpSun, lit) * skyL + vec3(0.10, 0.105, 0.13) * bumpSky * (1.0 - skyL);
    vec3  c     = col * (amb * faceK * aoK + wg_pointLights(p + n * 0.05, nb) * (0.55 + 0.45 * ao));
    if (abs(layer - u_lava.x) < 0.5)   // Lava: leuchtet selbst, fließt und pulsiert langsam
    {
        float tl = u_cloudSh.z;
        vec3  lv = texture2DArray(s_blocks, vec3(tuv * 0.8 + vec2(tl * 0.018, tl * 0.011), layer)).rgb;
        vec3  lv2 = texture2DArray(s_blocks, vec3(tuv * 0.55 - vec2(tl * 0.009, -tl * 0.014), layer)).rgb;
        float pulse = 1.05 + 0.18 * sin(tl * 1.3 + p.x * 0.35 + p.z * 0.27);
        c = mix(lv, max(lv, lv2), 0.5) * pulse;
    }

    // Fenster leuchten nachts warm (Glas: bläuliche Bildpunkte der Fenstertextur)
    if (mod(floor(flags / 128.0), 2.0) > 0.5)
    {
        float night = 1.0 - smoothstep(0.25, 0.75, dot(lc.rgb, vec3_splat(0.333)));
        float glass = smoothstep(0.05, 0.15, tex.b - tex.r);
        c = mix(c, vec3(1.0, 0.78, 0.42) * (0.8 + 0.2 * tex.g), glass * night * 0.9);
    }

    // ── Konturen (Comic): an Silhouettenkanten kräftig, sonst ein zarter Blockrand ──
    vec2  fw  = fwidth(fuv / S) * 1.4 + 1e-4;
    vec4  d   = vec4(buv.x, 1.0 - buv.x, buv.y, 1.0 - buv.y);
    vec4  ln  = vec4_splat(1.0) - smoothstep(vec4(fw.x, fw.x, fw.y, fw.y) * 0.6, vec4(fw.x, fw.x, fw.y, fw.y) * 1.6, d);
    vec4  eb  = vec4(bitOf(edges, 1.0), bitOf(edges, 2.0), bitOf(edges, 4.0), bitOf(edges, 8.0));
    float strong = max(max(ln.x * eb.x, ln.y * eb.y), max(ln.z * eb.z, ln.w * eb.w)) * (1.0 - leaf);
    float soft   = 0.0;   // keine Linien zwischen aneinanderliegenden Blöcken, nur an freien Kanten
    float dist   = length(p - u_camPos.xyz);
    float lineFade = 1.0 - smoothstep(35.0 * S, 100.0 * S, dist);
    c = mix(c, c * 0.28, max(strong * 0.62, soft) * lineFade);

    // markierter Block (unter dem Mauszeiger): heller Rand, leicht aufgehellt
    if (u_hl.w > 0.5 && S < 1.5)
    {
        vec3 bp = floor(p - n * 0.01);
        if (abs(bp.x - u_hl.x) + abs(bp.y - u_hl.y) + abs(bp.z - u_hl.z) < 0.5)
            c = mix(c * 1.12, vec3(1.0, 0.96, 0.82), max(max(ln.x, ln.y), max(ln.z, ln.w)) * 0.9);
    }
    c = wg_wash(c, 1.0);
    c = wg_aerial(c, dist, u_fogColor.rgb);
    {   // Wolken zwischen Auge und Punkt (nie durch Fels oder Wände)
        vec4 cl = wg_cloudVolume(u_camPos.xyz, (p - u_camPos.xyz) / max(dist, 0.01), dist, L, u_lightColor.rgb, u_lightColor.a);
        c = c * (1.0 - cl.a) + cl.rgb;
    }
    // Dunst nach der Sichtweite: schon ab gut 10 % der Sicht beginnend, ferne Hänge blass und bläulich
    {
        vec3 haze = u_fogColor.rgb * vec3(0.90, 0.96, 1.06);
        float hk = u_fogParams.w;   // Einstellung: 0 = ganz weg, sonst Entfernungsfaktor
        // sanft und gleichmäßig (exponentiell, ohne Einsatzkante)
        if (hk > 0.0) c = mix(c, haze, (1.0 - exp(-dist / (2400.0 * hk))) * 0.72);
    }
    c = mix(c, u_fogColor.rgb, smoothstep(u_fogParams.x, u_fogParams.y, dist));
    // unter Wasser: Sicht nur wenige Meter, je tiefer desto dunkler
    if (u_uw.x > 0.001)
    {
        float camDepth = u_uw.y;                                   // Kamera so tief unter dem Spiegel
        float fragDepth = max(u_uw.z - p.y, 0.0);                  // Punkt so tief unter dem Spiegel
        float dark = exp(-(camDepth + fragDepth) * 0.045);
        vec3  murk = vec3(0.10, 0.32, 0.34) * (0.25 + 0.75 * dark) * (u_lightColor.rgb * 0.7 + 0.3);
        float fogA = 1.0 - exp(-dist / mix(9.0, 22.0, dark));
        c = mix(c * mix(0.35, 1.0, dark), murk, fogA * u_uw.x);
    }
    // Alpha = Schärfe für die Nachbearbeitung: ferne Dinge werden dort weichgezeichnet (nur Silhouetten)
    float sharp = u_fogParams.w > 0.0 ? 1.0 - (1.0 - exp(-max(dist - 120.0 * u_fogParams.w, 0.0) / (1800.0 * u_fogParams.w))) * 0.7 : 1.0;
    gl_FragColor = vec4(clamp(c, 0.0, 1.0), sharp);
}
