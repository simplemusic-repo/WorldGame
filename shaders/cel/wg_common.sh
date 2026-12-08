// ─────────────────────────────────────────────────────────────
//  Gemeinsame Helfer: gemaltes Rauschen und weiche Schatten
// ─────────────────────────────────────────────────────────────

float wg_hash12(vec2 p)
{
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

float wg_noise(vec2 p)
{
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    return mix(mix(wg_hash12(i), wg_hash12(i + vec2(1.0, 0.0)), u.x),
               mix(wg_hash12(i + vec2(0.0, 1.0)), wg_hash12(i + vec2(1.0, 1.0)), u.x), u.y);
}

float wg_fbm(vec2 p)
{
    float v = 0.0;
    float a = 0.5;
    for (int i = 0; i < 4; i++)
    {
        v += a * wg_noise(p);
        p = vec2(p.x * 1.6 + p.y * 1.2, -p.x * 1.2 + p.y * 1.6) + vec2(5.3, 1.7);
        a *= 0.5;
    }
    return v;
}

// Pinselstriche: gestrecktes Rauschen, Richtung wechselt großräumig
float wg_strokes(vec2 p)
{
    float ang = wg_noise(p * 0.05) * 6.2831;
    vec2  d   = vec2(cos(ang), sin(ang));
    vec2  q   = vec2(dot(p, d) * 0.35, dot(p, vec2(-d.y, d.x)) * 2.2);
    return wg_noise(q);
}

// "Verwaschen": Kontrast und Sättigung etwas zurücknehmen, warmer Schleier
vec3 wg_wash(vec3 c, float amount)
{
    float l = dot(c, vec3(0.299, 0.587, 0.114));
    c = mix(c, vec3_splat(l), 0.12 * amount);
    c = mix(c, vec3(0.80, 0.84, 0.80) * l + vec3(0.06, 0.06, 0.05), 0.10 * amount);
    return c;
}

// ── Schatten (Schattenkarte um die Figur) ───────────────────
SAMPLER2DSHADOW(s_shadowMap, 4);
uniform mat4 u_shadowMtx;
uniform vec4 u_shadowParams;   // x = Stärke 0..1, y = Texelgröße, zw = Mitte (x,z) des Schattenbereichs
uniform vec4 u_shadowRange;    // x = Radius, ab dem ausgeblendet wird, y = Radius ganz aus

float wg_shadow(vec3 wp)
{
    if (u_shadowParams.x <= 0.0) return 1.0;
    vec4 sc = mul(u_shadowMtx, vec4(wp, 1.0));
    vec3 c  = sc.xyz / sc.w;
    if (c.x <= 0.0 || c.x >= 1.0 || c.y <= 0.0 || c.y >= 1.0 || c.z >= 1.0) return 1.0;
    float t = u_shadowParams.y;
    float z = c.z - 0.0015;
    // weiche Kante: 3×3 Proben (jede mit Hardware-Vergleich + Filter)
    float s = 0.0;
    for (int y = -1; y <= 1; y++)
        for (int x = -1; x <= 1; x++)
            s += shadow2D(s_shadowMap, vec3(c.xy + vec2(float(x), float(y)) * t * 1.5, z));
    s /= 9.0;
    float d    = length(wp.xz - u_shadowParams.zw);
    float fade = 1.0 - smoothstep(u_shadowRange.x, u_shadowRange.y, d);
    return mix(1.0, s, u_shadowParams.x * fade);
}
