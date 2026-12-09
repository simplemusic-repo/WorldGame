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
SAMPLER2D(s_canyonTex, 6);    // Sandsteinschichten (eigene, gemalte Textur)

// Rinde senkrecht um den Stamm gelegt (zwei Seitenprojektionen, in der Höhe gestreckt)
vec3 barkSample(vec3 p, vec3 n, float which)
{
    vec2 ux = vec2(p.z, p.y * 0.45) * 0.30;
    vec2 uz = vec2(p.x, p.y * 0.45) * 0.30;
    float wx = abs(n.x), wz = abs(n.z);
    float s = wx + wz + 1e-3;
    vec3 a, b;
    if (which < 0.5)      { a = texture2DBias(s_barkGrey, ux, 1.5).rgb;  b = texture2DBias(s_barkGrey, uz, 1.5).rgb; }
    else if (which < 1.5) { a = texture2DBias(s_barkMoss, ux, 1.5).rgb;  b = texture2DBias(s_barkMoss, uz, 1.5).rgb; }
    else if (which < 2.5) { a = texture2DBias(s_barkBrown, ux, 1.5).rgb; b = texture2DBias(s_barkBrown, uz, 1.5).rgb; }
    else                  { a = texture2DBias(s_barkLight, ux, 1.5).rgb; b = texture2DBias(s_barkLight, uz, 1.5).rgb; }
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
        col = mix(painted, tex * 1.15, 0.22);
        col = mix(col, vec3_splat(dot(col, vec3(0.333))), 0.2);        // leicht verwaschen
        // Fuß: dunkler und erdig, geht in den Boden über
        col = mix(col * vec3(0.72, 0.70, 0.62), col, smoothstep(0.0, 0.7, v_info.x));
        // kräftiges Rindenrelief: Furchen aus dem Foto plus längs laufende Risse
        float fur = wg_noise(vec2(atan2(n.z, n.x) * 3.0 + p.x * 0.3, p.y * 0.35)) ;
        float hgtB = tl * 1.6 + fur * 0.35;
        n = wg_bump(n, p, hgtB, 0.5 * nearW);
    }
    else if (part < 1.5 || (part > 2.5 && part < 3.5) || part > 4.5)   // Blätter / Sträucher / einzelne Blätter
    {
        // gemalte Blattbüschel: helle und dunkle Flecken, Spitzlichter
        float f1 = wg_noise(p.xz * 0.45 + p.y * 0.35);   // einfaches Rauschen (Blätter überdecken sich oft → billig halten)
        float f2 = wg_noise(p.xy * 1.7 + p.zx * 1.3);
        col *= 0.82 + 0.34 * f1 + (0.12 * f2 - 0.06) * nearW;
        // Saum im Gegenlicht und am Rand (wie in BotW)
        float rim = pow(1.0 - max(dot(n, V), 0.0), 2.5);
        col += vec3(0.18, 0.22, 0.08) * rim * (0.5 + 0.5 * max(dot(-V, L), 0.0));
        // Krone wie gemalt: oben sonnig hell (leicht gelblich), innen/unten kühl dunkel
        float up = smoothstep(-0.35, 0.9, n.y);
        col *= mix(vec3(0.62, 0.68, 0.74), vec3(1.14, 1.12, 0.96), up);
        // Schnee auf den Zweigen (Vertexfarbe fast weiß = verschneit): bleibt weiß-bläulich
        float snowy = smoothstep(0.78, 0.9, min(v_color0.r, min(v_color0.g, v_color0.b)));
        col = mix(col, mix(vec3(0.72, 0.80, 0.92), vec3(0.97, 0.98, 1.0), up), snowy);
    }
    else if (part < 2.5)   // Birke: weiß mit dunklen Kerben
    {
        // kleine, quer liegende Kerben (nicht große Flecken)
        float m = smoothstep(0.72, 0.80, wg_noise(vec2(atan2(n.z, n.x) * 5.0, p.y * 9.0)));
        col = mix(col, vec3(0.22, 0.20, 0.19), m * 0.75);
    }
    else                   // Tafelberg: Gesteinsschichten wie im Canyon
    {
        // Schichten aus der eigenen Sandstein-Textur: waagerecht um den Berg gewickelt,
        // senkrecht ~70 m je Kachel, leicht verbogen; weich (Mip-Stufe höher)
        float wx = abs(n.x), wz = abs(n.z), ws = wx + wz + 1e-3;
        float vv = p.y / 70.0 + wg_noise(p.xz * 0.006) * 0.12;
        vec3 ca = texture2DBias(s_canyonTex, vec2(p.z / 90.0, vv), 1.0).rgb;
        vec3 cb = texture2DBias(s_canyonTex, vec2(p.x / 90.0, vv), 1.0).rgb;
        vec3 band = (ca * wx + cb * wz) / ws;
        vec3 rt = wg_rockTex(p, n, 0.015, 0.4);
        col = band * (0.85 + 0.3 * dot(rt, vec3(0.333)));
        // Relief: helle Schichten stehen vor, Kanten werfen Schatten
        n = wg_bump(n, p, dot(band, vec3(0.333)) * 1.5, 0.6 * nearW + 0.2);
        col *= 0.9 + 0.2 * smoothstep(0.3, 0.9, n.y);   // Kuppe etwas heller
    }

    float ndl   = mix(dot(normalize(v_normal), L), dot(n, L), 0.35);   // Relief nur sanft (keine dunklen Körner)
    float sh    = wg_shadow(p);
    bool  crown = part > 0.5 && !(part > 1.5 && part < 2.5) && !(part > 3.5 && part < 4.5);
    // Kronen (BotW): klare Licht/Schatten-Kante auf der weichen Kronenkugel, im Licht
    // ein sanfter Verlauf; Rinde etwas weicher
    float toon  = crown ? smoothstep(-0.05, 0.10, ndl) : smoothstep(0.0, 0.3, ndl);
    float soft  = smoothstep(-0.4, 0.8, ndl);
    // BotW-Toon: Kronen mit scharfer Kante auf der weichen Kronenkugel, Rinde etwas weicher;
    // heller Saum an der Silhouette
    vec3  nT    = normalize(mix(normalize(v_normal), n, 0.35));
    // Einzelblätter: weicher Übergang (lebendig, kein Flimmern); Rinde mittel
    float edgeW = part > 4.5 ? 0.30 : (crown ? 0.12 : 0.22);
    vec3  lit   = wg_toon(col, nT, V, L, sh, u_lightColor, edgeW, crown ? 0.6 : 0.4);
    // Blätter im Gegenlicht leuchten durch (wie im Vorbild: Krone gegen die Sonne hellgrün)
    if (crown)
    {
        float back = pow(max(dot(-V, L), 0.0), 2.0);
        lit += col * vec3(0.95, 1.05, 0.55) * u_lightColor.rgb * back * (0.55 + 0.45 * sh) * 0.75;
    }
    else if (part < 0.5)   // Rinde im Schatten nicht schwarz
        lit = max(lit, col * (u_lightColor.rgb * 0.35 + vec3_splat(u_lightColor.a) * 0.45));
    lit = wg_wash(lit, 0.9);
    lit = wg_aerial(lit, dist, u_fogColor.rgb);

    float ft  = clamp((dist - u_fogParams.x) / (u_fogParams.y - u_fogParams.x), 0.0, 1.0);
    float fog = (1.0 - exp(-3.0 * ft)) / (1.0 - exp(-3.0)) * u_fogParams.z;
    lit = mix(lit, u_fogColor.rgb, fog);
    gl_FragColor = vec4(clamp(lit, 0.0, 1.0), 1.0);
}
