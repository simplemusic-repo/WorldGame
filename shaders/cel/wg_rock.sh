// ─────────────────────────────────────────────────────────────
//  Felstextur (gemalt), dreiseitig projiziert → nirgends gestreckt.
//  Zwei Maßstäbe übereinander, damit sich nichts sichtbar wiederholt;
//  leicht unscharf (gröbere Mipmap) für den verwaschenen BotW-Look.
// ─────────────────────────────────────────────────────────────

SAMPLER2D(s_rockTex, 1);

vec3 wg_rockSample(vec2 uv)
{
    // Steinkachel aus dem Tileset (bläulich) → auf neutrales Grau geeicht
    return texture2DBias(s_rockTex, uv, 1.2).rgb * vec3(0.84, 0.75, 0.66);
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

// von oben projiziert; gegen sichtbare Wiederholung:
//  - drei Lagen mit eigenem Maßstab, Drehung und Streckung, weich nach
//    großflächigem Rauschen gemischt (Höhenmischung → keine Matsch-Überblendung)
//  - Koordinaten leicht verbogen (hier und da gestreckt)
//  - stellenweise blendet die Textur ganz aus (nur gemalte Grundfarbe)
vec3 wg_groundSample(vec2 uv, float which)
{
    // gemalte Kacheln (Tileset): auf die bisherige Grundfarbe geeicht, damit die
    // Färbung nach Vegetation/Gestein gleich bleibt – nur das Muster ist neu
    if (which > 0.5) return texture2DBias(s_mountainTex, uv, 1.0).rgb * vec3(0.626, 0.712, 0.868);
    return texture2DBias(s_grassTex, uv, 1.0).rgb * vec3(0.857, 0.642, 0.813);
}
vec2 wg_rot(vec2 v, float a) { float c = cos(a), s = sin(a); return vec2(v.x * c - v.y * s, v.x * s + v.y * c); }
vec3 wg_groundTex(vec2 xz, float scale, float which)
{
    // sanft verbiegen (bis ~4 m), großräumig
    vec2 warp = vec2(wg_noise(xz * 0.013 + vec2(which * 7.0, 1.0)), wg_noise(xz * 0.013 + vec2(17.0, which * 3.0))) - 0.5;
    vec2 p = xz + warp * 8.0;
    vec3 a = wg_groundSample(wg_rot(p, 0.0) * vec2(1.0, 0.85) * scale, which);
    vec3 b = wg_groundSample(wg_rot(p, 0.83) * vec2(1.35, 0.9) * scale * 0.63 + vec2(0.37, 0.71), which);
    vec3 c = wg_groundSample(wg_rot(p, 2.17) * vec2(0.8, 1.2) * scale * 1.45 + vec2(0.61, 0.13), which);
    // Gewichte aus großflächigem Rauschen, verstärkt nach Helligkeit (Höhenmischung)
    float m1 = wg_noise(xz * 0.0061 + vec2(3.0, 11.0 + which));
    float m2 = wg_noise(xz * 0.0043 + vec2(23.0 + which, 5.0));
    vec3  w  = vec3(m1, 1.0 - m1, m2) * 1.6;
    w += vec3(dot(a, vec3(0.333)), dot(b, vec3(0.333)), dot(c, vec3(0.333))) * 0.6;
    w  = pow(max(w, vec3_splat(0.0)), vec3_splat(6.0));
    vec3  col = (a * w.x + b * w.y + c * w.z) / (w.x + w.y + w.z + 1e-4);
    // mancherorts ausblenden: nur die mittlere Farbe der Textur
    vec3  avg  = which > 0.5 ? vec3(0.52, 0.48, 0.42) : vec3(0.42, 0.47, 0.23);
    float fade = smoothstep(0.58, 0.82, wg_noise(xz * 0.0035 + vec2(41.0, 9.0 + which))) * 0.85;
    col = mix(col, avg * (0.92 + 0.16 * wg_noise(xz * 0.05)), fade);
    float l = dot(col, vec3(0.299, 0.587, 0.114));
    return mix(col, vec3_splat(l), 0.12);
}

// ── Farbkarte für Berge (km-Maßstab, nahtlos): r = dunkel, g = Farbton, b = Nässe ──
SAMPLER2D(s_macroTex, 7);
vec3 wg_macro(vec2 xz)
{
    vec3 a = texture2D(s_macroTex, xz / 2600.0).rgb;
    vec3 b = texture2D(s_macroTex, vec2(xz.x * 0.8 + xz.y * 0.6, -xz.x * 0.6 + xz.y * 0.8) / 730.0 + vec2(0.31, 0.67)).rgb;
    return mix(a, b, 0.4);
}
// Fels/Geröll umfärben: hellgrau … dunkelgrau/fast schwarz, warm oder kühl
vec3 wg_macroTint(vec3 c, vec3 m, float amount)
{
    float l    = dot(c, vec3(0.299, 0.587, 0.114));
    vec3  grey = vec3_splat(l);
    float dk   = smoothstep(0.15, 0.95, m.r);
    vec3  t    = mix(grey * 1.05, grey * vec3(0.30, 0.31, 0.34), dk);    // dunkles Gestein
    t *= mix(vec3(1.07, 1.0, 0.90), vec3(0.90, 0.97, 1.08), m.g);         // warm ↔ kühl
    return mix(c, t, amount);
}
// Relief aus einem Helligkeitswert (gemalte Höhen) → Normale beulen
// (Flächengradient über Bildschirmableitungen, für jede Projektion gültig)
vec3 wg_bump(vec3 n, vec3 wp, float hgt, float amount)
{
    vec3  dpx = dFdx(wp);
    vec3  dpy = dFdy(wp);
    float hx  = dFdx(hgt);
    float hy  = dFdy(hgt);
    vec3  r1  = cross(dpy, n);
    vec3  r2  = cross(n, dpx);
    float det = dot(dpx, r1);
    vec3  g   = sign(det) * (hx * r1 + hy * r2);
    return normalize(abs(det) * n - g * amount);
}

// ── Geröll an Berghängen (von oben projiziert, zwei Lagen gegen Wiederholung) ──
SAMPLER2D(s_screeTex, 8);
vec3 wg_screeTex(vec2 xz, float scale)
{
    vec3 a = texture2DBias(s_screeTex, xz * scale, 1.8).rgb;
    vec3 b = texture2DBias(s_screeTex, vec2(xz.x * 0.6 - xz.y * 0.8, xz.x * 0.8 + xz.y * 0.6) * scale * 0.71 + vec2(0.43, 0.19), 1.8).rgb;
    float m = smoothstep(0.35, 0.65, wg_noise(xz * 0.021 + vec2(5.0, 2.0)));
    vec3 c = mix(a, b, m);
    float l = dot(c, vec3(0.299, 0.587, 0.114));
    return mix(c, vec3_splat(l), 0.15);
}

// ── Felsplatten und feiner Kies (von oben projiziert, zwei Lagen) ──
SAMPLER2D(s_slabTex, 9);
SAMPLER2D(s_gravelTex, 10);
vec3 wg_top2(vec2 xz, float scale, float which)
{
    vec2 o1 = xz * scale;
    vec2 o2 = vec2(xz.x * 0.8 + xz.y * 0.6, -xz.x * 0.6 + xz.y * 0.8) * scale * 0.67 + vec2(0.29, 0.53);
    float m = smoothstep(0.35, 0.65, wg_noise(xz * 0.017 + vec2(which * 9.0, 3.0)));
    vec3 a, b;
    // Kacheln aus dem Tileset, auf Steingrau geeicht (Moos/Gras-Fugen bleiben leicht sichtbar)
    if (which > 0.5) { a = texture2DBias(s_gravelTex, o1, 1.0).rgb; b = texture2DBias(s_gravelTex, o2, 1.0).rgb; a *= vec3(0.73, 0.68, 0.98); b *= vec3(0.73, 0.68, 0.98); }
    else             { a = texture2DBias(s_slabTex,   o1, 1.0).rgb; b = texture2DBias(s_slabTex,   o2, 1.0).rgb; a *= vec3(0.80, 0.78, 0.90); b *= vec3(0.80, 0.78, 0.90); }
    vec3 c = mix(a, b, m);
    float l = dot(c, vec3(0.299, 0.587, 0.114));
    return mix(c, vec3_splat(l), 0.15);
}
