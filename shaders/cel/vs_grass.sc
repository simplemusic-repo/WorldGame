$input a_position, a_normal, a_color0, a_texcoord0
$output v_normal, v_color0, v_info, v_worldPos

// ─────────────────────────────────────────────────────────────
//  Gras-Vertex-Shader
//  a_position  = Fußpunkt des Halms (gleich für alle seine Punkte)
//  a_normal    = Versatz dieses Punkts vom Fußpunkt (m)
//  a_texcoord0 = x: 0 Fuß … 1 Spitze, y: Zufallswert je Halm
//  - Wind: Spitze biegt stärker als der Fuß, Böen wandern über die Wiese
//  - Halme weichen der Spielfigur aus (wie in Zelda)
//  - in der Ferne werden die Halme eingezogen (kein hartes Aufploppen)
// ─────────────────────────────────────────────────────────────

#include <bgfx_shader.sh>

uniform vec4 u_time;        // x = Sekunden
uniform vec4 u_camPos;
uniform vec4 u_grassFade;   // y = Entfernung, ab der kein Gras mehr steht (m)
uniform vec4 u_player;      // xyz = Position der Figur, w = Ausweich-Radius (m)
uniform vec4 u_wearRect;    // Trampelpfade: x0, z0, 1/Größe, an
SAMPLER2D(s_wearTex, 11);

void main()
{
    vec3  base = a_position;
    float tip  = a_texcoord0.x;
    float seed = a_texcoord0.y;

    // Dichte fällt mit der Entfernung stufenlos ab (passend zu den Detailstufen
    // in Grass.cpp: 100 % bis 14 m, 50 % bei 24 m, 28 % bei 48 m, 0 % am Ende).
    // Büschel mit höherem Ausdünnwert (seed) schrumpfen zuerst – sanft, nie plötzlich.
    float d    = length(base.xz - u_player.xz);
    float dens = d < 14.0 ? 1.0
               : d < 24.0 ? mix(1.0, 0.5,  (d - 14.0) / 10.0)
               : d < 48.0 ? mix(0.5, 0.28, (d - 24.0) / 24.0)
               :            mix(0.28, 0.0, clamp((d - 48.0) / (u_grassFade.y - 48.0), 0.0, 1.0));
    float shrink = 1.0 - smoothstep(dens - 0.08, dens, seed);
    // Trampelpfad: Gras weicht nach und nach (erst niedergetreten, dann weg)
    if (u_wearRect.w > 0.5)
    {
        vec2  wuv = (base.xz - u_wearRect.xy) * u_wearRect.z;
        if (wuv.x > 0.0 && wuv.x < 1.0 && wuv.y > 0.0 && wuv.y < 1.0)
        {
            float wr = texture2DLod(s_wearTex, wuv, 0.0).r;
            shrink *= 1.0 - smoothstep(0.05 + seed * 0.4, 0.55 + seed * 0.4, wr);   // einzelne Halme halten länger
        }
    }

    // Wind
    float t     = u_time.x;
    float gust  = sin(t * 0.55 + base.x * 0.045 + base.z * 0.035) * 0.5 + 0.5;
    float phase = t * 1.9 + base.x * 0.31 + base.z * 0.23 + seed * 6.2831;
    vec2  wind  = vec2(sin(phase), cos(phase * 0.83) * 0.4) * (0.03 + 0.12 * gust);   // etwas ruhiger
    // Windwellen (BotW/Genshin): breite Bänder wandern über die Wiese und
    // drücken die Halme gemeinsam um – nicht nur einzelne Halme wackeln
    vec2  wdir  = vec2(0.86, 0.51);
    float wpos  = dot(base.xz, wdir) * 0.055 + sin(dot(base.xz, vec2(-0.51, 0.86)) * 0.021) * 1.6;
    float band  = smoothstep(0.35, 1.0, sin(wpos - t * 1.25));
    band *= 0.6 + 0.4 * sin(t * 0.13 + base.x * 0.004);   // mal stärker, mal schwächer
    wind += wdir * band * 0.20;

    // Ausweichen: Halme in der Nähe der Figur werden weggedrückt und geneigt
    vec2  away  = base.xz - u_player.xz;
    float pd    = length(away);
    float push  = (1.0 - smoothstep(u_player.w * 0.25, u_player.w, pd))
                * (1.0 - smoothstep(0.6, 1.4, abs(base.y - u_player.y)));
    vec2  pdir  = pd > 0.001 ? away / pd : vec2(1.0, 0.0);

    vec3 off = a_normal * shrink;
    // Ausweichen: der GANZE Halm neigt sich vom Fuß aus zur Seite (Drehung
    // um den Fußpunkt, bis ~15°), nicht nur die obere Hälfte
    float ang = push * 0.27;   // bis ~15°
    float lean = off.y * sin(ang);
    off.y   *= cos(ang);
    vec3 wp  = base + off;
    wp.xz   += pdir * lean + pdir * push * 0.06 * tip * tip * shrink;   // Spitze minimal mehr
    wp.xz   += wind * (1.0 - push * 0.5) * tip * tip * shrink;

    v_worldPos  = wp;
    v_normal    = vec3(band, 1.0, 0.0);   // x: Windwelle (hellerer Schimmer)
    v_color0    = a_color0;
    v_info      = a_texcoord0;
    gl_Position = mul(u_viewProj, vec4(wp, 1.0));
}
