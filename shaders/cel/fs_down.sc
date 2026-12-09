$input v_info

// Nachbearbeitung: Bild verkleinern (4 Abtastungen, weich) – Grundlage für Glanz und Tiefenwirkung
#include <bgfx_shader.sh>

SAMPLER2D(s_scene, 0);
uniform vec4 u_post;   // xy = Größe eines Quell-Pixels (uv)

void main()
{
    vec2 o = u_post.xy * 0.75;
    vec3 c = texture2D(s_scene, v_info + vec2(-o.x, -o.y)).rgb + texture2D(s_scene, v_info + vec2(o.x, -o.y)).rgb
           + texture2D(s_scene, v_info + vec2(-o.x,  o.y)).rgb + texture2D(s_scene, v_info + vec2(o.x,  o.y)).rgb;
    gl_FragColor = vec4(c * 0.25, 1.0);
}
