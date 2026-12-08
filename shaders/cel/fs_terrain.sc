$input v_normal, v_color0, v_info, v_worldPos

// ─────────────────────────────────────────────────────────────
//  Gelände-Fragment-Shader im BotW-Stil
//
//  Die Welt-Datei liefert nur Klimafarbe, Höhe und Wasser. Alles
//  andere wird hier "gemalt":
//    gemalte Bodentextur  → weiche Flecken, Pinselstriche, Erdstellen
//    Almwiese / Schnee    → aus Höhe + Breitengrad (unregelmäßige Grenzen)
//    Fels                 → aus der Steilheit (ausgefranst)
//    Strand               → knapp über dem Meer
//  Licht weich und leicht verwaschen, nirgends harte gerade Kanten.
// ─────────────────────────────────────────────────────────────

#include <bgfx_shader.sh>
#include "wg_common.sh"
#include "wg_rock.sh"

uniform vec4 u_lightDir;    // xyz = Richtung, in die das Licht fällt
uniform vec4 u_lightColor;  // rgb = Sonnen-/Mondfarbe, a = Umgebungslicht
uniform vec4 u_camPos;      // xyz = Kameraposition
uniform vec4 u_fogColor;    // rgb = Dunstfarbe (= Himmel am Horizont)
uniform vec4 u_fogParams;   // x = Beginn (m), y = Ende (m), z = Stärke
uniform vec4 u_holeRect;    // xmin, zmin, xmax, zmax: hier liegt das feine Bodennetz

float snowLine(float alat)
{
    if (alat < 30.0) return mix(5000.0, 4600.0, alat / 30.0);
    if (alat < 45.0) return mix(4600.0, 2900.0, (alat - 30.0) / 15.0);
    if (alat < 60.0) return mix(2900.0, 1500.0, (alat - 45.0) / 15.0);
    if (alat < 70.0) return mix(1500.0,  300.0, (alat - 60.0) / 10.0);
    return mix(300.0, -100.0, (alat - 70.0) / 20.0);
}

