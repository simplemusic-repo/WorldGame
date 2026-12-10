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

// fbm mit Detailstufe: fine = 1 alle vier Oktaven, 0 nur die zwei groben (Rest als Mittelwert).
// Fern sieht man die feinen Oktaven nicht – spart die Hälfte der Rechnung, ohne Sprung.
float wg_fbmD(vec2 p, float fine)
{
    float v = 0.5 * wg_noise(p);
    p = vec2(p.x * 1.6 + p.y * 1.2, -p.x * 1.2 + p.y * 1.6) + vec2(5.3, 1.7);
    v += 0.25 * wg_noise(p);
    float e = 0.094;
    if (fine > 0.001)
    {
        p = vec2(p.x * 1.6 + p.y * 1.2, -p.x * 1.2 + p.y * 1.6) + vec2(5.3, 1.7);
        float f2 = 0.125 * wg_noise(p);
        p = vec2(p.x * 1.6 + p.y * 1.2, -p.x * 1.2 + p.y * 1.6) + vec2(5.3, 1.7);
        f2 += 0.0625 * wg_noise(p);
        e = mix(0.094, f2, fine);
    }
    return v + e;
}
// feines fbm (Muster im Meterbereich): fern ganz weglassen (Mittelwert)
float wg_fbmN(vec2 p, float w)
{
    return w > 0.001 ? mix(0.47, wg_fbm(p), w) : 0.47;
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
    // Genshin-Look: klare, kräftige Farben, Schwarz leicht angehoben (nie hart)
    float l = dot(c, vec3(0.299, 0.587, 0.114));
    c = mix(vec3_splat(l), c, 1.0 + 0.03 * amount);   // kontrollierte Sättigung, kein Neon
    return max(c, vec3_splat(0.0)) * 0.96 + vec3(0.025, 0.028, 0.035);
}

// Licht im Anime-Stil: Sonnenseite hell und warm, Schattenseite kühl bläulich
// (nie grau oder schwarz); f = 0 Schatten … 1 volle Sonne
vec3 wg_shade(vec3 col, float f, float ny, vec4 lc)
{
    // Halbkugel-Licht: von oben Himmel (bläulich), von unten Boden (grünlich warm)
    vec3 sky    = vec3_splat(lc.a) * mix(vec3(0.26, 0.28, 0.24), vec3(0.38, 0.41, 0.46), ny * 0.5 + 0.5);
    // Schatten tiefer als früher (wie im Vorbild: kräftiger Licht/Schatten-Kontrast)
    vec3 dark   = lc.rgb * 0.40 * vec3(0.80, 0.88, 1.10) + sky * vec3(0.74, 0.86, 1.08);
    vec3 bright = lc.rgb * 1.10 + sky;
    return col * mix(dark, bright, f);
}

// ── BotW-Toon (Prinzip des freien Godot-BotW-Shaders von NekotoArts, CC0) ──
// scharfe Kante zwischen Licht und Schatten, Schatten mit eigener kühler Farbe
// (nicht nur dunkler), im Licht ein leichter Verlauf, dazu ein heller Saum an der
// Silhouette, der auf der Lichtseite leuchtet.
// edge = Breite der Licht/Schatten-Kante (klein = scharf), rimAmt = Stärke des Saums
// shadowLvl: wie viel Sonnenlicht im Schatten bleibt (Figuren heller, damit sie lesbar bleiben)
vec3 wg_toonS(vec3 albedo, vec3 n, vec3 V, vec3 L, float sh, vec4 lc, float edge, float rimAmt, float shadowLvl)
{
    float ndl  = dot(n, L);
    float lit  = smoothstep(0.0, edge, ndl) * sh;
    vec3  sky  = vec3_splat(lc.a) * mix(vec3(0.26, 0.28, 0.24), vec3(0.38, 0.41, 0.46), n.y * 0.5 + 0.5);
    vec3  shadowC = lc.rgb * shadowLvl * vec3(0.80, 0.88, 1.04) + sky * vec3(0.84, 0.93, 1.06);   // kühl, aber nicht marineblau
    vec3  lightC  = lc.rgb * (0.96 + 0.18 * smoothstep(0.15, 1.0, ndl)) + sky;
    vec3  c = albedo * mix(shadowC, lightC, lit);
    float fres = 1.0 - clamp(dot(n, V), 0.0, 1.0);
    float rim  = smoothstep(0.68, 0.80, fres) * rimAmt;
    c += albedo * lc.rgb * rim * (0.2 + 0.8 * lit);
    return c;
}
vec3 wg_toon(vec3 albedo, vec3 n, vec3 V, vec3 L, float sh, vec4 lc, float edge, float rimAmt)
{
    return wg_toonS(albedo, n, V, L, sh, lc, edge, rimAmt, 0.36);
}

// Luftperspektive: mit der Entfernung heller und bläulicher (vor dem Dunst)
vec3 wg_aerial(vec3 c, float dist, vec3 fogC)
{
    // Luftperspektive (wie in WoW): mit der Entfernung heller, bläulicher, flauer – ferne Berge werden Silhouetten
    float a = smoothstep(150.0, 3500.0, dist) * 0.42 + smoothstep(3500.0, 14000.0, dist) * 0.30;
    vec3  haze = fogC * vec3(0.86, 0.95, 1.10) + vec3(0.02, 0.03, 0.05);
    float l = dot(c, vec3(0.299, 0.587, 0.114));
    c = mix(c, vec3_splat(l), smoothstep(200.0, 6000.0, dist) * 0.45);   // Ferne: weniger Sättigung und Kontrast
    return mix(c, haze, a);
}

