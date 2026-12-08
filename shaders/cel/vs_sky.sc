$input a_position
$output v_worldPos

// Himmel: ein Dreieck über den ganzen Bildschirm; v_worldPos = Blickrichtung
#include <bgfx_shader.sh>

void main()
{
    vec4 far   = mul(u_invViewProj, vec4(a_position.xy, 1.0, 1.0));
    vec4 nearP = mul(u_invViewProj, vec4(a_position.xy, 0.0, 1.0));
    v_worldPos  = far.xyz / far.w - nearP.xyz / nearP.w;
    gl_Position = vec4(a_position.xy, 0.0, 1.0);
}
