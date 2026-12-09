$input v_normal, v_color0, v_info, v_worldPos, v_flow

// ─────────────────────────────────────────────────────────────
//  Steine im BotW-Stil – Textur wird hier erzeugt (kein Bild nötig):
//  - weiche, gemalte Flecken in warmem Grau (triplanar, nie gestreckt)
//  - feine dunkle Risse, kleine Löcher, helle Splitter
//  - Moos auf den Oberseiten (nur in grünen Gegenden, v_color0.a)
//  - sanftes Zweiton-Licht statt harter Kontur
// ─────────────────────────────────────────────────────────────

#include <bgfx_shader.sh>
#include "wg_common.sh"
#include "wg_rock.sh"

uniform vec4 u_lightDir;
uniform vec4 u_lightColor;
uniform vec4 u_camPos;
uniform vec4 u_player;      // xyz = Figur
uniform vec4 u_rockFade;    // x = Beginn, y = Ende des Ausblendens (m)

float hash13(vec3 p)
{
    p = fract(p * 0.1031);
    p += dot(p, p.zyx + 31.32);
    return fract((p.x + p.y) * p.z);
}

float vnoise3(vec3 p)
{
    vec3 i = floor(p);
    vec3 f = fract(p);
    vec3 u = f * f * (3.0 - 2.0 * f);
    float n000 = hash13(i);
    float n100 = hash13(i + vec3(1.0, 0.0, 0.0));
    float n010 = hash13(i + vec3(0.0, 1.0, 0.0));
    float n110 = hash13(i + vec3(1.0, 1.0, 0.0));
    float n001 = hash13(i + vec3(0.0, 0.0, 1.0));
    float n101 = hash13(i + vec3(1.0, 0.0, 1.0));
    float n011 = hash13(i + vec3(0.0, 1.0, 1.0));
    float n111 = hash13(i + vec3(1.0, 1.0, 1.0));
    return mix(mix(mix(n000, n100, u.x), mix(n010, n110, u.x), u.y),
               mix(mix(n001, n101, u.x), mix(n011, n111, u.x), u.y), u.z);
}

float fbm3(vec3 p)
{
    float v = 0.0;
    float a = 0.5;
    for (int i = 0; i < 4; i++)
    {
        v += a * vnoise3(p);
        p = p * 2.03 + vec3(1.7, 9.2, 3.1);
        a *= 0.5;
    }
    return v;
}

