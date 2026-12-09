$input v_normal, v_color0, v_info, v_worldPos, v_flow

// Schattenkarte für Bäume: nur Tiefe, mit derselben Überblendung
#include <bgfx_shader.sh>

void main()
{
    float h = fract(sin(dot(floor(v_worldPos * 3.0), vec3(12.9898, 78.233, 37.719))) * 43758.5453);
    if (h > v_flow.x) discard;
    // hohe, kahle Stämme werfen bei tiefer Sonne lange, dünne Schattenstriche quer
    // über die Wiese (deren Kronenschatten liegt außer Reichweite) → Stämme werfen
    // nur unten Schatten, nach oben weich auslaufend; Kronen werfen weiter Schatten
    float part = v_info.y;
    if ((part < 0.5 || (part > 1.5 && part < 2.5)) && h * 4.0 + 6.0 < v_info.x) discard;
    gl_FragColor = vec4(0.0, 0.0, 0.0, 1.0);
}
