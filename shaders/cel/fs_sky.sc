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
uniform vec4 u_skyParams;    // x = Sterne (0..1), y = Abendrot (0..1), z = Sternzeit (rad)
uniform vec4 u_skyPole;
uniform vec4 u_lightColor;  // Licht für die Wolken (rgb Sonne/Mond, a = Umgebung)
uniform vec4 u_camPos;
uniform vec4 u_time;
#include "wg_clouds.sh"

SAMPLER2D(s_moonTex, 0);     // Mondfoto (Norden oben)
SAMPLER2D(s_starTex, 1);     // echter Sternenhimmel (Rektaszension × Deklination)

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

    // Sterne: echte Himmelskarte, gedreht wie der Himmel am Ort des Spielers
    if (u_skyParams.x > 0.0 && up > -0.05)
    {
        vec3  P    = normalize(u_skyPole.xyz);
        float sinD = clamp(dot(d, P), -1.0, 1.0);                     // Deklination
        vec3  eastV = normalize(cross(P, vec3(0.0, 1.0, 0.0)) + vec3(1e-5, 0.0, 0.0));
        vec3  meri  = normalize(cross(eastV, P));                     // Richtung Süd-Meridian auf dem Äquator
        float H     = atan2(-dot(d, eastV), dot(d, meri));            // Stundenwinkel
        float ra    = u_skyParams.z - H;                               // Rektaszension = Sternzeit − H
        vec2  suv   = vec2(fract(ra / 6.2831853), acos(sinD) / 3.1415927);
        vec3  st    = texture2D(s_starTex, suv).rgb;
        float tw    = 0.85 + 0.15 * sin(u_skyParams.w * 3.0 + suv.x * 900.0 + suv.y * 700.0);   // leises Funkeln
        col += st * u_skyParams.x * tw * 1.4 * smoothstep(-0.05, 0.15, up);
    }

    // Mond: Foto, Norden zeigt zum Himmelsnordpol → dreht sich je nach Ort
    vec3  M   = normalize(u_moonDir.xyz);
    float cm  = dot(d, M);
    const float moonR = 0.028;                                         // Winkelradius (rad)
    if (cm > cos(moonR * 1.05))
    {
        vec3  P2    = normalize(u_skyPole.xyz);
        vec3  upD   = normalize(P2 - M * dot(P2, M) + vec3(0.0, 1e-5, 0.0));
        vec3  right = cross(M, upD);
        vec3  off   = d - M * cm;
        vec2  luv   = vec2(dot(off, right), dot(off, upD)) / moonR;   // -1 … 1 auf der Scheibe
        float rr    = length(luv);
        float disc  = 1.0 - smoothstep(0.96, 1.0, rr);
        vec3  mc    = texture2DBias(s_moonTex, vec2(0.5 + 0.5 * luv.x, 0.5 - 0.5 * luv.y), 1.2).rgb;
        float ml    = dot(mc, vec3(0.299, 0.587, 0.114));
        mc = mix(mc, vec3_splat(ml), 0.35) * vec3(0.98, 1.0, 1.05) * 1.25 + 0.06;   // verwaschen, leicht kühl
        col = mix(col, mc, disc * u_moonDir.w);
    }
    col += pow(max(cm, 0.0), 600.0) * 0.35 * u_moonDir.w * vec3(0.8, 0.85, 1.0);   // Mondhof

    // Wolkenschicht (bis 60 km; von oben auf einem hohen Berg: Wolkenmeer unter einem)
    {
        vec4 cl = wg_cloudVolume(u_camPos.xyz, d, 60000.0, S, u_lightColor.rgb, u_lightColor.a);
        col = col * (1.0 - cl.a) + cl.rgb;
    }
    gl_FragColor = vec4(col, 1.0);
}
