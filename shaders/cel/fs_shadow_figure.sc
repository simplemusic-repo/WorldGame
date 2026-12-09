$input v_normal, v_worldPos, v_info
// Schattenkarte (Blockfigur): nur die Tiefe zählt; Hintergrund des Tilesets wirft keinen Schatten
#include <bgfx_shader.sh>
SAMPLER2D(s_skin, 0);
void main()
{
    vec3 col = texture2D(s_skin, v_info).rgb;
    if (length(col - vec3(0.957, 0.961, 0.929)) < 0.075) discard;
    gl_FragColor = vec4(0.0, 0.0, 0.0, 1.0);
}
