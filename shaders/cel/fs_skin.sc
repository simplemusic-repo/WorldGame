$input v_normal, v_info, v_worldPos

// ─────────────────────────────────────────────────────────────
//  Figur mit gemalter Textur: weiches Zweiton-Licht (die Textur
//  bringt ihre eigene gemalte Schattierung mit) + heller Randsaum
// ─────────────────────────────────────────────────────────────

#include <bgfx_shader.sh>

SAMPLER2D(s_tex, 0);

uniform vec4 u_lightDir;
uniform vec4 u_lightColor;
uniform vec4 u_camPos;

void main()
{
    vec3  col = texture2D(s_tex, v_info).rgb;
    vec3  n   = normalize(v_normal);
    vec3  V   = normalize(u_camPos.xyz - v_worldPos);
    vec3  L   = normalize(-u_lightDir.xyz);

    float ndl   = dot(n, L);
    float light = mix(0.74, 1.06, smoothstep(-0.15, 0.45, ndl));
    vec3  lit   = col * light * mix(vec3_splat(1.0), u_lightColor.rgb, 0.6);

    // Randlicht (BotW)
    float ndv = max(dot(n, V), 0.0);
    lit += smoothstep(0.6, 0.85, 1.0 - ndv) * step(0.0, ndl) * 0.16 * u_lightColor.rgb;

    gl_FragColor = vec4(clamp(lit, 0.0, 1.0), 1.0);
}
