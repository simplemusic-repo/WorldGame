$input v_color0, v_info

// ─────────────────────────────────────────────────────────────
//  Weltkarte (flach): v_info = Länge, Breite in Grad.
//  Ost-West läuft endlos weiter (die Erde ist rund), keine Kugel.
// ─────────────────────────────────────────────────────────────

#include <bgfx_shader.sh>

SAMPLER2D(s_tex, 0);       // ganze Welt (abstandstreu, wiederholt sich in Ost-West)
SAMPLER2D(s_detail, 1);    // fein gemalter Ausschnitt

uniform vec4 u_map;        // w = Deckkraft Detail
uniform vec4 u_detail;     // Ausschnitt in Grad: Breite oben, Länge links, Breite unten, Länge rechts

void main()
{
    float lonD = v_info.x;
    float latD = clamp(v_info.y, -90.0, 90.0);
    vec2  uv   = vec2(fract((lonD + 180.0) / 360.0), (90.0 - latD) / 180.0);
    vec3  col  = texture2D(s_tex, uv).rgb;

    if (u_map.w > 0.0)
    {
        float dLonW = u_detail.w - u_detail.y;
        float lonC  = u_detail.y + dLonW * 0.5;
        float rel   = lonD - lonC;
        rel -= 360.0 * floor((rel + 180.0) / 360.0);          // nächste Wiederholung
        vec2  duv   = vec2(rel / dLonW + 0.5, (u_detail.x - latD) / (u_detail.x - u_detail.z));
        vec2  e     = min(duv, 1.0 - duv);
        float inside = smoothstep(0.0, 0.04, min(e.x, e.y));
        if (inside > 0.0)
            col = mix(col, texture2D(s_detail, duv).rgb, inside * u_map.w);
    }
    gl_FragColor = vec4(col, v_color0.a);
}
