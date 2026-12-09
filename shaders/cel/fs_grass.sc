$input v_normal, v_color0, v_info, v_worldPos

// Gras-Fragment-Shader (BotW-Look): satter Fuß, hell gelbgrüne Spitzen,
// die im Gegenlicht leuchten

#include <bgfx_shader.sh>
#include "wg_common.sh"

uniform vec4 u_lightDir;
uniform vec4 u_lightColor;  // rgb = Sonne, a = Umgebungslicht
uniform vec4 u_camPos;
uniform vec4 u_fogColor;
uniform vec4 u_fogParams;

void main()
{
    float tip  = v_info.x;
    float seed = v_info.y;
    vec3  col  = v_color0.rgb;

    // Fuß im Schatten der Nachbarhalme, Spitze hell und leicht gelblich
    // Fuß geht weich in den Boden über (gleicher Ton wie der Grasboden),
    // erst weiter oben heller → kein harter Absatz am Boden
    col *= mix(0.80, 1.12, smoothstep(0.0, 0.75, tip));
    col  = mix(col, vec3(0.86, 0.93, 0.56), tip * tip * 0.45);
    col *= 1.0 + 0.14 * v_normal.x * tip;   // Windwelle: umgebogene Halme glänzen heller
    col *= 0.94 + seed * 0.12;

    float sh  = wg_shadow(v_worldPos);
    vec3  lit = wg_shade(col, sh, 1.0, u_lightColor);

    // Gegenlicht: Spitzen leuchten, wenn man Richtung Sonne schaut
    vec3  V    = normalize(u_camPos.xyz - v_worldPos);
    vec3  L    = normalize(-u_lightDir.xyz);
    float back = pow(max(dot(-V, L), 0.0), 3.0) * tip;
    lit += back * vec3(0.30, 0.32, 0.12) * u_lightColor.rgb * sh;

    lit = wg_wash(lit, 0.8);   // leicht verwaschen wie gemalt

    float dist = length(v_worldPos - u_camPos.xyz);
    // Dunst: setzt früh und ganz sanft ein, wird zum Horizont dicht
    float ft   = clamp((dist - u_fogParams.x) / (u_fogParams.y - u_fogParams.x), 0.0, 1.0);
    float fog  = (1.0 - exp(-3.0 * ft)) / (1.0 - exp(-3.0)) * u_fogParams.z;
    lit = wg_aerial(lit, dist, u_fogColor.rgb);
    lit = mix(lit, u_fogColor.rgb, fog);

    gl_FragColor = vec4(clamp(lit, 0.0, 1.0), 1.0);
}
