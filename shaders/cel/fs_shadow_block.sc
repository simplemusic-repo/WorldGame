$input v_normal, v_color0, v_info, v_worldPos, v_flow
// Schattenkarte: nur die Tiefe zählt
#include <bgfx_shader.sh>
void main() { gl_FragColor = vec4(0.0, 0.0, 0.0, 1.0); }
