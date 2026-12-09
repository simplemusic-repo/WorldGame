// ─────────────────────────────────────────────────────────────
//  Wolkenmuster – gemeinsam für die Wolkenschicht (fs_cloud) und
//  die Wolkenschatten am Boden (fs_block, fs_figure). Gleiche Formel →
//  der Schatten liegt genau unter der Wolke (in Richtung Sonne).
// ─────────────────────────────────────────────────────────────
#ifndef WG_CLOUDS_SH
#define WG_CLOUDS_SH

uniform vec4 u_cloud;      // xy = Windversatz (m), z = Bedeckung 0..1, w = Radius der Schicht (m)
uniform vec4 u_cloudSh;    // x = Höhe der Schicht, y = Stärke des Wolkenschattens, z = Zeit (s)

float wgc_hash(vec2 p)
{
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

float wgc_noise(vec2 p)
{
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    return mix(mix(wgc_hash(i), wgc_hash(i + vec2(1.0, 0.0)), u.x),
               mix(wgc_hash(i + vec2(0.0, 1.0)), wgc_hash(i + vec2(1.0, 1.0)), u.x), u.y);
}

float wgc_fbm(vec2 p, float t)
{
    float v = 0.0;
    float a = 0.5;
    for (int i = 0; i < 5; i++)
    {
        // jede Schicht driftet etwas anders → Wolken verformen sich langsam
        v += a * wgc_noise(p + vec2(t * 0.013 * float(i + 1), -t * 0.007 * float(i)));
        p = mul(mat2(1.6, 1.2, -1.2, 1.6), p) + vec2(3.7, 1.3);
        a *= 0.5;
    }
    return v;
}

// günstige Fassung für den Boden: nur die groben Schichten (Schatten sind ohnehin weich)
float wgc_fbm3(vec2 p, float t)
{
    float v = 0.0;
    float a = 0.5;
    for (int i = 0; i < 3; i++)
    {
        v += a * wgc_noise(p + vec2(t * 0.013 * float(i + 1), -t * 0.007 * float(i)));
        p = mul(mat2(1.6, 1.2, -1.2, 1.6), p) + vec2(3.7, 1.3);
        a *= 0.5;
    }
    return v + 0.11;   // fehlende feine Schichten im Mittel ausgleichen
}

// Schwelle der Bedeckung: großräumige Wetterlagen, mal fast klar, mal mehr Wolken
float wgc_low(vec2 p)
{
    float region = wgc_noise(p * 0.12 + vec2(17.0, 4.0));
    float cover  = u_cloud.z * (0.55 + 0.9 * region);
    return 1.02 - cover * 0.55;
}

// 1 = volle Sonne, darunter: eine Wolke steht zwischen Punkt und Sonne
float wg_cloudShade(vec3 wp, vec3 toSun)
{
    if (u_cloudSh.y <= 0.0 || toSun.y < 0.08) return 1.0;
    vec3  q  = wp + toSun * ((u_cloudSh.x - wp.y) / toSun.y);
    vec2  p  = (q.xz + u_cloud.xy) / 9000.0;
    float lo = wgc_low(p);
    float d  = smoothstep(lo - 0.06, lo + 0.30, wgc_fbm3(p, u_cloudSh.z));
    return 1.0 - u_cloudSh.y * d;
}

#endif
