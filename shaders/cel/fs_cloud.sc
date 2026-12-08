$input v_info, v_worldPos

// ─────────────────────────────────────────────────────────────
//  Zarte Wolken im BotW-Stil
//  - weiches, mehrschichtiges Rauschen, das langsam mit dem Wind zieht
//    und sich dabei verformt (keine erkennbare Wiederholung)
//  - helle, sonnige Oberseite, leicht bläuliche Schattenseite
//  - zum Horizont hin dünner und himmelfarben → kein harter Rand
// ─────────────────────────────────────────────────────────────

#include <bgfx_shader.sh>

uniform vec4 u_lightDir;
uniform vec4 u_lightColor;
uniform vec4 u_camPos;
uniform vec4 u_fogColor;
uniform vec4 u_cloud;      // xy = Windversatz (m), z = Bedeckung 0..1, w = Radius der Schicht (m)
uniform vec4 u_time;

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
    return mix(mix(hash12(i), hash12(i + vec2(1.0, 0.0)), u.x),
               mix(hash12(i + vec2(0.0, 1.0)), hash12(i + vec2(1.0, 1.0)), u.x), u.y);
}

float fbm(vec2 p, float t)
{
    float v = 0.0;
    float a = 0.5;
    for (int i = 0; i < 5; i++)
    {
        // jede Schicht driftet etwas anders → Wolken verformen sich langsam
        v += a * vnoise(p + vec2(t * 0.013 * float(i + 1), -t * 0.007 * float(i)));
        p = mul(mat2(1.6, 1.2, -1.2, 1.6), p) + vec2(3.7, 1.3);
        a *= 0.5;
    }
    return v;
}

void main()
{
    float t = u_time.x;
    vec2  p = (v_worldPos.xz + u_cloud.xy) / 9000.0;

    float n = fbm(p, t);
    // großräumige Wetterlagen: mal fast klar, mal mehr Wolken
    float region = vnoise(p * 0.12 + vec2(17.0, 4.0));
    float cover  = u_cloud.z * (0.55 + 0.9 * region);
    float lo     = 1.02 - cover * 0.55;
    float dens   = smoothstep(lo, lo + 0.22, n);

    // Lichtseite: Probe ein Stück Richtung Sonne → dichter = Schatten
    vec2  L2  = normalize(-u_lightDir.xz + vec2(1e-4, 0.0));
    float n2  = fbm(p + L2 * 0.06, t);
    float lit = clamp(0.62 + (n - n2) * 3.5, 0.0, 1.0);
    vec3  shadowCol = vec3(0.70, 0.78, 0.90);
    vec3  sunCol    = vec3(1.00, 0.99, 0.96);
    vec3  col = mix(shadowCol, sunCol, lit);
    col = mix(col, sunCol, smoothstep(0.3, 1.0, 1.0 - dens) * 0.4);   // zarte Ränder heller
    col *= u_lightColor.rgb * 0.85 + vec3_splat(u_lightColor.a) * 0.45;   // Tageszeit (Abendrot, Nacht)

    // zum Rand der Schicht (Horizont) ausblenden und in den Himmel übergehen
    float dist = length(v_worldPos.xz - u_camPos.xz);
    float edge = 1.0 - smoothstep(u_cloud.w * 0.35, u_cloud.w * 0.92, dist);
    col = mix(u_fogColor.rgb, col, 0.35 + 0.65 * edge);

    float alpha = dens * 0.82 * edge;
    if (alpha < 0.003) discard;
    gl_FragColor = vec4(col, alpha);
}
