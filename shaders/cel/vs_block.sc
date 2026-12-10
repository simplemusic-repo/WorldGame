$input a_position, a_color0, a_texcoord3
$output v_normal, v_color0, v_info, v_worldPos, v_flow

// ─────────────────────────────────────────────────────────────
//  Blockwelt: Ecken in Weltkoordinaten
//  a_color0     = Biomfarbe (rgb, ×2) + Umgebungsverdeckung (a)
//  a_texcoord3  = Texturebene, Seite (0 +x, 1 −x, 2 +y, 3 −y, 4 +z, 5 −z),
//                 Eigenschaften, Konturkanten (4 Bit) + Blockgröße (log2, ×16)
// ─────────────────────────────────────────────────────────────

#include <bgfx_shader.sh>

void main()
{
    vec4  t3   = floor(a_texcoord3 * 255.0 + 0.5);   // Bytes (normiert übertragen)
    float face = t3.y;
    vec3 n = face < 0.5 ? vec3(1.0, 0.0, 0.0) : face < 1.5 ? vec3(-1.0, 0.0, 0.0)
           : face < 2.5 ? vec3(0.0, 1.0, 0.0) : face < 3.5 ? vec3(0.0, -1.0, 0.0)
           : face < 4.5 ? vec3(0.0, 0.0, 1.0) : vec3(0.0, 0.0, -1.0);
    vec3 pos = a_position;
    // (Laub wiegt im Fragment-Shader: nur die Blätter in der Fläche bewegen sich, Kanten bleiben fest)
    v_worldPos  = pos;
    v_normal    = n;
    // a: Umgebungsverdeckung (Bit 0–1) und Himmelslicht (Bit 2–7)
    float aB    = floor(a_color0.a * 255.0 + 0.5);
    float aoL   = mod(aB, 4.0);
    v_color0    = vec4(a_color0.rgb, aoL / 3.0);
    v_info      = vec2(t3.x, t3.z);
    v_flow      = vec2(t3.w, floor(aB / 4.0) / 63.0);   // y: Himmelslicht (Höhlen dunkel)
    gl_Position = mul(u_viewProj, vec4(pos, 1.0));
}
