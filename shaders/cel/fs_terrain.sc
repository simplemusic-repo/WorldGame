$input v_normal, v_texcoord0, v_height, v_worldPos

// ─────────────────────────────────────────────────────────────
//  Terrain Fragment Shader – BotW/WoW Cel-Shading
//
//  Biome colours based on height + slope:
//    Deep water  < -1m   → deep blue
//    Shallow sea 0-5m    → turquoise
//    Beach       5-20m   → sandy yellow
//    Grassland  20-600m  → saturated green
//    Forest     (slope)  → dark green
//    Rock       600-2000m→ grey-brown
//    Snow      >2000m    → white/blue
//
//  Cel-shading: 3 discrete light bands (BotW style)
//  Outline: handled by separate inverted-hull pass
// ─────────────────────────────────────────────────────────────

#include <bgfx_shader.sh>

// Uniforms set from C++
uniform vec4 u_lightDir;     // xyz = direction (normalised), w unused
uniform vec4 u_lightColor;   // rgb = colour, a = ambient strength

// ── Biome colour lookup ───────────────────────────────────────
vec3 biomeColor(float height, float slope) {
    // slope: 0 = flat, 1 = vertical cliff
    if (height < 0.0)   return vec3(0.05, 0.15, 0.55);  // deep ocean
    if (height < 5.0)   return vec3(0.10, 0.45, 0.80);  // shallow sea
    if (height < 20.0)  return vec3(0.90, 0.82, 0.60);  // beach / sand

    // Steep slopes → rock regardless of height
    if (slope > 0.65)   return vec3(0.55, 0.50, 0.44);  // cliff rock

    if (height < 600.0) {
        // Grassland: mix green with darker forest tone by height
        float t = smoothstep(20.0, 600.0, height);
        vec3 grass  = vec3(0.35, 0.72, 0.20);
        vec3 forest = vec3(0.15, 0.48, 0.12);
        return mix(grass, forest, t * 0.5);
    }
    if (height < 2000.0) {
        float t = smoothstep(600.0, 2000.0, height);
        vec3 rock  = vec3(0.52, 0.47, 0.40);
        vec3 alpine = vec3(0.70, 0.68, 0.65);
        return mix(rock, alpine, t);
    }
    // Snow
    float snowT = smoothstep(2000.0, 2500.0, height);
    vec3 snow = mix(vec3(0.80, 0.82, 0.90), vec3(1.0, 1.0, 1.0), snowT);
    return snow;
}

// ── Cel-shading quantisation (BotW style: 3 bands) ───────────
float celShade(float NdotL) {
    if (NdotL > 0.75) return 1.00;
    if (NdotL > 0.30) return 0.65;
    if (NdotL > 0.05) return 0.35;
    return 0.15;   // shadow
}

void main() {
    vec3 N = normalize(v_normal);
    vec3 L = normalize(-u_lightDir.xyz);

    float NdotL  = dot(N, L);
    float slope  = 1.0 - N.y;         // 0=flat, 1=vertical

    // Biome base colour
    vec3 baseColor = biomeColor(v_height, slope);

    // Cel-shading
    float shade = celShade(max(NdotL, 0.0));

    // Ambient
    float ambient = u_lightColor.a;   // e.g. 0.25

    // Final colour: saturated, slightly oversaturated (WoW style)
    vec3 col = baseColor * (ambient + shade * (1.0 - ambient));

    // Slight saturation boost
    float lum = dot(col, vec3(0.299, 0.587, 0.114));
    col = mix(vec3(lum), col, 1.25);  // 1.25 = saturation multiplier

    gl_FragColor = vec4(col, 1.0);
}
