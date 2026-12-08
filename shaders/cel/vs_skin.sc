$input a_position, a_normal, a_texcoord0, a_indices, a_weight
$output v_normal, v_info, v_worldPos

// ─────────────────────────────────────────────────────────────
//  Figur mit Skelett: jede Ecke folgt bis zu 4 Knochen.
//  u_model[i] = Welt × Knochen i (wird jedes Bild neu gesetzt)
// ─────────────────────────────────────────────────────────────

// Platz für alle Knochen (bgfx sieht sonst nur einen vor → Metal liest Unsinn)
#define BGFX_CONFIG_MAX_BONES 16
#include <bgfx_shader.sh>

void main()
{
    // Knochen-Nummern kommen normiert (Nummer / 255) – zurückrechnen
    ivec4 bi = ivec4(a_indices * 255.0 + 0.5);
    mat4 m = a_weight.x * u_model[bi.x]
           + a_weight.y * u_model[bi.y]
           + a_weight.z * u_model[bi.z]
           + a_weight.w * u_model[bi.w];
    vec4 wp = mul(m, vec4(a_position, 1.0));
    v_worldPos  = wp.xyz;
    v_normal    = normalize(mul(m, vec4(a_normal, 0.0)).xyz);
    v_info      = a_texcoord0;
    gl_Position = mul(u_viewProj, wp);
}
