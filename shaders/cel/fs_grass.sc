$input v_normal, v_color0, v_info, v_worldPos

// Gras-Fragment-Shader: dunkler Fuß, helle sonnige Spitze (BotW-Look)

#include <bgfx_shader.sh>

uniform vec4 u_lightColor;  // rgb = Sonne, a = Umgebungslicht
uniform vec4 u_camPos;
uniform vec4 u_fogColor;
uniform vec4 u_fogParams;

void main()
{
    float tip  = v_info.x;
    float seed = v_info.y;
    vec3  col  = v_color0.rgb;

    // Fuß im Schatten der Nachbarhalme, Spitze im Licht – leicht gelblich
    col *= mix(0.62, 1.10, tip);
    col  = mix(col, col * vec3(1.10, 1.08, 0.80), tip * tip * 0.6);
    col *= 0.94 + seed * 0.12;

    vec3 lit = col * (u_lightColor.rgb * 0.92 + vec3_splat(u_lightColor.a) * 0.25);
    float lum = dot(lit, vec3(0.299, 0.587, 0.114));
    lit = mix(vec3_splat(lum), lit, 1.22);

    float dist = length(v_worldPos - u_camPos.xyz);
    float fog  = smoothstep(u_fogParams.x, u_fogParams.y, dist) * u_fogParams.z;
    lit = mix(lit, u_fogColor.rgb, fog);

    gl_FragColor = vec4(clamp(lit, 0.0, 1.0), 1.0);
}
