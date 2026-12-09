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
    // Farbe: v_color0.rgb = Bodenfarbe am Standort, a = Helligkeit (1.0 = Seerose, ungetönt)
    vec3  col = tex.rgb;
    if (v_color0.a < 0.99)
    {
        vec3  gnd    = v_color0.rgb;
        float gAvg   = max((gnd.r + gnd.g + gnd.b) / 3.0, 0.01);
        float bright = 0.9 + (v_color0.a - 0.45) * 0.6;
        col *= mix(vec3_splat(1.0), gnd / gAvg * 0.95, 0.28) * bright;
        // Fuß geht in den Boden über (wie gewachsen statt hingestellt)
        float lv  = fract(v_info.y * 8.0);   // 0 oben … 1 unten in der Atlas-Zelle
        float foot = smoothstep(0.62, 0.97, lv);
        col = mix(col, gnd * 0.82, foot * 0.6);
    }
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
