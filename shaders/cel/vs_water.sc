$input a_position, a_texcoord0, a_texcoord2
$output v_info, v_worldPos, v_flow

// Wasseroberfläche: a_texcoord0.x = Wassertiefe an dieser Stelle (m)
// a_texcoord2 = Fließrichtung × Tempo (m/s, Richtung Meer; 0 bei Seen/Meer)
#include <bgfx_shader.sh>

uniform vec4 u_time;

void main()
{
    // Dünung am Ufer: das Wasser schwappt sanft vor und zurück
    // (Höhe hebt/senkt sich nur im Flachen → Uferlinie wandert mit)
    vec3  pos   = a_position;
    float shore = 1.0 - smoothstep(0.3, 3.0, a_texcoord0.x);
    float tt    = u_time.x;
    float sw    = sin(dot(pos.xz, vec2(0.021, 0.017)) - tt * 0.9) * 0.6
                + sin(dot(pos.xz, vec2(-0.013, 0.027)) - tt * 0.63 + 1.7) * 0.4;
    pos.y += sw * 0.10 * shore;
    v_worldPos  = pos;
    v_info      = a_texcoord0;
    v_flow      = a_texcoord2;
    gl_Position = mul(u_viewProj, vec4(pos, 1.0));
}