void main()
{
    // große Felsen: in der Ferne weich eingeblendet (gestreutes Verwerfen)
    float isBig = step(1.5, v_info.y);
    float mossF = v_info.y - 2.0 * isBig;
    // alle Steine: in der Ferne weich eingeblendet (gestreutes Verwerfen),
    // nichts wächst oder bewegt sich beim Näherkommen
    {
        // nur ganz am Rand der Reichweite, Muster fest am Stein (wandert nicht mit)
        float vis = 1.0 - smoothstep(u_rockFade.y - 18.0, u_rockFade.y, length(v_worldPos.xz - u_player.xz));
        vec3  cell = floor(v_worldPos * 6.0);
        float dith = fract(sin(dot(cell, vec3(12.9898, 78.233, 37.719))) * 43758.5453);
        if (dith > vis) discard;
    }
    vec3 p  = v_worldPos;
    // Tileset-Look: Steine mit großen, flachen Seiten (facettiert), Kanten weich
    vec3 nf = normalize(cross(dFdx(p), dFdy(p)));
    if (dot(nf, v_normal) < 0.0) nf = -nf;
    vec3 n  = normalize(mix(normalize(v_normal), nf, 0.55));
    vec3 V  = normalize(u_camPos.xyz - p);
    vec3 L  = normalize(-u_lightDir.xyz);
    // Weltkoordinaten klein halten (Genauigkeit)
    vec3 q  = p;

    vec3 base = v_color0.rgb;

    // ── Felstextur (gemalt), je Stein anders skaliert, versetzt, gedreht ──
    vec3  tex = wg_rockTex(q, n, v_flow.x, v_flow.y);
    tex = mix(tex, vec3_splat(dot(tex, vec3(0.333))), 0.2);
    tex = mix(tex, vec3_splat(0.62), 0.35);            // ruhige Flächen, wenig Muster
    vec3  col = tex * (base / 0.72) * 1.15;
    // Farbkarte wie am Berg: grau bis dunkel, warm oder kühl
    vec3  mac = wg_macro(q.xz);
    col = wg_macroTint(col, mac, 0.2);
    float hb  = dot(tex, vec3(0.299, 0.587, 0.114));
    // warme (rosa-beige) und kühle (graublaue) Partien wie gemalt
    float tint = wg_noise(q.xz * 0.12 + q.y * 0.07);
    col *= mix(vec3(0.96, 0.98, 1.03), vec3(1.05, 1.00, 0.96), tint);
    // Oberseiten heller (Licht vom Himmel), Unterseiten und Fuß dunkler
    col *= 0.80 + 0.36 * smoothstep(-0.3, 0.9, n.y);   // helle Oberseiten wie gemalt
    col *= mix(0.78, 1.0, smoothstep(0.0, 0.8, v_info.x));

    // Moos auf den Oberseiten, ausgefranst
    float mossN = fbm3(q * 1.6 + vec3(2.0, 8.0, 1.0));
    float moss  = mossF * smoothstep(0.35, 0.75, n.y + (mossN - 0.5) * 0.9) * smoothstep(0.30, 0.55, mossN);
    col = mix(col, vec3(0.50, 0.70, 0.28) * (0.9 + 0.25 * mossN), moss * 0.9);   // Moospolster oben

    // Fuß wie aus einem Guss mit der Landschaft: Gras/Moos bzw. Sand
    // kriecht unregelmäßig am Stein hoch
    float foot  = 1.0 - smoothstep(0.0, 0.45, v_info.x + (fbm3(q * 2.2) - 0.5) * 0.35);
    vec3  earth = mossF > 0.5 ? vec3(0.42, 0.56, 0.27) : vec3(0.78, 0.69, 0.50);
    col = mix(col, earth * (0.85 + 0.3 * mossN), foot * 0.85);

    // Relief aus der Textur
    n = wg_bump(n, p, hb, 0.35 / max(v_flow.x, 0.05) * 0.2);
    // Licht: weich, mit Himmelsaufhellung von oben
    float ndl   = mix(dot(normalize(v_normal), L), dot(n, L), 0.35);   // Relief nur sanft (keine dunklen Körner)
    float sh    = wg_shadow(p);
    // BotW-Toon: klare Kante auf den Facetten, kühle Schattenfarbe, heller Saum
    vec3  nT    = normalize(mix(normalize(v_normal), n, 0.35));
    // Grundton zu warmem Hellgrau ziehen (Vorbild: helles Graubeige, nicht Schiefer)
    float rl = dot(col, vec3(0.299, 0.587, 0.114));
    vec3  warmGrey = vec3(1.04, 0.99, 0.90) * max(rl, 0.34);
    col = mix(col, warmGrey, 0.45 * (1.0 - moss));
    col *= 1.22;
    vec3  lit   = wg_toonS(col, nT, V, L, sh, u_lightColor, 0.16, 0.5, 0.62);   // Fels: Schattenseite heller
    // Himmelslicht von oben und Rückstrahlung vom Gras: Schattenseite bleibt lesbar
    lit = max(lit, col * (u_lightColor.rgb * vec3(0.52, 0.50, 0.46) + vec3_splat(u_lightColor.a) * 0.62));

    // weiche dunkle Kontur an der Silhouette (Comic)
    lit = wg_wash(lit, 1.2);   // weich und leicht verwaschen wie in BotW
    gl_FragColor = vec4(clamp(lit, 0.0, 1.0), 1.0);
}
