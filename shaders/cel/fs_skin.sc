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
    // Figur (BotW): zwei Töne mit harter, aber leicht weicher Grenze; Schatten kühl gefärbt
    float toon  = smoothstep(0.02, 0.10, ndl) * mix(0.35, 1.0, sh);
    vec3  lit   = wg_shade(col, toon, n.y, u_lightColor);

    // breites Randlicht trennt die Figur vom Hintergrund (auf der Schattenseite dezent)
    float ndv = max(dot(n, V), 0.0);
    float rim = smoothstep(0.45, 0.85, 1.0 - ndv);
    lit += rim * mix(0.06, 0.22, smoothstep(-0.2, 0.3, ndl)) * (u_lightColor.rgb + vec3_splat(u_lightColor.a) * 0.3);
    lit = wg_wash(lit, 1.25);
    gl_FragColor = vec4(clamp(lit, 0.0, 1.0), 1.0);
}
