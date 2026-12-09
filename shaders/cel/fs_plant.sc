$input v_normal, v_color0, v_info, v_worldPos

#include <bgfx_shader.sh>
#include "wg_common.sh"

uniform vec4 u_lightColor;
uniform vec4 u_camPos;
uniform vec4 u_fogColor;
uniform vec4 u_fogParams;
SAMPLER2D(s_plantTex, 0);   // Atlas aus dem Tileset (Alpha = Form)

void main()
{
    vec4 tex = texture2D(s_plantTex, v_info);
    if (tex.a < 0.08) discard;
    float a = smoothstep(0.25, 0.6, tex.a);   // weiche Kanten (Alpha-to-Coverage mit Kantenglättung)
    vec3  col = tex.rgb * v_color0.rgb;
    float sh  = wg_shadow(v_worldPos);
    vec3  lit = wg_shade(col, mix(0.8, 1.0, sh), 1.0, u_lightColor);
    lit = wg_wash(lit, 0.6);
    float dist = length(v_worldPos - u_camPos.xyz);
    float ft   = clamp((dist - u_fogParams.x) / (u_fogParams.y - u_fogParams.x), 0.0, 1.0);
    float fog  = (1.0 - exp(-3.0 * ft)) / (1.0 - exp(-3.0)) * u_fogParams.z;
    lit = wg_aerial(lit, dist, u_fogColor.rgb);
    lit = mix(lit, u_fogColor.rgb, fog);
    gl_FragColor = vec4(clamp(lit, 0.0, 1.0), a);
}
