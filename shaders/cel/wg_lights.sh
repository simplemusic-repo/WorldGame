// ─────────────────────────────────────────────────────────────
//  Lichter in Echtzeit: Fackeln, Lagerfeuer, Lava und Kristalle (bis 12 nahe Lichter, je mit Farbe)
//  u_lights[0…11] = Position (xyz) + Stärke (w, flackert)
//  u_lights[12]   = x: Anzahl, y: Himmelslicht der Figuren (Höhle 0 … 1)
// ─────────────────────────────────────────────────────────────
uniform vec4 u_lights[13];
uniform vec4 u_lightCol[12];   // Farbe je Licht (Feuer warm, Kristalle bunt)

vec3 wg_pointLights(vec3 p, vec3 n)
{
    vec3  acc = vec3_splat(0.0);
    float cnt = u_lights[12].x;
    for (int i = 0; i < 12; ++i)
    {
        if (float(i) < cnt)
        {
            vec4  L  = u_lights[i];
            vec3  d  = L.xyz - p;
            float dist = length(d);
            float R  = 6.0 + 4.0 * L.w;                          // Reichweite wächst mit der Stärke
            float att = clamp(1.0 - dist / R, 0.0, 1.0);
            att = att * att;
            float ndl = 0.30 + 0.70 * max(dot(n, d / max(dist, 0.001)), 0.0);
            // Farbe des Lichts; nah etwas heller (Feuer: nah fast gelb, weiter weg tiefer orange)
            vec3  lc = u_lightCol[i].rgb;
            vec3  fire = mix(lc * vec3(1.0, 0.75, 0.6), min(lc * 1.25, vec3_splat(1.0)), att);
            acc += fire * (att * ndl * L.w * 1.6);
        }
    }
    return acc;
}
