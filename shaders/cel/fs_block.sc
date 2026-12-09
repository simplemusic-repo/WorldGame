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

SAMPLER2DARRAY(s_blocks, 0);
SAMPLER2D(s_wearTex, 11);
uniform vec4 u_wearRect;     // x0, z0, 1/Größe, an
uniform vec4 u_lightDir;
uniform vec4 u_lightColor;
uniform vec4 u_camPos;
uniform vec4 u_fogColor;
uniform vec4 u_fogParams;    // x = Beginn, y = Ende des Dunstes am Rand der Sicht
uniform vec4 u_hl;           // markierter Block (xyz), w = an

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

    vec3 tex = texture2DArray(s_blocks, vec3(tuv, layer)).rgb;
    vec3 tint = v_color0.rgb * 2.0;
    vec3 col  = tex;

    float grassSide = bitOf(flags, 1.0);
    float leaf      = bitOf(flags, 2.0);
    float logTop    = bitOf(flags, 4.0) * step(0.5, abs(n.y));
    float tinted    = bitOf(flags, 8.0);
    float pathF     = bitOf(flags, 16.0);
    float iceF      = bitOf(flags, 32.0);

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
    else if (tinted > 0.5)
        col *= tint;

    if (leaf > 0.5)
    {
        // Blattbüschel: helle Polster, dunkle Lücken dazwischen
        vec2  q  = fuv * 2.2 / S;
        float c1 = wg_noise(q * 2.0 + vec2(3.1, 7.7));
        float c2 = wg_noise(q * 4.3 + vec2(11.0, 2.0));
        col *= 0.78 + 0.40 * smoothstep(0.35, 0.75, c1);
        col *= mix(0.50, 1.0, smoothstep(0.20, 0.34, c2));
    }
    if (logTop > 0.5)
    {
        float r    = length(buv - 0.5);
        vec3  wood = vec3(0.82, 0.66, 0.46) * (0.86 + 0.14 * sin(r * 44.0 + wg_noise(buv * 6.0) * 2.0));
        col = mix(wood, tex, smoothstep(0.40, 0.44, r));
    }
    if (iceF > 0.5)
        col = mix(tex, vec3(0.86, 0.94, 1.0), 0.62);

    // Trampelpfade: oft begangenes Gras wird zu Erde
    if (pathF > 0.5 && n.y > 0.5 && u_wearRect.w > 0.5)
    {
        vec2  wuv = (p.xz - u_wearRect.xy) * u_wearRect.z;
        float inR = step(0.0, wuv.x) * step(wuv.x, 1.0) * step(0.0, wuv.y) * step(wuv.y, 1.0);
        float w   = texture2D(s_wearTex, wuv).r * inR;
        vec3  dirt = texture2DArray(s_blocks, vec3(tuv, 2.0)).rgb * vec3(1.05, 0.98, 0.90);
        col = mix(col, dirt, smoothstep(0.30, 0.70, w));
    }

    // ── Licht (Cel) ──
    vec3  L   = normalize(-u_lightDir.xyz);
    float ndl = dot(n, L);
    float sh  = wg_shadow(p + n * 0.06 * S);
    float lit = smoothstep(0.0, 0.06, ndl) * sh;
    vec4  lc  = u_lightColor;
    vec3  sky = vec3_splat(lc.a) * mix(vec3(0.26, 0.28, 0.24), vec3(0.40, 0.43, 0.48), n.y * 0.5 + 0.5);
    vec3  shadowC = lc.rgb * 0.46 * vec3(0.88, 0.92, 1.02) + sky * vec3(0.92, 0.96, 1.04);
    vec3  lightC  = lc.rgb * 1.02 + sky;
    // Minecraft-Seitenhelligkeit: oben hell, Seiten etwas, unten deutlich dunkler
    float faceK = n.y > 0.5 ? 1.0 : (n.y < -0.5 ? 0.62 : (abs(n.z) > 0.5 ? 0.90 : 0.82));
    float ao    = v_color0.a;
    float aoK   = 0.52 + 0.48 * ao;
    vec3  c     = col * mix(shadowC, lightC, lit) * faceK * aoK;

    // ── Konturen (Comic): an Silhouettenkanten kräftig, sonst ein zarter Blockrand ──
    vec2  fw  = fwidth(fuv / S) * 1.4 + 1e-4;
    vec4  d   = vec4(buv.x, 1.0 - buv.x, buv.y, 1.0 - buv.y);
    vec4  ln  = vec4_splat(1.0) - smoothstep(vec4(fw.x, fw.x, fw.y, fw.y) * 0.6, vec4(fw.x, fw.x, fw.y, fw.y) * 1.6, d);
    vec4  eb  = vec4(bitOf(edges, 1.0), bitOf(edges, 2.0), bitOf(edges, 4.0), bitOf(edges, 8.0));
    float strong = max(max(ln.x * eb.x, ln.y * eb.y), max(ln.z * eb.z, ln.w * eb.w));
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
    c = mix(c, u_fogColor.rgb, smoothstep(u_fogParams.x, u_fogParams.y, dist));
    gl_FragColor = vec4(clamp(c, 0.0, 1.0), 1.0);
}
