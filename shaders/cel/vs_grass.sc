$input a_position, a_normal, a_color0, a_texcoord0
$output v_normal, v_color0, v_info, v_worldPos

// ─────────────────────────────────────────────────────────────
//  Gras-Vertex-Shader
//  a_position  = Fußpunkt des Halms (gleich für alle seine Punkte)
//  a_normal    = Versatz dieses Punkts vom Fußpunkt (m)
//  a_texcoord0 = x: 0 Fuß … 1 Spitze, y: Zufallswert je Halm
//  Wind biegt die Spitze stärker als den Fuß; Böen wandern über die Wiese.
//  In der Ferne werden die Halme eingezogen (kein hartes Aufploppen).
// ─────────────────────────────────────────────────────────────

#include <bgfx_shader.sh>

uniform vec4 u_time;        // x = Sekunden
uniform vec4 u_camPos;
uniform vec4 u_grassFade;   // x = Beginn, y = Ende des Einziehens (m)

void main()
{
    vec3  base = a_position;
    float tip  = a_texcoord0.x;
    float seed = a_texcoord0.y;

    float d      = length(base.xz - u_camPos.xz);
    float shrink = 1.0 - smoothstep(u_grassFade.x, u_grassFade.y, d);

    float t     = u_time.x;
    float gust  = sin(t * 0.55 + base.x * 0.045 + base.z * 0.035) * 0.5 + 0.5;
    float phase = t * 1.9 + base.x * 0.31 + base.z * 0.23 + seed * 6.2831;
    vec2  wind  = vec2(sin(phase), cos(phase * 0.83) * 0.4) * (0.05 + 0.20 * gust);

    vec3 wp = base + a_normal * shrink;
    wp.xz  += wind * tip * tip * shrink;

    v_worldPos  = wp;
    v_normal    = vec3(0.0, 1.0, 0.0);
    v_color0    = a_color0;
    v_info      = a_texcoord0;
    gl_Position = mul(u_viewProj, vec4(wp, 1.0));
}
