$input a_position, a_texcoord0
$output v_info, v_worldPos

// Wolkenschicht: flaches Gitter, wird mit der Kamera mitgeführt (u_model),
// das Muster hängt aber an der Welt (v_worldPos) → Wolken ziehen nur mit dem Wind
#include <bgfx_shader.sh>

void main()
{
    vec4 wp     = mul(u_model[0], vec4(a_position, 1.0));
    v_worldPos  = wp.xyz;
    v_info      = a_texcoord0;
    gl_Position = mul(u_viewProj, wp);
}
