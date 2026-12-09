$input v_info

// Nachbearbeitung: weichzeichnen in eine Richtung (Gauß, 13 Abtastungen über lineare Filterung)
#include <bgfx_shader.sh>

SAMPLER2D(s_scene, 0);
uniform vec4 u_post;   // xy = Schrittweite (uv) in Blur-Richtung

void main()
{
    vec2 d = u_post.xy;
    vec3 c = texture2D(s_scene, v_info).rgb * 0.1964825501511404;
    c += (texture2D(s_scene, v_info + d * 1.411764705882353).rgb + texture2D(s_scene, v_info - d * 1.411764705882353).rgb) * 0.2969069646728344;
    c += (texture2D(s_scene, v_info + d * 3.2941176470588234).rgb + texture2D(s_scene, v_info - d * 3.2941176470588234).rgb) * 0.09447039785044732;
    c += (texture2D(s_scene, v_info + d * 5.176470588235294).rgb + texture2D(s_scene, v_info - d * 5.176470588235294).rgb) * 0.010381362401148057;
    gl_FragColor = vec4(c, 1.0);
}
