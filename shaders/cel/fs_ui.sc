$input v_color0, v_info

#include <bgfx_shader.sh>

SAMPLER2D(s_tex, 0);

void main()
{
    gl_FragColor = texture2D(s_tex, v_info) * v_color0;
}
