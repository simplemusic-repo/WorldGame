$input v_normal, v_worldPos, v_info

// Blockfigur im Comic-Look: bemalte Haut (Tileset des Spielers), Cel-Licht,
// Schatten der Umgebung
#include <bgfx_shader.sh>
#include "wg_common.sh"
#include "wg_clouds.sh"
#include "wg_lights.sh"

SAMPLER2D(s_skin, 0);
uniform vec4 u_lightDir;
uniform vec4 u_lightColor;
uniform vec4 u_camPos;

void main()
{
    vec3  n   = normalize(v_normal);
    vec3  V   = normalize(u_camPos.xyz - v_worldPos);
    vec3  L   = normalize(-u_lightDir.xyz);
    vec4  tx  = texture2D(s_skin, v_info);
    vec3  col = tx.rgb;
    if (tx.a < 0.5)   // leuchtend (Flammen, Glut): ohne Licht und Schatten
    {
        gl_FragColor = vec4(min(col * 1.15, vec3_splat(1.0)), 1.0);
        return;
    }
    float sh  = wg_shadow(v_worldPos + n * 0.03) * wg_cloudShade(v_worldPos, L);
    vec3  lit = wg_toonS(col, n, V, L, sh, u_lightColor, 0.05, 0.5, 0.62);
    float faceK = n.y > 0.5 ? 1.0 : (n.y < -0.5 ? 0.72 : 0.94);
    float skyL = u_lights[8].y;   // in Höhlen dunkel
    vec3  c = lit * faceK * skyL + col * (vec3(0.030, 0.034, 0.045) * (1.0 - skyL) + wg_pointLights(v_worldPos + n * 0.03, n));
    gl_FragColor = vec4(clamp(wg_wash(c, 1.0), 0.0, 1.0), 1.0);
}
