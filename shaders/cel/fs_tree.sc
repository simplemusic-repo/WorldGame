$input v_normal, v_color0, v_info, v_worldPos, v_flow

// Bäume im BotW-Stil: weiche Kronen mit gemalten Blattflecken und Gegenlicht-Saum,
// Rinde gestreift, Birken weiß mit dunklen Kerben; Tafelberge mit Gesteinsschichten
#include <bgfx_shader.sh>
#include "wg_common.sh"
#include "wg_rock.sh"

uniform vec4 u_lightDir;
uniform vec4 u_lightColor;
uniform vec4 u_camPos;
uniform vec4 u_fogColor;
uniform vec4 u_fogParams;
SAMPLER2D(s_barkGrey, 12);
SAMPLER2D(s_barkMoss, 13);
SAMPLER2D(s_barkBrown, 14);
SAMPLER2D(s_barkLight, 15);

// Rinde senkrecht um den Stamm gelegt (zwei Seitenprojektionen, in der Höhe gestreckt)
vec3 barkSample(vec3 p, vec3 n, float which)
{
    vec2 ux = vec2(p.z, p.y * 0.45) * 0.85;
    vec2 uz = vec2(p.x, p.y * 0.45) * 0.85;
    float wx = abs(n.x), wz = abs(n.z);
    float s = wx + wz + 1e-3;
    vec3 a, b;
    if (which < 0.5)      { a = texture2DBias(s_barkGrey, ux, 0.7).rgb;  b = texture2DBias(s_barkGrey, uz, 0.7).rgb; }
    else if (which < 1.5) { a = texture2DBias(s_barkMoss, ux, 0.7).rgb;  b = texture2DBias(s_barkMoss, uz, 0.7).rgb; }
    else if (which < 2.5) { a = texture2DBias(s_barkBrown, ux, 0.7).rgb; b = texture2DBias(s_barkBrown, uz, 0.7).rgb; }
    else                  { a = texture2DBias(s_barkLight, ux, 0.7).rgb; b = texture2DBias(s_barkLight, uz, 0.7).rgb; }
    return (a * wx + b * wz) / s;
}

