$input v_info, v_worldPos, v_flow

// ─────────────────────────────────────────────────────────────
//  Wasser im BotW-Stil
//  - Farbe nach Tiefe: klares Türkis im Flachen, tiefes Blau draußen
//  - Wellen aus drei Rauschschichten, die sich unterschiedlich schnell
//    in schiefen Richtungen bewegen → keine erkennbare Wiederholung
//  - Sonnenglitzern in harten Stufen, helle Lichtstreifen im Flachen,
//    Himmelsspiegelung am flachen Blickwinkel, Schaum am Ufer
//  - Flüsse strömen sichtbar talwärts Richtung Meer (zwei versetzte
//    Phasen werden überblendet → endloses Fließen ohne Sprung)
// ─────────────────────────────────────────────────────────────

#include <bgfx_shader.sh>
uniform vec4 u_time;
#include "wg_clouds.sh"

uniform vec4 u_lightDir;
uniform vec4 u_lightColor;
uniform vec4 u_camPos;
uniform vec4 u_fogColor;
uniform vec4 u_fogParams;
uniform vec4 u_holeRect;
uniform vec4 u_skyZenith;
uniform vec4 u_uw;          // Kamera unter Wasser: x = an, y = Tiefe der Kamera, z = Höhe des Spiegels
uniform vec4 u_player;      // xyz = Figur (Schaumringe beim Schwimmen)
SAMPLER2D(s_waterTex, 5);   // gemalte Wasseroberfläche
SAMPLER2D(s_depthTex, 6);
SAMPLER2D(s_foamTex, 11);   // Schaumnetz für Uferwellen   // Meerestiefe (Wurzel-Code), je Bildpunkt
uniform vec4 u_geo;
uniform vec4 u_quality;     // y = Wasserqualität (0 einfach … 2 hoch)         // Breite/Länge des Ursprungs, 1/(m je Grad) für Breite und Länge

