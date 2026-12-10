// ─────────────────────────────────────────────────────────────
//  Wolkenmuster – gemeinsam für die Wolkenschicht (fs_cloud) und
//  die Wolkenschatten am Boden (fs_block, fs_figure). Gleiche Formel →
//  der Schatten liegt genau unter der Wolke (in Richtung Sonne).
// ─────────────────────────────────────────────────────────────
#ifndef WG_CLOUDS_SH
#define WG_CLOUDS_SH

uniform vec4 u_cloud;      // xy = Windversatz (m), z = Bedeckung 0..1, w = Radius der Schicht (m)
SAMPLER2D(s_oro, 12);   // Gelände: Stau (mehr Wolken) und Lee (weniger), 0,5 = neutral
uniform vec4 u_oroRect;  // x0, z0, Größe (m), an
uniform vec4 u_cloudSh;    // x = Untergrenze der Wolken (Welt-y), y = Stärke des Schattens (0 = Wolken aus), z = Zeit (s), w = Dicke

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

// Bedeckung 0…1 an einer Stelle (dasselbe Muster für Wolken und Schatten)
float wgc_cover(vec2 xz)
{
    vec2  p  = (xz + u_cloud.xy) / 3200.0;                    // Quellwolken: wenige hundert Meter bis 2 km
    float lo = wgc_low(p * 0.35) + 0.06;                       // Wetterlage großräumig, Wolken einzeln
    if (u_oroRect.w > 0.5)
    {
        vec2 ou = (xz - u_oroRect.xy) / u_oroRect.z;
        float oro = texture2DLod(s_oro, ou, 0.0).r * 2.0 - 1.0;
        float edge = smoothstep(0.0, 0.08, min(min(ou.x, ou.y), min(1.0 - ou.x, 1.0 - ou.y)));   // am Rand neutral
        lo -= oro * 0.22 * edge;                                  // Stau: Schwelle tiefer → mehr Wolken
    }
    return smoothstep(lo, lo + 0.16, wgc_fbm3(p, u_cloudSh.z)); // klare Ränder
}

// 1 = volle Sonne, darunter: eine Wolke steht zwischen Punkt und Sonne
float wg_cloudShade(vec3 wp, vec3 toSun)
{
    if (u_cloudSh.y <= 0.0 || toSun.y < 0.08) return 1.0;
    float h = u_cloudSh.x + u_cloudSh.w * 0.4;
    if (wp.y > h) return 1.0;                                  // über den Wolken: Sonne
    vec3  q = wp + toSun * ((h - wp.y) / toSun.y);
    return 1.0 - u_cloudSh.y * wgc_cover(q.xz);
}

// ── Wolken als Schicht mit Volumen ────────────────────────────
// Untergrenze flach, oben gewölbt (Quellwolken); Höhe der Wolke an jeder Stelle aus der Bedeckung.
// Gerechnet wird nur das Stück des Blicks zwischen Auge und Punkt (tMax) – so scheinen Wolken nie durch
// Wände oder Fels, hüllen Berge aber ein. Ergebnis: rgb (vormultipliert) und Deckkraft.
vec4 wg_cloudVolume(vec3 ro, vec3 rd, float tMax, vec3 sunDir, vec3 sunCol, float amb)
{
    if (u_cloudSh.y <= 0.0) return vec4_splat(0.0);
    float b0 = u_cloudSh.x, b1 = u_cloudSh.x + u_cloudSh.w;
    float t0, t1;
    if (abs(rd.y) < 1e-4)
    {
        if (ro.y < b0 || ro.y > b1) return vec4_splat(0.0);
        t0 = 0.0; t1 = tMax;
    }
    else
    {
        float ta = (b0 - ro.y) / rd.y, tb = (b1 - ro.y) / rd.y;
        t0 = max(min(ta, tb), 0.0);
        t1 = min(max(ta, tb), tMax);
    }
    t1 = min(t1, t0 + 40000.0);
    if (t1 <= t0) return vec4_splat(0.0);

    const int N = 24;
    float ds = (t1 - t0) / float(N);
    float jit = fract(sin(dot(rd.xz * 1000.0 + rd.y * 377.0, vec2(12.9898, 78.233))) * 43758.5453);   // versetzter Start gegen Streifen
    vec3  acc = vec3_splat(0.0);
    float T = 1.0;
    float lit = clamp(sunDir.y * 3.0 + 0.2, 0.0, 1.0);
    for (int i = 0; i < N; i++)
    {
        float t = t0 + (float(i) + jit) * ds;
        vec3  p = ro + rd * t;
        float c = wgc_cover(p.xz);
        if (c > 0.01)
        {
            float top = b0 + u_cloudSh.w * pow(c, 0.6);
            float bot = b0 + u_cloudSh.w * 0.12 * (1.0 - c);
            float inside = clamp((top - p.y) / 45.0, 0.0, 1.0) * clamp((p.y - bot) / 30.0, 0.0, 1.0);
            if (inside > 0.0)
            {
                float a   = 1.0 - exp(-inside * 0.012 * ds);
                float h01 = clamp((p.y - bot) / max(top - bot, 1.0), 0.0, 1.0);
                // unten grau-blau, oben hell von der Sonne beschienen
                vec3  col = mix(vec3(0.52, 0.58, 0.68), vec3(1.0, 1.0, 1.0), h01 * (0.4 + 0.6 * lit))
                          * (sunCol * 0.85 * lit + amb * 0.9 + 0.05);
                acc += T * a * col;
                T   *= 1.0 - a;
                if (T < 0.03) break;
            }
        }
    }
    // sehr ferne Wolken verblassen zum Horizont
    float fade = exp(-t0 / 45000.0);
    return vec4(acc * fade, (1.0 - T) * fade);
}

#endif
