$input v_normal, v_info, v_worldPos

// ─────────────────────────────────────────────────────────────
//  Figur mit gemalter Textur: weiches Zweiton-Licht (die Textur
//  bringt ihre eigene gemalte Schattierung mit) + heller Randsaum
// ─────────────────────────────────────────────────────────────

#include <bgfx_shader.sh>
#include "wg_common.sh"

SAMPLER2D(s_tex, 0);

uniform vec4 u_lightDir;
uniform vec4 u_lightColor;
uniform vec4 u_camPos;

void main()
{
    // leicht unscharf und verwaschen wie in BotW (nächstgröbere Mipmap-Stufe)
    // deutlich weicher: gröbere Mipmap + leicht entsättigt (verwaschen wie gemalt)
    vec3  col = texture2DBias(s_tex, v_info, 2.3).rgb;
    col = mix(col, vec3_splat(dot(col, vec3(0.299, 0.587, 0.114))), 0.08);
    vec3  n   = normalize(v_normal);
    vec3  V   = normalize(u_camPos.xyz - v_worldPos);
    vec3  L   = normalize(-u_lightDir.xyz);

    float ndl   = dot(n, L);
    float sh    = wg_shadow(v_worldPos);
    // Comic: zwei Töne mit weichem Übergang
    float toon  = smoothstep(0.0, 0.22, ndl) * mix(0.45, 1.0, sh);
    float light = mix(0.68, 1.04, mix(toon, smoothstep(-0.15, 0.45, ndl), 0.3));
    vec3  lit   = col * (u_lightColor.rgb * light + vec3_splat(u_lightColor.a) * 0.36);

    // Randlicht (BotW)
    float ndv = max(dot(n, V), 0.0);
    lit += smoothstep(0.6, 0.85, 1.0 - ndv) * step(0.0, ndl) * 0.16 * u_lightColor.rgb;

    // feine dunkle Kontur an der Silhouette
    lit *= 1.0 - (1.0 - smoothstep(0.08, 0.26, ndv)) * 0.45;
    lit = wg_wash(lit, 1.25);
    gl_FragColor = vec4(clamp(lit, 0.0, 1.0), 1.0);
}