// ── Schatten (Schattenkarte um die Figur) ───────────────────
SAMPLER2DSHADOW(s_shadowMap, 4);
uniform mat4 u_shadowMtx;
uniform vec4 u_shadowParams;   // x = Stärke 0..1, y = Texelgröße, zw = Mitte (x,z) des Schattenbereichs
uniform vec4 u_shadowRange;    // x = Radius, ab dem ausgeblendet wird, y = Radius ganz aus, z = Filter (0 einfach, 1 gut, 2 sehr gut)

float wg_shadow(vec3 wp)
{
    if (u_shadowParams.x <= 0.0) return 1.0;
    vec4 sc = mul(u_shadowMtx, vec4(wp, 1.0));
    vec3 c  = sc.xyz / sc.w;
    if (c.x <= 0.0 || c.x >= 1.0 || c.y <= 0.0 || c.y >= 1.0 || c.z >= 1.0) return 1.0;
    // erst prüfen, ob hier überhaupt Schatten liegt (fern/Rand: keine Proben)
    float d    = length(wp.xz - u_shadowParams.zw);
    float fade = 1.0 - smoothstep(u_shadowRange.x, u_shadowRange.y, d);
    // auch zum Rand der Schattenkarte weich auslaufen (sonst gerade Kanten bei tiefer Sonne)
    float edge = min(min(c.x, 1.0 - c.x), min(c.y, 1.0 - c.y));
    fade *= smoothstep(0.0, 0.15, edge);
    if (fade <= 0.001) return 1.0;
    float t = u_shadowParams.y;
    float z = c.z - 0.00025;   // ~10 cm: Schatten beginnt direkt an den Füßen
    float s = 0.0;
    if (u_shadowRange.z < 0.5)        // einfach: eine Probe (Hardware filtert die Kante)
        s = shadow2D(s_shadowMap, vec3(c.xy, z));
    else if (u_shadowRange.z < 1.5)   // gut: 2×2 Proben (je Probe filtert die Hardware 2×2) – weich und günstig
    {
        s  = shadow2D(s_shadowMap, vec3(c.xy + vec2(-0.75, -0.75) * t, z));
        s += shadow2D(s_shadowMap, vec3(c.xy + vec2( 0.75, -0.75) * t, z));
        s += shadow2D(s_shadowMap, vec3(c.xy + vec2(-0.75,  0.75) * t, z));
        s += shadow2D(s_shadowMap, vec3(c.xy + vec2( 0.75,  0.75) * t, z));
        s *= 0.25;
    }
    else                              // sehr gut: 3×3 Proben im festen Raster → sehr weich, ohne Körnung
    {
        for (int y = -1; y <= 1; y++)
            for (int x = -1; x <= 1; x++)
                s += shadow2D(s_shadowMap, vec3(c.xy + vec2(float(x), float(y)) * t * 1.6, z));
        s /= 9.0;
    }
    return mix(1.0, s, u_shadowParams.x * fade);
}

// Große kahle Stellen in Wiesen (gleiche Formel wie meadowBareAt in DetailPatch.cpp,
// damit dort auch kein Gras wächst): 0 = Wiese … 1 = kahl
float wg_meadowBare(vec2 xz)
{
    float n = wg_noise(xz / 85.0) * 0.65 + wg_noise(xz / 29.0 + vec2(7.0, -3.0)) * 0.35;
    return smoothstep(0.68, 0.80, n);   // seltener: Erde vor allem an Wegen und Hängen
}
// Trampelpfade: gewundene Erdwege durch Wiesen (gleiche Formel wie pathAt()
// im Spielcode, dort wächst dann kein Gras): 0 = Wiese … 1 = Wegmitte
float wg_path(vec2 xz)
{
    float region = smoothstep(0.50, 0.62, wg_noise(xz / 1100.0 + vec2(3.0, -8.0)));
    if (region <= 0.0) return 0.0;
    vec2  w = xz + vec2(wg_noise(xz / 140.0), wg_noise(xz / 140.0 + vec2(7.0, 2.0))) * 70.0;
    float n = wg_noise(w / 320.0 + vec2(11.0, 4.0));
    float d = abs(n - 0.5);
    float wid = 0.0045 + 0.0025 * wg_noise(xz / 60.0);   // Breite wechselt (~1,5–3 m)
    return (1.0 - smoothstep(wid * 0.45, wid, d)) * region;
}
// Grasinseln im Wald (0 … 1); gleiche Formel wie forestGrassAt() im Spielcode
float wg_forestGrass(vec2 xz)
{
    return smoothstep(0.62, 0.76, wg_noise(xz / 38.0 + vec2(5.0, -11.0)) * 0.7 + wg_noise(xz / 11.0 + vec2(-2.0, 4.0)) * 0.3);
}
// Gestein schimmert ganz leicht durch (0 … 1)
float wg_rockPeek(vec2 xz)
{
    return smoothstep(0.70, 0.88, wg_noise(xz / 47.0 + vec2(-13.0, 21.0)) * 0.7 + wg_noise(xz / 13.0 + vec2(3.0, 9.0)) * 0.3);
}
