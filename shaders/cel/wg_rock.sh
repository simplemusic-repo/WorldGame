// ─────────────────────────────────────────────────────────────
//  Felstextur (gemalt), dreiseitig projiziert → nirgends gestreckt.
//  Zwei Maßstäbe übereinander, damit sich nichts sichtbar wiederholt;
//  leicht unscharf (gröbere Mipmap) für den verwaschenen BotW-Look.
// ─────────────────────────────────────────────────────────────

SAMPLER2D(s_rockTex, 1);

vec3 wg_rockSample(vec2 uv)
{
    return texture2DBias(s_rockTex, uv, 0.9).rgb;
}

// p = Weltposition, n = Normale, scale = Wiederholungen pro Meter,
// seed = 0..1 (Versatz und Drehung je Stein)
vec3 wg_rockTex(vec3 p, vec3 n, float scale, float seed)
{
    vec3  bw = pow(abs(n), vec3_splat(4.0));
    bw /= (bw.x + bw.y + bw.z);
    float a  = seed * 6.2831;
    float ca = cos(a);
    float sa = sin(a);
    vec2  off = vec2(seed * 17.31, seed * 9.73);
    vec2  ux = p.zy * scale; ux = vec2(ux.x * ca - ux.y * sa, ux.x * sa + ux.y * ca) + off;
    vec2  uy = p.xz * scale; uy = vec2(uy.x * ca - uy.y * sa, uy.x * sa + uy.y * ca) + off.yx;
    vec2  uz = p.xy * scale; uz = vec2(uz.x * ca - uz.y * sa, uz.x * sa + uz.y * ca) + off * 0.7;
    vec3  c1 = wg_rockSample(ux) * bw.x + wg_rockSample(uy) * bw.y + wg_rockSample(uz) * bw.z;
    // zweiter, gröberer Maßstab gegen Wiederholung
    float s2 = scale * 0.37;
    vec3  c2 = wg_rockSample(p.zy * s2 + off * 1.3) * bw.x + wg_rockSample(p.xz * s2 + off.yx * 1.3) * bw.y
             + wg_rockSample(p.xy * s2 + off * 0.9) * bw.z;
    vec3  c  = mix(c1, c2, 0.35);
    // verwaschen: etwas weniger Kontrast und Sättigung
    float l  = dot(c, vec3(0.299, 0.587, 0.114));
    c = mix(c, vec3_splat(l), 0.18);
    c = mix(c, vec3_splat(0.55), 0.12);
    return c;
}

// ── Bodentexturen: Bergboden (Geröll, Fels, Moos) und Grasboden ──
SAMPLER2D(s_mountainTex, 2);
SAMPLER2D(s_grassTex, 3);

// von oben projiziert, zwei Maßstäbe gegen Wiederholung, leicht verwaschen
vec3 wg_groundTex(vec2 xz, float scale, float which)
{
    vec2 o1 = xz * scale;
    vec2 o2 = vec2(xz.x * 0.8 - xz.y * 0.6, xz.x * 0.6 + xz.y * 0.8) * scale * 0.31 + vec2(0.37, 0.71);
    vec3 a, b;
    if (which > 0.5)
    {
        a = texture2DBias(s_mountainTex, o1, 0.8).rgb;
        b = texture2DBias(s_mountainTex, o2, 0.8).rgb;
    }
    else
    {
        a = texture2DBias(s_grassTex, o1, 0.8).rgb;
        b = texture2DBias(s_grassTex, o2, 0.8).rgb;
    }
    vec3  c = mix(a, b, 0.4);
    float l = dot(c, vec3(0.299, 0.587, 0.114));
    return mix(c, vec3_splat(l), 0.12);
}
