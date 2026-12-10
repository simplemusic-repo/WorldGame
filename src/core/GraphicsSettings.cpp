#include "core/GraphicsSettings.h"

#include <SDL.h>
#include <bgfx/bgfx.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace wg {

namespace {
// Stufen 1 … 10:            Schatten Gras Reichw. Boden Wasser Sicht Wolken AA
constexpr int kPresets[10][8] = {
    { 0, 0, 0, 0, 0, 0, 0, 0 },   // 1  sehr schnell
    { 0, 1, 0, 0, 0, 0, 1, 1 },   // 2
    { 1, 1, 0, 0, 1, 1, 1, 1 },   // 3
    { 1, 2, 1, 1, 1, 1, 1, 1 },   // 4
    { 2, 2, 1, 1, 1, 1, 1, 1 },   // 5
    { 2, 3, 1, 1, 2, 2, 1, 2 },   // 6
    { 2, 3, 2, 2, 2, 2, 1, 2 },   // 7  ausgewogen (weich + 2×)
    { 3, 3, 2, 2, 2, 2, 1, 3 },   // 8
    { 3, 4, 2, 2, 2, 3, 1, 3 },   // 9
    { 4, 4, 2, 2, 2, 3, 1, 3 },   // 10 alles auf Maximum
};
} // namespace

void GraphicsSettings::applyPreset(int p) {
    p = std::clamp(p, 1, 10);
    const int* v = kPresets[p - 1];
    preset = p;
    shadows = v[0]; grass = v[1]; grassRange = v[2]; terrain = v[3];
    water = v[4]; view = v[5]; clouds = v[6]; aa = v[7];
}

u16 GraphicsSettings::shadowMapSize() const {
    static const u16 sizes[] = { 0, 1024, 2048, 3072, 4096 };
    return sizes[std::clamp(shadows, 0, 4)];
}

f32 GraphicsSettings::grassDensity() const {
    static const f32 d[] = { 0.f, 0.3f, 0.55f, 0.8f, 1.f };
    return d[std::clamp(grass, 0, 4)];
}

int GraphicsSettings::grassRadius() const {
    static const int r[] = { 3, 4, 6 };   // je 12 m: ±42 m, ±54 m, ±78 m
    return r[std::clamp(grassRange, 0, 2)];
}

f32 GraphicsSettings::viewDistance() const {
    static const f32 d[] = { 60000.f, 120000.f, 220000.f, 330000.f };
    return d[std::clamp(view, 0, 3)];
}

u32 GraphicsSettings::resetFlags() const {
    return vsync ? BGFX_RESET_VSYNC : BGFX_RESET_NONE;   // MSAA steckt im Szenenbild, nicht im Bildschirm
}

u64 GraphicsSettings::msaaTextureFlags() const {
    if (aa == 2) return BGFX_TEXTURE_RT_MSAA_X2;
    if (aa >= 3) return BGFX_TEXTURE_RT_MSAA_X4;
    return BGFX_TEXTURE_RT;
}

f32 GraphicsSettings::renderScale(u32 w, u32 h) const {
    static const f32 s[] = { 0.f, 0.5f, 0.67f, 0.75f, 0.85f, 1.f };
    if (scale >= 1 && scale <= 5) return s[scale];
    // Auto: Retina-Bildschirme nicht in voller Pixelzahl rechnen (sieht kaum
    // anders aus, kostet aber das Doppelte); bis ~2,8 Mio. Pixel voll
    const f64 px = (f64)std::max(w, 1u) * (f64)std::max(h, 1u);
    return (f32)std::clamp(std::sqrt(2.3e6 / px), 0.6, 1.0);
}

std::string GraphicsSettings::path() {
    char* base = SDL_GetPrefPath("WorldGame", "WorldGame");
    std::string p = base ? std::string(base) + "grafik.cfg" : std::string("grafik.cfg");
    if (base) SDL_free(base);
    return p;
}

bool GraphicsSettings::load() {
    FILE* f = std::fopen(path().c_str(), "r");
    if (!f) return false;
    char key[64], line[256];
    int val, ver = 1;
    while (std::fgets(line, sizeof(line), f)) {
        if (!std::strncmp(line, "theme ", 6)) {   // Name bis Zeilenende (darf Leerzeichen enthalten)
            std::string n(line + 6);
            while (!n.empty() && (n.back() == '\n' || n.back() == '\r' || n.back() == ' ')) n.pop_back();
            if (!n.empty()) themeName = n;
            continue;
        }
        if (std::sscanf(line, "%63s %d", key, &val) != 2) continue;
        if      (!std::strcmp(key, "preset"))     preset = val;
        else if (!std::strcmp(key, "shadows"))    shadows = val;
        else if (!std::strcmp(key, "grass"))      grass = val;
        else if (!std::strcmp(key, "grassRange")) grassRange = val;
        else if (!std::strcmp(key, "terrain"))    terrain = val;
        else if (!std::strcmp(key, "water"))      water = val;
        else if (!std::strcmp(key, "view"))       view = val;
        else if (!std::strcmp(key, "clouds"))     clouds = val;
        else if (!std::strcmp(key, "aa"))         aa = val;
        else if (!std::strcmp(key, "vsync"))      vsync = val;
        else if (!std::strcmp(key, "scale"))      scale = val;
        else if (!std::strcmp(key, "look"))       look = val;
        else if (!std::strcmp(key, "fog"))        fog = val;
        else if (!std::strcmp(key, "haze"))       haze = val;
        else if (!std::strcmp(key, "firstperson")) firstPerson = val;
        else if (!std::strcmp(key, "cfgver"))     ver = val;
    }
    std::fclose(f);
    // ältere Einstellungen: Kantenglättung auf den neuen Stufenwert anheben
    if (ver < 2 && preset >= 1 && preset <= 10) aa = 2;
    // bis Version 2: 0 aus, 1 2×, 2 4× → jetzt immer mit weicher Kantenglättung darüber
    else if (ver < 3) aa = aa == 0 ? 1 : aa + 1;
    aa = std::clamp(aa, 0, 3); scale = std::clamp(scale, 0, 5);
    return true;
}

void GraphicsSettings::save() const {
    FILE* f = std::fopen(path().c_str(), "w");
    if (!f) return;
    std::fprintf(f, "cfgver 3\npreset %d\nshadows %d\ngrass %d\ngrassRange %d\nterrain %d\nwater %d\nview %d\nclouds %d\naa %d\nvsync %d\nscale %d\nlook %d\n",
                 preset, shadows, grass, grassRange, terrain, water, view, clouds, aa, vsync, scale, look);
    std::fprintf(f, "fog %d\n", fog);
    std::fprintf(f, "haze %d\n", haze);
    std::fprintf(f, "firstperson %d\n", firstPerson);
    std::fprintf(f, "theme %s\n", themeName.c_str());
    std::fclose(f);
}

} // namespace wg
