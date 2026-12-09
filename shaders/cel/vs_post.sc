$input a_position, a_texcoord0
$output v_info

// ─────────────────────────────────────────────────────────────
//  Bild-Nachbearbeitung: ein Dreieck über den ganzen Bildschirm.
//  a_position ist schon in Bildschirm-Koordinaten (−1 … 1).
// ─────────────────────────────────────────────────────────────

#include <bgfx_shader.sh>

void main()
{
    v_info      = a_texcoord0;
    gl_Position = vec4(a_position.xy, 0.0, 1.0);
}
