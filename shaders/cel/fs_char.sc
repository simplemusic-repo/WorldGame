$input v_normal, v_color0, v_worldPos

// ─────────────────────────────────────────────────────────────
//  Figuren-Fragment-Shader – Cel-Shading wie die Landschaft
//  + dunkle Kontur an der Silhouette (Comic-Look)
//  + heller Randlicht-Saum (typisch BotW)
// ─────────────────────────────────────────────────────────────

#include <bgfx_shader.sh>

uniform vec4 u_lightDir;
uniform vec4 u_lightColor;
uniform vec4 u_camPos;

void main()
{
    vec3  n   = normalize(v_normal);
    vec3  V   = normalize(u_camPos.xyz - v_worldPos);
    vec3  L   = normalize(-u_lightDir.xyz);
    vec3  col = v_color0.rgb;

    float ndl  = dot(n, L);
    float band = ndl > 0.45 ? 1.0 : (ndl > 0.05 ? 0.78 : 0.58);
    vec3  lit  = col * (u_lightColor.rgb * band + vec3_splat(u_lightColor.a) * 0.35);

    // Randlicht auf der beleuchteten Seite
    float ndv = dot(n, V);
    float rim = smoothstep(0.62, 0.72, 1.0 - max(ndv, 0.0)) * step(0.0, ndl);
    lit += rim * 0.22 * u_lightColor.rgb;

    // Kontur an der Silhouette
    float edge = 1.0 - smoothstep(0.12, 0.2, abs(ndv));
    lit = mix(lit, col * 0.22, edge);

    float lum = dot(lit, vec3(0.299, 0.587, 0.114));
    lit = mix(vec3_splat(lum), lit, 1.2);

    gl_FragColor = vec4(clamp(lit, 0.0, 1.0), v_color0.a);
}
