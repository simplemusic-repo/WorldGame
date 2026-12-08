$input a_position, a_normal, a_color0, a_texcoord0, a_texcoord2
$output v_normal, v_color0, v_info, v_worldPos, v_flow

// Gelände-Vertex-Shader: Positionen liegen schon in lokalen Weltkoordinaten
#include <bgfx_shader.sh>

void main()
{
    vec4 wp     = mul(u_model[0], vec4(a_position, 1.0));
    v_worldPos  = wp.xyz;
    v_normal    = a_normal;
    v_color0    = a_color0;     // rgb = Klimafarbe, a = Wasser
    v_info      = a_texcoord0;  // x = Höhe (m), y = Breitengrad
    v_flow      = a_texcoord2;  // x = Waldboden, y = Nadelanteil
    gl_Position = mul(u_viewProj, wp);
}
