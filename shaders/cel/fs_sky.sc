$input v_worldPos

// ─────────────────────────────────────────────────────────────
//  Himmel: Verlauf Horizont → Zenit, Sonne mit weichem Hof,
//  Mond mit Mondflecken, Sterne in der Nacht
// ─────────────────────────────────────────────────────────────

#include <bgfx_shader.sh>

uniform vec4 u_skyZenith;    // rgb = Himmel oben
uniform vec4 u_fogColor;     // rgb = Himmel am Horizont
uniform vec4 u_sunDir;       // xyz = Richtung zur Sonne, w = Sichtbarkeit
uniform vec4 u_moonDir;      // xyz = Richtung zum Mond, w = Sichtbarkeit
uniform vec4 u_skyParams;    // x = Sterne (0..1), y = Abendrot (0..1)

float hash13(vec3 p)
{
    p = fract(p * 0.1031);
    p += dot(p, p.zyx + 31.32);
    return fract((p.x + p.y) * p.z);
}

void main()
{
    vec3  d  = normalize(v_worldPos);
    float up = d.y;

    // Verlauf: am Horizont hell und dunstig, oben kräftig
    float t   = pow(clamp(up, 0.0, 1.0), 0.55);
    vec3  col = mix(u_fogColor.rgb, u_skyZenith.rgb, t);
    if (up < 0.0) col = u_fogColor.rgb;

    // Sonne: Scheibe + weicher Hof, Abendrot rund um die Sonne
    vec3  S    = normalize(u_sunDir.xyz);
    float cs   = dot(d, S);
    float disc = smoothstep(0.99935, 0.99965, cs);
    float halo = pow(max(cs, 0.0), 90.0) * 0.55 + pow(max(cs, 0.0), 8.0) * 0.18;
    vec3  sunC = mix(vec3(1.0, 0.97, 0.88), vec3(1.0, 0.62, 0.35), u_skyParams.y);
    col += (halo * sunC + disc * vec3(1.0, 0.98, 0.92) * 1.5) * u_sunDir.w;
    // Abendrot am Horizont in Richtung Sonne
    float glowH = (1.0 - smoothstep(0.0, 0.35, abs(up))) * pow(max(dot(normalize(vec3(d.x, 0.0, d.z) + 1e-4), normalize(vec3(S.x, 0.0, S.z) + 1e-4)), 0.0), 3.0);
    col = mix(col, vec3(1.0, 0.58, 0.38), glowH * u_skyParams.y * 0.55);

    // Sterne (nachts), leicht funkelnd
    if (u_skyParams.x > 0.0 && up > 0.0)
    {
        vec3  g  = floor(d * 380.0);
        float h  = hash13(g);
        float st = step(0.9975, h) * smoothstep(0.0, 0.25, up);
        col += st * u_skyParams.x * (0.55 + 0.45 * hash13(g + 7.0)) * vec3(0.9, 0.95, 1.0);
    }

    // Mond: Scheibe mit sanften Flecken und Hof
    vec3  M  = normalize(u_moonDir.xyz);
    float cm = dot(d, M);
    float md = smoothstep(0.99955, 0.99975, cm);
    if (md > 0.0)
    {
        vec3  side = normalize(cross(M, vec3(0.0, 1.0, 0.0)) + 1e-4);
        vec3  upv  = cross(side, M);
        vec2  uv   = vec2(dot(d - M * cm, side), dot(d - M * cm, upv)) * 45.0;
        float spots = hash13(floor(vec3(uv * 3.0, 1.0))) * 0.15 + 0.85;
        col = mix(col, vec3(0.93, 0.94, 0.98) * spots, md * u_moonDir.w);
    }
    col += pow(max(cm, 0.0), 300.0) * 0.25 * u_moonDir.w * vec3(0.8, 0.85, 1.0);

    gl_FragColor = vec4(col, 1.0);
}
