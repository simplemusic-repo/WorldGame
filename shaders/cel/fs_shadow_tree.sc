$input v_normal, v_color0, v_info, v_worldPos, v_flow

// Schattenkarte für Bäume: nur Tiefe, mit derselben Überblendung
#include <bgfx_shader.sh>

void main()
{
    float h = fract(sin(dot(floor(v_worldPos * 3.0), vec3(12.9898, 78.233, 37.719))) * 43758.5453);
    if (h > v_flow.x) discard;
    gl_FragColor = vec4(0.0, 0.0, 0.0, 1.0);
}
