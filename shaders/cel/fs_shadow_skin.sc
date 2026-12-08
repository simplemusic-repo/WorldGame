$input v_normal, v_info, v_worldPos

// Schattenkarte: nur die Tiefe zählt (Eingänge passend zu vs_skin)
#include <bgfx_shader.sh>

void main()
{
    gl_FragColor = vec4(0.0, 0.0, 0.0, 1.0);
}
