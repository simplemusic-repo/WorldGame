$input a_position, a_normal, a_color0
$output v_normal, v_color0, v_worldPos

// Figuren-Vertex-Shader (u_model = Knochen × Position der Figur)
#include <bgfx_shader.sh>

void main()
{
    vec4 wp     = mul(u_model[0], vec4(a_position, 1.0));
    v_worldPos  = wp.xyz;
    v_normal    = mul(u_model[0], vec4(a_normal, 0.0)).xyz;
    v_color0    = a_color0;
    gl_Position = mul(u_viewProj, wp);
}
