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
    // Dünung auf offenem Wasser: lange, sanfte Wellen (gleiche Formel im Fragment-Shader für das Licht)
    float deep = smoothstep(0.4, 4.0, a_texcoord0.x);
    float s1 = sin(dot(pos.xz, vec2(0.110, 0.070)) - tt * 1.30);
    float s2 = sin(dot(pos.xz, vec2(-0.060, 0.130)) - tt * 1.05 + 2.0);
    float s3 = sin(dot(pos.xz, vec2(0.210, -0.170)) - tt * 1.90 + 4.0);
    pos.y += (s1 * 0.50 + s2 * 0.35 + s3 * 0.15) * 0.22 * deep;
    v_worldPos  = pos;
    v_info      = a_texcoord0;
    v_flow      = a_texcoord2;
    gl_Position = mul(u_viewProj, vec4(pos, 1.0));
}
