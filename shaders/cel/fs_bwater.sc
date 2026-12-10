$input v_normal, v_color0, v_info, v_worldPos, v_flow

// Wasser der Blockwelt: gemaltes Wasser (Tileset), sanft bewegt, durchscheinend,
// zum flachen Blickwinkel spiegelnd hell (Comic: klare Farbflächen)
#include <bgfx_shader.sh>
#include "wg_common.sh"

SAMPLER2DARRAY(s_blocks, 0);
uniform vec4 u_lightDir;
uniform vec4 u_lightColor;
uniform vec4 u_camPos;
uniform vec4 u_fogColor;
uniform vec4 u_fogParams;
uniform vec4 u_time;

void main()
{
    vec3  p  = v_worldPos;
    float t  = u_time.x;
    vec3  a  = texture2DArray(s_blocks, vec3(p.xz * 0.18 + vec2(t * 0.020, t * 0.012), 14.0)).rgb;
    vec3  b  = texture2DArray(s_blocks, vec3(p.zx * 0.11 - vec2(t * 0.015, -t * 0.010), 14.0)).rgb;
    vec3  w  = mix(a, b, 0.5) * vec3(0.78, 0.92, 1.0);
    vec3  V  = normalize(u_camPos.xyz - p);
    float fres = pow(1.0 - clamp(V.y, 0.0, 1.0), 3.0);
    vec4  lc = u_lightColor;
    float sh = wg_shadow(p);
    vec3  c  = w * (lc.rgb * (0.55 + 0.45 * sh) + vec3_splat(lc.a) * vec3(0.40, 0.46, 0.52));
    c = mix(c, u_fogColor.rgb * 1.05, fres * 0.55);
    // Glanzpunkte der Sonne als klare Comic-Flecken
    vec3  L  = normalize(-u_lightDir.xyz);
    vec3  H  = normalize(L + V);
    float sp = step(0.985, dot(vec3(0.0, 1.0, 0.0) + (vec3(a.r, 0.0, b.g) - 0.5) * 0.25, H)) * sh;
    c += lc.rgb * sp * 0.6;
    float dist = length(p - u_camPos.xyz);
    c = wg_aerial(c, dist, u_fogColor.rgb);
    if (u_fogParams.w > 0.0)   // derselbe sanfte Dunst wie an Land
        c = mix(c, u_fogColor.rgb * vec3(0.90, 0.96, 1.06), (1.0 - exp(-dist / (2400.0 * u_fogParams.w))) * 0.72);
    c = mix(c, u_fogColor.rgb, smoothstep(u_fogParams.x, u_fogParams.y, dist));
    gl_FragColor = vec4(clamp(c, 0.0, 1.0), mix(0.72, 0.92, fres));
}
