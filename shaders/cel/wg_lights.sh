// ─────────────────────────────────────────────────────────────
//  Lichter in Echtzeit: Fackeln und Lagerfeuer (bis 8 nahe Lichter)
//  u_lights[0…7] = Position (xyz) + Stärke (w, flackert)
//  u_lights[8]   = x: Anzahl, y: Himmelslicht der Figuren (Höhle 0 … 1)
// ─────────────────────────────────────────────────────────────
uniform vec4 u_lights[9];

vec3 wg_pointLights(vec3 p, vec3 n)
{
    vec3  acc = vec3_splat(0.0);
    float cnt = u_lights[8].x;
    for (int i = 0; i < 8; ++i)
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
            // warmes Feuerlicht, nah fast gelb, weiter weg tiefer orange
            vec3  fire = mix(vec3(1.00, 0.46, 0.16), vec3(1.00, 0.78, 0.42), att);
            acc += fire * (att * ndl * L.w * 1.6);
        }
    }
    return acc;
}
