$input a_position, a_texcoord0, a_texcoord2
$output v_info, v_worldPos, v_flow

// Wasseroberfläche: a_texcoord0.x = Wassertiefe an dieser Stelle (m)
// a_texcoord2 = Fließrichtung × Tempo (m/s, Richtung Meer; 0 bei Seen/Meer)
#include <bgfx_shader.sh>

void main()
{
    v_worldPos  = a_position;
    v_info      = a_texcoord0;
    v_flow      = a_texcoord2;
    gl_Position = mul(u_viewProj, vec4(a_position, 1.0));
}
