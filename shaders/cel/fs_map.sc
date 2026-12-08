$input v_color0, v_info

// ─────────────────────────────────────────────────────────────
//  Weltkarte als Kugel (orthografische Ansicht)
//  v_info = Punkt auf der Bildebene, Einheit = Erdradius (Mitte = 0,0)
//  Herausgezoomt sieht man den Globus, hineingezoomt eine flache
//  Landkarte – und sie endet nie: man kann endlos weiterdrehen,
//  auch über die Pole hinweg.
// ─────────────────────────────────────────────────────────────

#include <bgfx_shader.sh>

SAMPLER2D(s_tex, 0);       // ganze Welt (abstandstreu, wiederholt sich in Ost-West)
SAMPLER2D(s_detail, 1);    // fein gemalter Ausschnitt

uniform vec4 u_map;        // x = Breite der Mitte (rad), y = Länge der Mitte (rad), w = Deckkraft Detail
uniform vec4 u_detail;     // Ausschnitt in Grad: Breite oben, Länge links, Breite unten, Länge rechts

void main()
{
    vec2  q   = v_info;
    float rho = length(q);
    vec3  space = vec3(0.05, 0.07, 0.12);

    if (rho >= 1.0)
    {
        // Weltraum + weicher Atmosphärensaum
        float glow = 1.0 - smoothstep(1.0, 1.07, rho);
        vec3  col  = mix(space, vec3(0.55, 0.80, 1.0), glow * glow * 0.8);
        gl_FragColor = vec4(col, v_color0.a);
        return;
    }

    float c    = asin(rho);
    float sinc = sin(c);
    float cosc = cos(c);
    float p0   = u_map.x;
    float lat  = asin(clamp(cosc * sin(p0) + (rho > 1e-7 ? q.y * sinc * cos(p0) / rho : 0.0), -1.0, 1.0));
    float lon  = u_map.y + atan2(q.x * sinc, rho * cosc * cos(p0) - q.y * sinc * sin(p0));

    float latD = degrees(lat);
    float lonD = degrees(lon);
    vec2  uv   = vec2(fract((lonD + 180.0) / 360.0), (90.0 - latD) / 180.0);
    vec3  col  = texture2D(s_tex, uv).rgb;

    // feiner Ausschnitt, an den Rändern weich eingeblendet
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

    // Kugel-Eindruck: zum Rand hin etwas dunkler und bläulicher (Dunst)
    float limb = rho * rho;
    col = mix(col, col * 0.78 + vec3(0.05, 0.10, 0.18), limb * limb * 0.9);
    // Kante zum Weltraum weich glätten
    float aa = 1.0 - smoothstep(0.995, 1.0, rho);
    col = mix(vec3(0.55, 0.80, 1.0), col, aa);

    gl_FragColor = vec4(col, v_color0.a);
}
