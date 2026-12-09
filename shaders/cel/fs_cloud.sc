$input v_info, v_worldPos

// ─────────────────────────────────────────────────────────────
//  Zarte Wolken im BotW-Stil
//  - weiches, mehrschichtiges Rauschen, das langsam mit dem Wind zieht
//    und sich dabei verformt (keine erkennbare Wiederholung)
//  - helle, sonnige Oberseite, leicht bläuliche Schattenseite
//  - zum Horizont hin dünner und himmelfarben → kein harter Rand
// ─────────────────────────────────────────────────────────────

#include <bgfx_shader.sh>

uniform vec4 u_lightDir;
uniform vec4 u_lightColor;
uniform vec4 u_camPos;
uniform vec4 u_fogColor;
uniform vec4 u_time;
#include "wg_clouds.sh"

void main()
{
    float t = u_time.x;
    vec2  p = (v_worldPos.xz + u_cloud.xy) / 9000.0;

    float n = wgc_fbm(p, t);
    // großräumige Wetterlagen: mal fast klar, mal mehr Wolken
    float lo     = wgc_low(p);
    float dens   = smoothstep(lo, lo + 0.22, n);

    // Lichtseite: Probe ein Stück Richtung Sonne → dichter = Schatten
    vec2  L2  = normalize(-u_lightDir.xz + vec2(1e-4, 0.0));
    float n2  = wgc_fbm(p + L2 * 0.06, t);
    float lit = clamp(0.62 + (n - n2) * 3.5, 0.0, 1.0);
    vec3  shadowCol = vec3(0.70, 0.78, 0.90);
    vec3  sunCol    = vec3(1.00, 0.99, 0.96);
    vec3  col = mix(shadowCol, sunCol, lit);
    col = mix(col, sunCol, smoothstep(0.3, 1.0, 1.0 - dens) * 0.4);   // zarte Ränder heller
    col *= u_lightColor.rgb * 0.85 + vec3_splat(u_lightColor.a) * 0.45;   // Tageszeit (Abendrot, Nacht)

    // zum Rand der Schicht (Horizont) ausblenden und in den Himmel übergehen
    float dist = length(v_worldPos.xz - u_camPos.xz);
    float edge = 1.0 - smoothstep(u_cloud.w * 0.35, u_cloud.w * 0.92, dist);
    col = mix(u_fogColor.rgb, col, 0.35 + 0.65 * edge);

    float alpha = dens * 0.82 * edge;
    if (alpha < 0.003) discard;
    gl_FragColor = vec4(col, alpha);
}
