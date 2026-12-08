$input v_normal, v_color0, v_info, v_worldPos

// ─────────────────────────────────────────────────────────────
//  Gelände-Fragment-Shader – Cel-Shading im BotW/WoW-Stil
//
//  Die Welt-Datei liefert nur Klimafarbe, Höhe und Wasser. Alles
//  andere wird hier "interpretiert":
//    Almwiese / Schnee  → aus Höhe + Breitengrad (Schneegrenze)
//    Fels               → aus der Steilheit
//    Strand             → knapp über dem Meer
//  Licht in wenigen harten Stufen, kräftige Farben, Dunst in der Ferne.
// ─────────────────────────────────────────────────────────────

#include <bgfx_shader.sh>

uniform vec4 u_lightDir;    // xyz = Richtung, in die das Licht fällt
uniform vec4 u_lightColor;  // rgb = Sonnenfarbe, a = Umgebungslicht
uniform vec4 u_camPos;      // xyz = Kameraposition
uniform vec4 u_fogColor;    // rgb = Dunstfarbe (= Himmel)
uniform vec4 u_fogParams;   // x = Beginn (m), y = Ende (m), z = Stärke
uniform vec4 u_holeRect;    // xmin, zmin, xmax, zmax: hier liegt das feine Bodennetz

float snowLine(float alat)
{
    // grob: Äquator 5000 m, Alpen ~2900 m, Arktis ~Meereshöhe
    if (alat < 30.0) return mix(5000.0, 4600.0, alat / 30.0);
    if (alat < 45.0) return mix(4600.0, 2900.0, (alat - 30.0) / 15.0);
    if (alat < 60.0) return mix(2900.0, 1500.0, (alat - 45.0) / 15.0);
    if (alat < 70.0) return mix(1500.0,  300.0, (alat - 60.0) / 10.0);
    return mix(300.0, -100.0, (alat - 70.0) / 20.0);
}

void main()
{
    // Grobes Gelände unter dem feinen Bodennetz aussparen
    if (v_worldPos.x > u_holeRect.x && v_worldPos.x < u_holeRect.z &&
        v_worldPos.z > u_holeRect.y && v_worldPos.z < u_holeRect.w)
        discard;

    vec3  n      = normalize(v_normal);
    float h      = v_info.x;
    float alat   = abs(v_info.y);
    float slope  = 1.0 - n.y;
    bool  water  = v_color0.a > 0.5;

    vec3 col = v_color0.rgb;

    if (water)
    {
        // Seegrund: heller Sand, wird von der Wasserfläche darüber eingefärbt
        col = vec3(0.80, 0.74, 0.54);
    }
    else
    {
        float snow = snowLine(alat);
        float tree = snow - 900.0;

        // Strand knapp über dem Meer
        col = mix(vec3(0.90, 0.83, 0.60), col, smoothstep(2.0, 6.0, h));
        // Almwiese oberhalb der Baumgrenze
        col = mix(col, vec3(0.50, 0.64, 0.36), smoothstep(tree - 60.0, tree + 60.0, h));
        // Fels an steilen Hängen
        col = mix(col, vec3(0.54, 0.50, 0.46), smoothstep(0.30, 0.38, slope));
        // Schnee (rutscht an sehr steilen Wänden ab)
        float s = smoothstep(snow - 40.0, snow + 40.0, h) * (1.0 - smoothstep(0.55, 0.65, slope));
        col = mix(col, vec3(0.95, 0.97, 1.0), s);
    }

    // Cel-Shading: wenige harte Lichtstufen
    vec3  L    = normalize(-u_lightDir.xyz);
    float ndl  = dot(n, L);
    float band = ndl > 0.55 ? 1.0 : (ndl > 0.20 ? 0.80 : (ndl > -0.10 ? 0.62 : 0.50));
    band += (ndl - 0.6) * 0.35;   // weicher Verlauf innerhalb der Stufen → Wellen bleiben sichtbar
    vec3  lit  = col * (u_lightColor.rgb * band + vec3_splat(u_lightColor.a) * 0.35);

    // Farben etwas überzeichnen
    float lum = dot(lit, vec3(0.299, 0.587, 0.114));
    lit = mix(vec3_splat(lum), lit, 1.25);

    // Dunst zur Ferne hin (versteckt auch den Kachelrand)
    float dist = length(v_worldPos - u_camPos.xyz);
    // Dunst: setzt früh und ganz sanft ein, wird zum Horizont dicht
    float ft   = clamp((dist - u_fogParams.x) / (u_fogParams.y - u_fogParams.x), 0.0, 1.0);
    float fog  = (1.0 - exp(-3.0 * ft)) / (1.0 - exp(-3.0)) * u_fogParams.z;
    lit = mix(lit, u_fogColor.rgb, fog);

    gl_FragColor = vec4(clamp(lit, 0.0, 1.0), 1.0);
}
