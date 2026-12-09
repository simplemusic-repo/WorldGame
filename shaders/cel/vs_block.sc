$input a_position, a_color0, a_texcoord3
$output v_normal, v_color0, v_info, v_worldPos, v_flow

// ─────────────────────────────────────────────────────────────
//  Blockwelt: Ecken in Weltkoordinaten
//  a_color0     = Biomfarbe (rgb, ×2) + Umgebungsverdeckung (a)
//  a_texcoord3  = Texturebene, Seite (0 +x, 1 −x, 2 +y, 3 −y, 4 +z, 5 −z),
//                 Eigenschaften, Konturkanten (4 Bit) + Blockgröße (log2, ×16)
// ─────────────────────────────────────────────────────────────

#include <bgfx_shader.sh>

uniform vec4 u_time;

void main()
{
    vec4  t3   = floor(a_texcoord3 * 255.0 + 0.5);   // Bytes (normiert übertragen)
    float face = t3.y;
    vec3 n = face < 0.5 ? vec3(1.0, 0.0, 0.0) : face < 1.5 ? vec3(-1.0, 0.0, 0.0)
           : face < 2.5 ? vec3(0.0, 1.0, 0.0) : face < 3.5 ? vec3(0.0, -1.0, 0.0)
           : face < 4.5 ? vec3(0.0, 0.0, 1.0) : vec3(0.0, 0.0, -1.0);
    vec3 pos = a_position;
    // Laub und Nadeln wiegen sanft im Wind (gleiche Bewegung für gemeinsame Ecken → keine Spalten)
    float lf = mod(floor(t3.z / 2.0), 2.0);
    if (lf > 0.5)
    {
        float needle = step(23.5, t3.x);   // Nadelebene (LNeedles) bewegt sich weniger
        float k  = mix(1.0, 0.55, needle);
        float ph = dot(pos.xz, vec2(0.37, 0.29)) + pos.y * 0.21;
        float tt = u_time.x;
        pos += (vec3(sin(tt * 1.7 + ph), 0.0, cos(tt * 1.3 + ph * 1.3)) * 0.05
              + vec3(0.0, sin(tt * 2.3 + ph * 2.0) * 0.02, 0.0)) * k;
    }
    v_worldPos  = pos;
    v_normal    = n;
    v_color0    = a_color0;
    v_info      = vec2(t3.x, t3.z);
    v_flow      = vec2(t3.w, face);
    gl_Position = mul(u_viewProj, vec4(pos, 1.0));
}
