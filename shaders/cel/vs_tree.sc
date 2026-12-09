$input a_position, a_normal, a_color0, a_texcoord1
$output v_normal, v_color0, v_info, v_worldPos, v_flow

// ─────────────────────────────────────────────────────────────
//  Bäume, Sträucher, Tafelberge
//  a_texcoord1 = Fußpunkt des Baums; Alpha: untere 4 Bit = Teil,
//  obere 4 Bit = wie stark dieser Punkt im Wind wiegt.
//  Nah/Fern-Stufe blenden gegenläufig über (gestreut im Fragment-Shader).
// ─────────────────────────────────────────────────────────────

#include <bgfx_shader.sh>

uniform vec4 u_time;
uniform vec4 u_player;
uniform vec4 u_treeLod;     // x = 0 nah / 1 fern, y = Ende der Nah-Stufe (m), z = Ende der Fern-Stufe (m)

void main()
{
    vec3  base = a_texcoord1;
    float a8   = floor(a_color0.a * 255.0 + 0.5);
    float part = mod(a8, 16.0);
    float sway = floor(a8 / 16.0) / 15.0;

    float d    = length(base.xz - u_player.xz);
    float nearVis = 1.0 - smoothstep(u_treeLod.y - 24.0, u_treeLod.y, d);
    // Ferne: Baum für Baum ausdünnen (jeder Baum hat seine eigene Grenze, kurz weich
    // ausgeblendet) – nach und nach statt einer harten Kante am Ende der Sichtweite
    float treeR   = fract(sin(dot(floor(base.xz * 2.0), vec2(12.9898, 78.233))) * 43758.5453);
    float farKeep = 1.0 - smoothstep(u_treeLod.z * 0.58, u_treeLod.z - 60.0, d);
    float farVis  = clamp((farKeep - treeR * 0.92) * 7.0 + 0.5, 0.0, 1.0);
    float vis  = u_treeLod.x < 0.5 ? nearVis : (1.0 - nearVis) * farVis;
    // Tafelberge gibt es nur in der fernen Stufe: nie gerastert ausblenden (sonst Pünktchen)
    if (part > 3.5 && part < 4.5) vis = u_treeLod.x < 0.5 ? 0.0 : 1.0;
    // Schattenkarte (w > 0): ab w Metern wirft nur jedes dritte Blatt Schatten
    // (Kronenschatten bleiben, werden lockerer/gefleckt – spart viel Arbeit)
    if (u_treeLod.w > 0.5 && part > 4.5 && d > u_treeLod.w)
    {
        float lh = fract(sin(dot(floor(a_position.xz * 3.0), vec2(27.17, 91.31))) * 4375.85);
        if (lh > 0.34) vis = 0.0;
    }

    // Wind: Kronen wiegen sanft, Böen wandern über das Land
    float t    = u_time.x;
    float ph   = dot(base.xz, vec2(0.071, 0.053));
    float gust = 0.5 + 0.5 * sin(t * 0.37 + base.x * 0.011 + base.z * 0.007);
    float hgt  = max(a_position.y - base.y, 0.0);
    vec2  wind = vec2(sin(t * 1.1 + ph), cos(t * 0.83 + ph * 1.3) * 0.6) * (0.10 + 0.22 * gust)
               + vec2(sin(t * 3.1 + ph * 3.0 + a_position.y), 0.0) * 0.04;
    vec3  wp   = a_position;
    wp.xz += wind * sway * min(hgt / 8.0, 1.6);
    // einzelne Blätter flattern, jedes in seinem eigenen Takt
    if (part > 4.5)
    {
        float lp = dot(floor(a_position * 2.0), vec3(1.7, 3.1, 2.3));
        float fl = sin(t * (2.2 + fract(lp * 0.37) * 2.0) + lp) * (0.35 + 0.65 * gust);
        // ganz sanft; große Bäume (große Blätter) etwas mehr als kleine Sträucher
        float amp = 0.012 * (1.0 + min(hgt / 8.0, 5.0));
        wp += (a_normal + vec3(0.5, 0.6, 0.5)) * amp * fl;
    }

    v_worldPos = wp;
    v_normal   = a_normal;
    v_color0   = a_color0;
    v_info     = vec2(hgt, part);
    v_flow     = vec2(vis, sway);
    gl_Position = vis > 0.001 ? mul(u_viewProj, vec4(wp, 1.0)) : vec4(0.0, 0.0, -10.0, 1.0);
}