void main()
{
    // Nah/Fern weich überblenden (festes Muster am Ort, wandert nicht mit)
    float h = fract(sin(dot(floor(v_worldPos * 3.0), vec3(12.9898, 78.233, 37.719))) * 43758.5453);
    if (h > v_flow.x) discard;

    vec3  n    = normalize(v_normal);
    vec3  p    = v_worldPos;
    float part = v_info.y;
    vec3  col  = v_color0.rgb;
    vec3  V    = normalize(u_camPos.xyz - p);
    vec3  L    = normalize(-u_lightDir.xyz);
    float dist = length(p - u_camPos.xyz);
    float nearW = 1.0 - smoothstep(30.0, 160.0, dist);

    if (part < 0.5)        // Rinde: Fotos des Nutzers, an den Malstil angepasst
    {
        bool brown = col.r - col.b > 0.12;          // Nadelbäume, Schirmbäume, Bäumchen
        vec3 tex;
        if (brown) tex = barkSample(p, n, 2.0);
        else
        {
            // Laubbäume: grau, stellenweise moosig (unten und auf der Wetterseite mehr)
            float mossy = clamp(wg_noise(p.xz * 0.25 + p.y * 0.05) * 1.2 - 0.3 + (1.0 - smoothstep(0.0, 3.0, v_info.x)) * 0.35
                                + max(-n.z, 0.0) * 0.25, 0.0, 1.0);
            // je Baum mal dunkle, mal helle graue Rinde (nach Ort, großflächig)
            float kind = step(0.5, wg_noise(floor(p.xz / 6.0) * 0.37));
            tex = mix(barkSample(p, n, kind > 0.5 ? 3.0 : 0.0), barkSample(p, n, 1.0), mossy);
        }
        float tl = dot(tex, vec3(0.299, 0.587, 0.114));
        // Helligkeitsrelief der Rinde, Farbe weitgehend aus dem Baum (passt zur Welt)
        vec3 painted = col * (tl / 0.40) * 1.08;
        col = mix(painted, tex * 1.15, 0.35);
        col = mix(col, vec3_splat(dot(col, vec3(0.333))), 0.12);        // leicht verwaschen
        // Fuß: dunkler und erdig, geht in den Boden über
        col = mix(col * vec3(0.72, 0.70, 0.62), col, smoothstep(0.0, 0.7, v_info.x));
        n = normalize(n + (vec3(tl) - 0.4) * 0.0);   // Platzhalter (Relief unten)
        n = wg_bump(n, p, tl, 0.06 * nearW);
    }
    else if (part < 1.5 || (part > 2.5 && part < 3.5) || part > 4.5)   // Blätter / Sträucher / einzelne Blätter
    {
        // gemalte Blattbüschel: helle und dunkle Flecken, Spitzlichter
        float f1 = wg_fbm(p.xz * 0.45 + p.y * 0.35);
        float f2 = wg_noise(p.xy * 1.7 + p.zx * 1.3);
        col *= 0.82 + 0.34 * f1 + (0.12 * f2 - 0.06) * nearW;
        // Saum im Gegenlicht und am Rand (wie in BotW)
        float rim = pow(1.0 - max(dot(n, V), 0.0), 2.5);
        col += vec3(0.18, 0.22, 0.08) * rim * (0.5 + 0.5 * max(dot(-V, L), 0.0));
    }
    else if (part < 2.5)   // Birke: weiß mit dunklen Kerben
    {
        // kleine, quer liegende Kerben (nicht große Flecken)
        float m = smoothstep(0.72, 0.80, wg_noise(vec2(atan2(n.z, n.x) * 5.0, p.y * 9.0)));
        col = mix(col, vec3(0.22, 0.20, 0.19), m * 0.75);
    }
    else                   // Tafelberg: Gesteinsschichten wie im Canyon
    {
        float y  = p.y * 0.18 + wg_noise(p.xz * 0.02) * 2.5 + wg_noise(vec2(p.y * 0.05, p.x * 0.01)) * 0.8;
        vec3 c1 = vec3(0.93, 0.78, 0.58), c2 = vec3(0.86, 0.52, 0.32), c3 = vec3(0.68, 0.36, 0.24), c4 = vec3(0.80, 0.62, 0.44);
        float b = fract(y * 0.5);
        vec3 band = b < 0.25 ? mix(c1, c2, b * 4.0) : b < 0.5 ? mix(c2, c3, (b - 0.25) * 4.0)
                  : b < 0.75 ? mix(c3, c4, (b - 0.5) * 4.0) : mix(c4, c1, (b - 0.75) * 4.0);
        vec3 rt = wg_rockTex(p, n, 0.03, 0.4);
        col = band * (0.75 + 0.5 * dot(rt, vec3(0.333)));
        col *= 0.9 + 0.2 * smoothstep(0.3, 0.9, n.y);   // Kuppe etwas heller
    }

    float ndl   = dot(n, L);
    float sh    = wg_shadow(p);
    float toon  = smoothstep(0.0, 0.3, ndl);
    float soft  = smoothstep(-0.4, 0.8, ndl);
    float light = mix(0.62, 1.05, mix(toon, soft, 0.45) * sh);
    vec3  lit   = col * (u_lightColor.rgb * light + vec3_splat(u_lightColor.a) * (0.32 + 0.12 * max(n.y, 0.0)));
    lit = wg_wash(lit, 0.9);

    float ft  = clamp((dist - u_fogParams.x) / (u_fogParams.y - u_fogParams.x), 0.0, 1.0);
    float fog = (1.0 - exp(-3.0 * ft)) / (1.0 - exp(-3.0)) * u_fogParams.z;
    lit = mix(lit, u_fogColor.rgb, fog);
    gl_FragColor = vec4(clamp(lit, 0.0, 1.0), 1.0);
}
