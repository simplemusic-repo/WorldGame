$input a_position, a_normal, a_color0, a_texcoord1
$output v_normal, v_color0, v_info, v_worldPos

// ─────────────────────────────────────────────────────────────
//  Steine: wie Figuren beleuchtet (fs_char), aber in der Ferne
//  schrumpfen sie sanft zu ihrem Mittelpunkt → kein Aufploppen.
//  a_texcoord1 = Mittelpunkt des Steins
// ─────────────────────────────────────────────────────────────

#include <bgfx_shader.sh>

uniform vec4 u_player;      // xyz = Figur
uniform vec4 u_rockFade;    // x = Beginn, y = Ende des Ausblendens (m)

void main()
{
    vec3  c  = a_texcoord1;
    float d  = length(c.xz - u_player.xz);
    float s  = 1.0 - smoothstep(u_rockFade.x, u_rockFade.y, d);
    vec3  wp = c + (a_position - c) * s;

    v_worldPos  = wp;
    v_normal    = a_normal;
    v_color0    = a_color0;
    v_info      = vec2(a_position.y - c.y, a_color0.a);   // Höhe über dem Fuß, Moos ja/nein
    gl_Position = mul(u_viewProj, vec4(wp, 1.0));
}
