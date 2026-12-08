$input a_position, a_color0, a_texcoord0
$output v_color0, v_info

// Oberfläche (Karten, Markierungen): Bildschirmkoordinaten in Pixeln
#include <bgfx_shader.sh>

void main()
{
    v_color0    = a_color0;
    v_info      = a_texcoord0;   // Texturkoordinate
    gl_Position = mul(u_viewProj, vec4(a_position, 1.0));
}
