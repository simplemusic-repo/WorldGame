$input a_position, a_normal, a_color0, a_texcoord0
$output v_normal, v_color0, v_info, v_worldPos

// ─────────────────────────────────────────────────────────────
//  Gemalte Pflanzen (Blumen, Kräuter, Büschel) aus dem Tileset
//  a_position = Fußpunkt, a_normal = Versatz dieses Eckpunkts,
//  a_texcoord0 = Atlas-Koordinate. Oben schwingt die Pflanze sanft im
//  Wind, weicht der Figur aus und wächst in der Ferne weich weg.
// ─────────────────────────────────────────────────────────────

#include <bgfx_shader.sh>

uniform vec4 u_time;
uniform vec4 u_player;      // xyz = Figur
uniform vec4 u_wearRect;    // Trampelpfade: x0, z0, 1/Größe, an
SAMPLER2D(s_wearTex, 11);

void main()
{
    vec3  base = a_position;
    vec3  off  = a_normal;
    float tip  = clamp(off.y / 1.0, 0.0, 1.0);
    float d    = length(base.xz - u_player.xz);
    float grow = 1.0 - smoothstep(58.0, 68.0, d);     // in der Ferne weich einziehen
    off *= grow;
    if (u_wearRect.w > 0.5)   // auf Trampelpfaden wachsen keine Blumen
    {
        vec2 wuv = (base.xz - u_wearRect.xy) * u_wearRect.z;
        if (wuv.x > 0.0 && wuv.x < 1.0 && wuv.y > 0.0 && wuv.y < 1.0)
            off *= 1.0 - smoothstep(0.03, 0.3, texture2DLod(s_wearTex, wuv, 0.0).r);
    }

    float t    = u_time.x;
    float ph   = dot(base.xz, vec2(0.13, 0.09));
    float gust = 0.5 + 0.5 * sin(t * 0.7 + dot(base.xz, vec2(0.021, 0.017)));
    vec2  wind = vec2(0.8, 0.6) * (sin(t * 1.9 + ph) * 0.05 + 0.04 * gust) * tip;
    // der Figur ausweichen
    vec2  away = base.xz - u_player.xz;
    float near = 1.0 - smoothstep(0.3, 1.0, length(away));
    vec2  push = near * normalize(away + vec2(1e-4, 0.0)) * 0.25 * tip;

    vec3 wp = base + off + vec3(wind.x + push.x, 0.0, wind.y + push.y);
    v_worldPos = wp;
    v_normal   = vec3(0.0, 1.0, 0.0);
    v_color0   = a_color0;
    v_info     = a_texcoord0;
    gl_Position = mul(u_viewProj, vec4(wp, 1.0));
}
