$input a_position, a_normal, a_texcoord0, a_indices, a_weight
$output v_normal, v_info, v_worldPos

// ─────────────────────────────────────────────────────────────
//  Figur mit Skelett: jede Ecke folgt bis zu 4 Knochen.
//  u_model[i] = Welt × Knochen i (wird jedes Bild neu gesetzt)
// ─────────────────────────────────────────────────────────────

#include <bgfx_shader.sh>

void main()
{
    mat4 m = a_weight.x * u_model[int(a_indices.x)]
           + a_weight.y * u_model[int(a_indices.y)]
           + a_weight.z * u_model[int(a_indices.z)]
           + a_weight.w * u_model[int(a_indices.w)];
    vec4 wp = mul(m, vec4(a_position, 1.0));
    v_worldPos  = wp.xyz;
    v_normal    = normalize(mul(m, vec4(a_normal, 0.0)).xyz);
    v_info      = a_texcoord0;
    gl_Position = mul(u_viewProj, wp);
}