float hash12(vec2 p)
{
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

float vnoise(vec2 p)
{
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    float a = hash12(i);
    float b = hash12(i + vec2(1.0, 0.0));
    float c = hash12(i + vec2(0.0, 1.0));
    float d = hash12(i + vec2(1.0, 1.0));
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

// Wellenhöhe (willkürliche Einheit) an Stelle p zur Zeit t
float waves(vec2 p, float t)
{
    float h = vnoise(p * 0.045 + vec2( 0.031,  0.017) * t) * 1.00;
    h      += vnoise(p * 0.110 + vec2(-0.047,  0.029) * t) * 0.50;
    h      += vnoise(p * 0.310 + vec2( 0.023, -0.061) * t) * 0.22;
    return h;
}

void main()
{
    if (v_worldPos.x > u_holeRect.x && v_worldPos.x < u_holeRect.z &&
        v_worldPos.z > u_holeRect.y && v_worldPos.z < u_holeRect.w)
        discard;

    float t     = u_time.x;
    float depth = max(v_info.x, 0.0);
    float seaW  = 0.0;   // 1 = offenes Meer
    // Meer: Tiefe je Bildpunkt aus den Weltdaten (weich, ohne Dreiecks- und
    // Randlinien); Seen und Flüsse behalten die Tiefe aus dem Gelände
    {
        float lat = u_geo.x - v_worldPos.z * u_geo.z;
        float lon = u_geo.y + v_worldPos.x * u_geo.w;
        float dc  = texture2D(s_depthTex, vec2(fract((lon + 180.0) / 360.0), (90.0 - lat) / 180.0)).r;
        float od  = dc * dc * 6000.0;
        seaW  = smoothstep(0.004, 0.02, dc);
        depth = max(depth, mix(depth, max(od, 0.0), seaW));   // nie flacher als die Wassersäule an dieser Stelle
        depth = max(depth, 0.0);
    }
    // Wiederholung nach 8 km – praktisch unsichtbar, hält die Zahlen genau
    vec2  p     = v_worldPos.xz;   // ohne Umbruch (sonst Trennlinien)

    // Wellennormale aus Differenzen
    // Strömung: Muster wird mit dem Wasser mitgetragen. Zwei Phasen,
    // jeweils halb versetzt, werden weich überblendet → kein Rücksprung.
    // im Meer keine Strömung: kleinste Werte an Eckpunkten würden das
    // Wellenmuster entlang der Dreieckskanten versetzen (sichtbare Linien)
    vec2  flow = v_flow * (1.0 - seaW);
    float fsp  = length(flow);
    // Jeder Durchgang bekommt einen zufälligen Versatz (aus seiner Nummer)
    // → das Muster wiederholt sich nie, kein erkennbarer Loop
    float ph0  = fract(t * 0.2);
    float ph1  = fract(t * 0.2 + 0.5);
    float c0   = floor(t * 0.2);
    float c1   = floor(t * 0.2 + 0.5);
    float wb   = abs(2.0 * ph0 - 1.0);           // Gewicht Phase 1
    float riv  = (1.0 - seaW) * step(0.02, fsp); // nur fließendes Wasser hat Phasen; Seen und Meer treiben frei (nichts springt)
    vec2  r0   = vec2(hash12(vec2(c0, 3.7)), hash12(vec2(c0, 9.1))) * 400.0 * riv;
    vec2  r1   = vec2(hash12(vec2(c1, 5.3)), hash12(vec2(c1, 1.9))) * 400.0 * riv;
    vec2  o0   = -flow * ph0 * 5.0 + r0;
    vec2  o1   = -flow * ph1 * 5.0 + vec2(37.0, 11.0) * riv + r1;
    wb *= riv;                                   // Meer: nur eine, frei treibende Schicht
    float tw   = t * (1.0 - smoothstep(0.0, 0.6, fsp) * 0.7);   // Fluss: eigene Drift kleiner

    float e  = 0.6;
    float h0 = mix(waves(p + o0, tw),                 waves(p + o1, tw),                 wb);
    float hx = mix(waves(p + o0 + vec2(e, 0.0), tw),  waves(p + o1 + vec2(e, 0.0), tw),  wb);
    float hz = mix(waves(p + o0 + vec2(0.0, e), tw),  waves(p + o1 + vec2(0.0, e), tw),  wb);
    // Dünung (wie im Vertex-Shader): Neigung der langen Wellen für Licht und Spiegelung
    float dw  = smoothstep(0.4, 4.0, max(v_info.x, 0.0));
    vec2  k1 = vec2(0.110, 0.070), k2 = vec2(-0.060, 0.130), k3 = vec2(0.210, -0.170);
    vec2  sg = (k1 * cos(dot(p, k1) - t * 1.30) * 0.50 + k2 * cos(dot(p, k2) - t * 1.05 + 2.0) * 0.35
              + k3 * cos(dot(p, k3) - t * 1.90 + 4.0) * 0.15) * 0.22 * dw;
    vec3  n  = normalize(vec3((h0 - hx) * 1.3 - sg.x * 2.5, 1.0, (h0 - hz) * 1.3 - sg.y * 2.5));

    vec3  V  = normalize(u_camPos.xyz - v_worldPos);
    vec3  L  = normalize(-u_lightDir.xyz);

    // Farbe nach Tiefe: am Strand klar (Grund sichtbar), dann hellblau,
    // immer dunkler bis fast schwarz über der Tiefsee
    float tD = log(1.0 + depth) / log(1.0 + 2500.0);
    // kräftiges, tiefes Blau (nur ganz am Strand türkis)
    // Genshin-Look: klares Türkis, dann leuchtendes Blau, draußen tief (nie schwarz)
    // Vorbild (BotW): gedämpftes Türkis-Grün, in der Tiefe Petrol – nie knallblau
    vec3 shallow = vec3(0.32, 0.66, 0.58);
    vec3 light   = vec3(0.17, 0.50, 0.54);
    vec3 blue    = vec3(0.10, 0.35, 0.47);
    vec3 dark    = vec3(0.06, 0.22, 0.36);
    vec3 abyss   = vec3(0.03, 0.12, 0.24);
    vec3 col = mix(shallow, light, smoothstep(0.0, 0.22, tD));
    col = mix(col, blue,  smoothstep(0.22, 0.50, tD));
    col = mix(col, dark,  smoothstep(0.55, 0.80, tD));
    col = mix(col, abyss, smoothstep(0.78, 1.0, tD));
    float d1 = smoothstep(0.0, 2.5, depth);
    // gemalte Wasserstruktur (Vorlage): zwei Lagen, die mit der Strömung
    // bzw. langsam gegeneinander treiben → Lichtnetz und weiche Flecken
    vec2  wuv0 = (p + o0) * 0.045 + vec2(t * 0.006, t * 0.004);
    vec2  wuv1 = (p + o1) * 0.031 - vec2(t * 0.005, -t * 0.007);
    float wq   = u_quality.y;
    vec3  wt   = wq > 0.5 ? mix(texture2DBias(s_waterTex, wuv0, 0.6).rgb, texture2DBias(s_waterTex, wuv1, 0.6).rgb, 0.5)
                          : vec3(0.40, 0.55, 0.60);
    float wl   = dot(wt, vec3(0.299, 0.587, 0.114));
    col *= 0.95 + 0.10 * wl / 0.52;                                   // Struktur nur zart (keine großen Flecken)
    col += smoothstep(0.62, 0.85, wl) * 0.10 * (1.0 - smoothstep(20.0, 300.0, depth));   // helle Lichtlinien

    // helle Lichtstreifen im Flachwasser (wie Sonnenkringel am Grund)
    float band0 = vnoise((p + o0) * 0.18 + vec2(0.07, -0.05) * tw) + vnoise((p + o0) * 0.41 - vec2(0.03, 0.09) * tw) * 0.6;
    float band1 = vnoise((p + o1) * 0.18 + vec2(0.07, -0.05) * tw) + vnoise((p + o1) * 0.41 - vec2(0.03, 0.09) * tw) * 0.6;
    float band  = mix(band0, band1, wb);
    col += smoothstep(0.98, 1.08, band) * (1.0 - d1 * 0.7) * 0.28;

    // Fluss: helle Schlieren in Fließrichtung, mit dem Wasser treibend
    if (fsp > 0.01)
    {
        vec2  dir  = flow / fsp;
        vec2  q0   = vec2(dot(p + o0, dir) * 0.06, dot(p + o0, vec2(-dir.y, dir.x)) * 0.5);
        vec2  q1   = vec2(dot(p + o1, dir) * 0.06, dot(p + o1, vec2(-dir.y, dir.x)) * 0.5);
        float st   = mix(vnoise(q0), vnoise(q1), wb);
        col += smoothstep(0.72, 0.9, st) * smoothstep(0.0, 0.5, fsp) * 0.16;
    }

    col *= u_lightColor.rgb * 0.75 + vec3_splat(u_lightColor.a) * 0.45;   // Tageszeit
    // Himmel spiegelt sich bei flachem Blick
    // Spiegelung: Himmel (Verlauf wie oben) und weiche Wolken im Wasser,
    // flimmernd durch die Wellen, stärker bei flachem Blick (Fresnel)
    vec3  Rv   = reflect(-V, normalize(n + vec3(0.0, 2.0, 0.0)));
    float up   = clamp(Rv.y, 0.0, 1.0);
    vec3  skyR = mix(u_fogColor.rgb, u_skyZenith.rgb, pow(up, 0.55));
    vec2  cuv  = (v_worldPos.xz + Rv.xz / max(Rv.y, 0.05) * 3500.0) / 9000.0 + vec2(t * 0.001, 0.0);
    float cl   = wq > 0.5 ? smoothstep(0.52, 0.80, vnoise(cuv) * 0.6 + vnoise(cuv * 2.3) * 0.4) : 0.0;
    // Wolken spiegeln sich als große, weiche, weiße Flecken (durch die Wellen zerteilt)
    float clB  = cl * smoothstep(0.35, 0.75, vnoise(p * 0.12 + vec2(t * 0.05, -t * 0.03)) * 0.5 + 0.5);
    vec3  cloudC = mix(u_fogColor.rgb, vec3_splat(1.0), 0.75) * (u_lightColor.rgb * 0.75 + u_lightColor.a * 0.55);
    skyR *= vec3(0.86, 0.94, 1.0);   // Himmel spiegelt sich fast unverfälscht
    float fres = 0.04 + 0.96 * pow(1.0 - max(dot(n, V), 0.0), 5.0);
    col = mix(col, skyR, clamp(fres * 0.8 + 0.08, 0.0, 0.62));   // ruhige Spiegelung wie im Vorbild
    col = mix(col, cloudC, clB * (0.30 + 0.35 * fres) * smoothstep(0.5, 3.0, depth));

    // Sonnenglitzern in harten Stufen (Comic-Look)
    vec3  R    = reflect(-L, n);
    // Sonnenglitzern: viele kleine Funkeln statt eines großen Flecks
    float spec = pow(max(dot(R, V), 0.0), 220.0);
    float spark = wq < 1.5 ? 0.0 : smoothstep(0.55, 0.85, vnoise(p * 0.9 + vec2(t * 0.8, -t * 0.5)) * vnoise(p * 2.3 - vec2(t * 0.4, t * 0.9)) * 2.2);
    col += spec * (0.35 + 1.2 * spark) * u_lightColor.rgb;

    // ── Ufer: Wellen laufen an, Gischt als feines Netz (wie gemalt) ──
    float dS   = max(v_info.x, 0.0);                         // Tiefe direkt am Ufer (fein)
    float near = 1.0 - smoothstep(0.6, 3.0, dS);
    // unregelmäßige Wellenzüge: Tempo und Form schwanken entlang der Küste
    float sv   = vnoise(p * 0.045 + vec2(t * 0.02, 0.0));
    // Wellenkämme laufen nach außen zum Ufer (Phase wächst mit der Zeit → Richtung geringere Tiefe)
    float wave = fract(dS * 0.85 + t * (0.20 + 0.08 * sv) + vnoise(p * 0.11) * 0.9 + sv * 1.7);
    float crest = smoothstep(0.70, 0.92, wave) * (1.0 - smoothstep(0.92, 1.0, wave));
    crest *= 1.0 - smoothstep(0.3, 1.0, dS);   // nur ein schmaler Saum am Ufer, nie mitten im Wasser
    // Schaumnetz, treibt mit den Wellen Richtung Strand und löst sich auf
    vec2  fuv  = p * 0.21 + vec2(t * 0.013, -t * 0.009);
    float lace = wq > 0.5 ? texture2D(s_foamTex, fuv).r * 0.65 + texture2D(s_foamTex, p * 0.37 - vec2(t * 0.02, t * 0.011)).r * 0.5 : 0.5;
    float wob  = vnoise(p * 0.5 + vec2(0.0, t * 0.15)) * 0.25;
    float edge = 1.0 - smoothstep(0.04 + wob * 0.2, 0.22 + wob * 0.4, dS);   // Saum an der Wasserlinie
    float foam = clamp(edge * (0.55 + 0.6 * lace) + crest * near * smoothstep(0.35, 0.8, lace), 0.0, 1.0);
    // Sand schimmert im ganz Flachen durch: türkis, heller
    col = mix(col, col * vec3(0.9, 1.08, 1.05) + vec3(0.03, 0.06, 0.05), near * 0.5);
    col = mix(col, vec3(0.96, 0.99, 1.0), foam * 0.85);
    depth = mix(depth, dS, near);

    // Durchsichtig im Flachen, deckend in der Tiefe
    // Schaumringe um die Figur, wenn sie im Wasser ist (laufen nach außen und vergehen)
    {
        float pd   = length(v_worldPos.xz - u_player.xz);
        float inW  = 1.0 - smoothstep(0.6, 1.4, abs(v_worldPos.y - u_player.y));
        // u_player.w: wie sehr die Figur im Wasser steht (0 = an Land: keine Ringe)
        // weich und dezent: breite, flache Ringe, unregelmäßig, laufen langsam aus
        float wob  = vnoise(vec2(atan2(v_worldPos.z - u_player.z, v_worldPos.x - u_player.x) * 3.0, t * 0.6)) * 0.35;
        float rw   = fract((pd + wob) * 0.75 - t * 0.45);
        float ring = smoothstep(0.55, 0.85, rw) * (1.0 - smoothstep(0.85, 1.0, rw));
        ring *= (1.0 - smoothstep(0.4, 2.6, pd)) * smoothstep(0.2, 0.5, pd) * inW * u_player.w;
        ring *= 0.5 + 0.5 * vnoise(vec2(atan2(v_worldPos.z - u_player.z, v_worldPos.x - u_player.x) * 5.0, t * 1.3));
        ring *= 0.35;
        foam = max(foam, ring);
        col  = mix(col, vec3(0.92, 0.97, 1.0), ring);
    }
    // klar: im Flachen sieht man den Grund (Steine, Sand), tiefer wird es blau und deckend
    float alpha = mix(0.55, 1.0, smoothstep(0.0, 5.0, depth));   // im Flachen weniger durchsichtig, Ufer klar begrenzt
    alpha = max(alpha, foam * 0.9);
    alpha = mix(alpha, 1.0, fres * 0.35);

    float dist = length(v_worldPos - u_camPos.xyz);
    {   // Wolken zwischen Auge und Wasser
        vec4 cl = wg_cloudVolume(u_camPos.xyz, (v_worldPos - u_camPos.xyz) / max(dist, 0.01), dist, L, u_lightColor.rgb, u_lightColor.a);
        col = col * (1.0 - cl.a) + cl.rgb;
        alpha = mix(alpha, 1.0, cl.a);
    }
    // Dunst: setzt früh und ganz sanft ein, wird zum Horizont dicht
    float ft   = clamp((dist - u_fogParams.x) / (u_fogParams.y - u_fogParams.x), 0.0, 1.0);
    float fog  = (1.0 - exp(-3.0 * ft)) / (1.0 - exp(-3.0)) * u_fogParams.z;
    col = mix(col, u_fogColor.rgb, fog);

    // Kamera unter Wasser: Flächen (auch ferne Wasserspiegel von unten) im selben Trüb wie die Blöcke
    if (u_uw.x > 0.001)
    {
        float camDepth  = u_uw.y;
        float fragDepth = max(u_uw.z - v_worldPos.y, 0.0);
        float dark = exp(-(camDepth + fragDepth) * 0.045);
        vec3  murk = vec3(0.10, 0.32, 0.34) * (0.25 + 0.75 * dark) * (u_lightColor.rgb * 0.7 + 0.3);
        float fogA = 1.0 - exp(-dist / mix(9.0, 22.0, dark));
        col   = mix(col * mix(0.35, 1.0, dark), murk, fogA * u_uw.x);
        alpha = mix(alpha, 1.0, fogA * u_uw.x);
    }
    gl_FragColor = vec4(clamp(col, 0.0, 1.0), alpha);
}
