$input v_color0, v_info

// ─────────────────────────────────────────────────────────────
//  Schrift aus einem Abstandsfeld (SDF): in jeder Größe scharf,
//  mit weicher Kontur (u_textOutline) – Comic-Look wie das Spiel
// ─────────────────────────────────────────────────────────────

#include <bgfx_shader.sh>

SAMPLER2D(s_tex, 0);

uniform vec4 u_textOutline;   // rgb = Konturfarbe, a = Deckkraft der Kontur
uniform vec4 u_textParams;    // x = Konturbreite (0..0.4), y = Kantenweichheit

void main()
{
    float d    = texture2D(s_tex, v_info).r;
    float sm   = u_textParams.y;
    float fill = smoothstep(0.5 - sm, 0.5 + sm, d);
    float edge = 0.5 - u_textParams.x;
    float outl = smoothstep(edge - sm, edge + sm, d) * u_textOutline.a;
    vec3  rgb  = mix(u_textOutline.rgb, v_color0.rgb, fill);
    float a    = max(fill, outl) * v_color0.a;
    gl_FragColor = vec4(rgb, a);
}
