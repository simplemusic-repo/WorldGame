$input v_normal, v_color0, v_worldPos

// ─────────────────────────────────────────────────────────────
//  Figuren-Fragment-Shader – Cel-Shading wie die Landschaft
//  + dunkle Kontur an der Silhouette (Comic-Look)
//  + heller Randlicht-Saum (typisch BotW)
// ─────────────────────────────────────────────────────────────

#include <bgfx_shader.sh>
#include "wg_common.sh"

uniform vec4 u_lightDir;
uniform vec4 u_lightColor;
uniform vec4 u_camPos;

void main()
{
    vec3  n   = normalize(v_normal);
    vec3  V   = normalize(u_camPos.xyz - v_worldPos);
    vec3  L   = normalize(-u_lightDir.xyz);
    vec3  col = v_color0.rgb;

    // BotW-Toon: scharfe Kante, kühle Schattenfarbe, heller Saum
    vec3  lit  = wg_toonS(col, n, V, L, 1.0, u_lightColor, 0.06, 0.9, 0.62);
    float ndv = dot(n, V);

    // Kontur an der Silhouette
    float edge = 1.0 - smoothstep(0.12, 0.2, abs(ndv));
    lit = mix(lit, col * 0.22, edge);

    float lum = dot(lit, vec3(0.299, 0.587, 0.114));
    lit = mix(vec3_splat(lum), lit, 1.2);

    gl_FragColor = vec4(clamp(lit, 0.0, 1.0), v_color0.a);
}
