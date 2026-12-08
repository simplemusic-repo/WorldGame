$input a_position, a_normal, a_color0, a_texcoord1
$output v_normal, v_color0, v_info, v_worldPos, v_flow

// ─────────────────────────────────────────────────────────────
//  Steine: wie Figuren beleuchtet (fs_char), aber in der Ferne
//  schrumpfen sie sanft zu ihrem Mittelpunkt → kein Aufploppen.
//  a_texcoord1 = Mittelpunkt des Steins
// ─────────────────────────────────────────────────────────────

#include <bgfx_shader.sh>

uniform vec4 u_player;      // xyz = Figur
uniform vec4 u_rockFade;    // x = Beginn, y = Ende des Ausblendens (m)

void main()
{
    vec3  c  = a_texcoord1;
    float d  = length(c.xz - u_player.xz);
    float s  = 1.0 - smoothstep(u_rockFade.x, u_rockFade.y, d);
    float a8   = floor(a_color0.a * 255.0 + 0.5);
    float moss = step(127.5, a8);
    float size = (a8 - 128.0 * moss) * 0.25;
    // große Felsen schrumpfen nicht (sonst „wachsen“ sie aus dem Berg),
    // sie werden stattdessen im Fragment-Shader weich eingeblendet
    // Steine schrumpfen nicht mehr (sonst „wachsen“ sie beim Näherkommen),
    // sie werden im Fragment-Shader weich eingeblendet
    float big  = step(2.0, size);
    s = 1.0;
    vec3  wp = c + (a_position - c) * s;

    v_worldPos  = wp;
    v_normal    = a_normal;
    v_color0    = a_color0;
    // je Stein anders: Maßstab (mal näher, mal weiter weg) und Versatz/Drehung
    float h1 = fract(sin(dot(c.xz, vec2(12.9898, 78.233))) * 43758.5453);
    float h2 = fract(sin(dot(c.xz, vec2(39.3468, 11.135))) * 24634.6345);
    // Größe → große Felsen bekommen eine entsprechend größere Textur
    v_flow      = vec2(mix(0.16, 0.55, h1) / max(1.0, size / 2.0), h2);
    v_info      = vec2(a_position.y - c.y, moss + 2.0 * big);   // Höhe über dem Boden; Moos (+1), groß (+2)
    gl_Position = mul(u_viewProj, vec4(wp, 1.0));
}