void main()
{
    if (v_worldPos.x > u_holeRect.x && v_worldPos.x < u_holeRect.z &&
        v_worldPos.z > u_holeRect.y && v_worldPos.z < u_holeRect.w)
        discard;

    float dist  = length(v_worldPos - u_camPos.xyz);
    vec2  q     = v_worldPos.xz;   // ohne Umbruch (sonst gerade Kanten im Muster)
    // Detailstufen je nach Entfernung (fern: nur große Flecken → kein Flimmern)
    float nearW = 1.0 - smoothstep(25.0, 140.0, dist);
    float midW  = 1.0 - smoothstep(250.0, 2500.0, dist);
    float farW  = 1.0 - smoothstep(6000.0, 60000.0, dist);

    // Normale leicht "malerisch" verbiegen → keine glatten Dreiecksflächen
    float bx = wg_fbm(q * 0.004 + vec2(3.0, 9.0)) - 0.5;
    float bz = wg_fbm(q * 0.004 + vec2(11.0, 2.0)) - 0.5;
    vec3  n  = normalize(normalize(v_normal) + vec3(bx, 0.0, bz) * 0.35 * farW);

    float h      = v_info.x;
    float alat   = abs(v_info.y);
    float slope  = 1.0 - n.y;
    bool  water  = v_color0.a > 0.5;

    // großräumige Unregelmäßigkeit für alle Grenzen
    float wob  = wg_fbm(q * 0.0011) - 0.5;
    float wob2 = wg_fbm(q * 0.013 + vec2(7.0, 3.0)) - 0.5;

    vec3 col = v_color0.rgb;
    // Bodenfarbe: weiche, gemalte Flecken in mehreren Größen
    float big   = wg_fbm(q * 0.0025);
    float mid   = wg_fbm(q * 0.035 + vec2(1.0, 4.0));
    float small = wg_fbm(q * 0.45);
    float strok = wg_strokes(q * 1.3);
    col *= 0.90 + 0.20 * big * farW + (0.14 * mid - 0.07) * midW;
    col *= 1.0 + (0.10 * small + 0.10 * strok - 0.10) * nearW;
    // warme/kühle Zonen wie gemalt
    float tint = wg_noise(q * 0.0009 + vec2(17.0, 5.0));
    col *= mix(vec3(0.95, 1.0, 1.03), vec3(1.05, 1.0, 0.94), tint);

    // Grasboden-Textur: Muster aus dem Bild, Farbe aus der Vegetation
    {
        vec3  gt  = wg_groundTex(q, 0.16, 0.0);
        vec3  avg = vec3(0.42, 0.47, 0.23);             // Mittelwert der Grastextur
        vec3  tinted = gt / avg * v_color0.rgb;
        col = mix(col, tinted * (0.92 + 0.16 * big), 0.85 * midW);
    }

    if (water)
    {
        col = vec3(0.80, 0.74, 0.54) * (0.9 + 0.2 * mid);   // Seegrund: Sand
    }
    else
    {
        // vereinzelte Erd- und trockene Stellen (nur im Grünen)
        float dirt = smoothstep(0.62, 0.78, wg_fbm(q * 0.06 + vec2(31.0, 8.0))) * midW;
        col = mix(col, vec3(0.55, 0.46, 0.32) * (0.9 + 0.2 * small), dirt * 0.45);

        float snow = snowLine(alat) + wob * 500.0;
        float tree = snow - 900.0 + wob2 * 250.0;

        col = mix(vec3(0.90, 0.83, 0.60), col, smoothstep(2.0, 6.0 + wob2 * 4.0, h));                 // Strand
        col = mix(col, vec3(0.52, 0.62, 0.38) * (0.9 + 0.2 * mid), smoothstep(tree - 300.0, tree + 100.0, h));   // Almwiese
        // gemalte Felstextur mit Schichten (BotW: warmes Grau, weich)
        // Felswände wie in BotW gemalt: große weiche Formen, senkrechte
        // Rinnen und Wülste, warmes Grau, in Spalten ein Hauch Moos
        // an Wänden senkrecht gemalt, auf flachem Gelände von oben (keine Höhenringe)
        float wall  = smoothstep(0.35, 0.75, slope);
        vec2  fp    = mix(v_worldPos.xz, vec2(v_worldPos.x * 0.7 + v_worldPos.z * 0.7, v_worldPos.y), wall);
        float r1    = wg_fbm(fp * vec2(0.018, 0.007) + vec2(3.0, 1.0));
        float r2    = wg_fbm(fp * vec2(0.09, 0.035) + vec2(9.0, 4.0));
        float r3    = wg_noise(fp * vec2(0.6, 0.25));
        float layer = r1 * 0.55 + r2 * 0.35 + r3 * 0.10 * nearW;
        vec3  rockC = mix(vec3(0.44, 0.42, 0.40), vec3(0.74, 0.71, 0.67), smoothstep(0.25, 0.75, layer));
        rockC = mix(rockC, vec3(0.62, 0.58, 0.52), (wg_noise(q * 0.004) - 0.5) * 0.4 + 0.2);       // warme Zonen
        // Felswände mit der gemalten Felstextur (zwei Maßstäbe, nah sichtbar)
        vec3 rockT = wg_rockTex(v_worldPos, n, 0.07, fract(wg_noise(q * 0.0005) * 3.0));
        rockC = mix(rockC, rockT * (0.85 + 0.25 * big), 0.75 * midW);
        rockC = mix(rockC, vec3(0.40, 0.48, 0.30), smoothstep(0.55, 0.30, r2) * 0.22);              // Moos in Spalten
        // Nach oben immer kahler: erst lückige Matten, dann Geröll, dann Fels
        float bare   = smoothstep(tree - 150.0, tree + 700.0, h + wob * 350.0);
        float patchy = wg_fbm(q * 0.012 + vec2(13.0, 4.0));
        float bareA  = clamp(bare * (0.65 + 0.7 * patchy), 0.0, 1.0);
        vec3  scree  = mix(vec3(0.57, 0.54, 0.49), vec3(0.69, 0.65, 0.59), small) * (0.94 + 0.12 * mid);
        // Bergboden-Textur (Geröll, Steinplatten, Moos) für kahle Hänge
        vec3  mtex   = wg_groundTex(q, 0.11, 1.0) * 1.12;
        scree = mix(scree, mtex, 0.85 * midW);
        col = mix(col, scree, smoothstep(0.15, 0.65, bareA));
        col = mix(col, rockC, smoothstep(0.55, 0.95, bareA + (mid - 0.5) * 0.35));
        // Fels an steilen Hängen, ausgefranste Grenze
        float rockN = slope + wob2 * 0.12 + (mid - 0.5) * 0.10 + bare * 0.10;
        float rock  = smoothstep(0.26, 0.40, rockN);
        // heller Grasrand oben an Felskanten (wie gemalt)
        float rim = smoothstep(0.16, 0.26, rockN) * (1.0 - rock);
        col = mix(col, col * 1.10 + vec3(0.02, 0.03, 0.0), rim * 0.35);
        col = mix(col, rockC, rock);
        // Schnee, rutscht an Steilwänden ab, Rand ausgefranst
        float s = smoothstep(snow - 80.0, snow + 80.0, h + wob2 * 150.0) * (1.0 - smoothstep(0.50, 0.70, slope + wob2 * 0.1));
        col = mix(col, vec3(0.84, 0.87, 0.92) * (0.96 + 0.06 * mid), s);   // nicht überstrahlt → Schatten bleiben sichtbar
    }

    // Licht: weich (umhüllend), dazu Himmelslicht von oben und Schatten
    vec3  L     = normalize(-u_lightDir.xyz);
    float ndl   = dot(n, L);
    // Comic-Look wie BotW: zwei Licht-Töne mit weichem Übergang + sanfter Verlauf
    float sh    = wg_shadow(v_worldPos);
    float toon  = smoothstep(0.02, 0.28, ndl + (wob2 * 0.12));
    float soft  = smoothstep(-0.35, 0.75, ndl);
    // Seegrund: nur weiches Licht (harte Stufen würden durchs Wasser als Linien wirken)
    float light = mix(0.64, 1.05, mix(water ? soft : mix(toon, soft, 0.35), soft, 0.0) * sh);
    vec3  amb   = vec3_splat(u_lightColor.a) * (0.30 + 0.12 * n.y);
    vec3  lit   = col * (u_lightColor.rgb * light + amb);

    // leicht verwaschen wie gemalt
    lit = wg_wash(lit, 0.7);

    // Dunst: früh und sanft, am Horizont dicht; hohe Gipfel ragen heraus
    float ft    = clamp((dist - u_fogParams.x) / (u_fogParams.y - u_fogParams.x), 0.0, 1.0);
    float fog   = (1.0 - exp(-3.0 * ft)) / (1.0 - exp(-3.0)) * u_fogParams.z;
    float above = max(v_worldPos.y - max(u_camPos.y, 0.0), 0.0);
    float lift  = smoothstep(500.0, 9000.0, above);
    float farFt = clamp((dist - u_fogParams.x) / (u_fogParams.y * 2.2 - u_fogParams.x), 0.0, 1.0);
    float fogHigh = (1.0 - exp(-3.0 * farFt)) / (1.0 - exp(-3.0)) * 0.82;
    fog = mix(fog, fogHigh, lift);
    lit = mix(lit, u_fogColor.rgb, fog);

    gl_FragColor = vec4(clamp(lit, 0.0, 1.0), 1.0);
}
