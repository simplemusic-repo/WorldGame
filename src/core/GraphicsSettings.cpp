#include "core/GraphicsSettings.h"

#include <SDL.h>
#include <bgfx/bgfx.h>
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace wg {

namespace {
// Stufen 1 … 10:            Schatten Gras Reichw. Boden Wasser Sicht Wolken AA
constexpr int kPresets[10][8] = {
    { 0, 0, 0, 0, 0, 0, 0, 0 },   // 1  sehr schnell
    { 0, 1, 0, 0, 0, 0, 1, 0 },   // 2
    { 1, 1, 0, 0, 1, 1, 1, 0 },   // 3
    { 1, 2, 1, 1, 1, 1, 1, 0 },   // 4
    { 2, 2, 1, 1, 1, 1, 1, 1 },   // 5
    { 2, 3, 1, 1, 2, 2, 1, 2 },   // 6
    { 2, 3, 2, 2, 2, 2, 1, 2 },   // 7  ausgewogen (4× Kantenglättung)
    { 3, 3, 2, 2, 2, 2, 1, 2 },   // 8
    { 3, 4, 2, 2, 2, 3, 1, 2 },   // 9
    { 4, 4, 2, 2, 2, 3, 1, 2 },   // 10 alles auf Maximum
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
    u32 f = vsync ? BGFX_RESET_VSYNC : BGFX_RESET_NONE;
    if (aa == 1) f |= BGFX_RESET_MSAA_X2;
    if (aa == 2) f |= BGFX_RESET_MSAA_X4;
    return f;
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
    char key[64];
    int val, ver = 1;
    while (std::fscanf(f, "%63s %d", key, &val) == 2) {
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
        else if (!std::strcmp(key, "cfgver"))     ver = val;
    }
    std::fclose(f);
    // ältere Einstellungen: Kantenglättung auf den neuen Stufenwert anheben
    if (ver < 2 && preset >= 1 && preset <= 10) aa = std::max(aa, kPresets[preset - 1][7]);
    return true;
}

void GraphicsSettings::save() const {
    FILE* f = std::fopen(path().c_str(), "w");
    if (!f) return;
    std::fprintf(f, "cfgver 2\npreset %d\nshadows %d\ngrass %d\ngrassRange %d\nterrain %d\nwater %d\nview %d\nclouds %d\naa %d\nvsync %d\n",
                 preset, shadows, grass, grassRange, terrain, water, view, clouds, aa, vsync);
    std::fclose(f);
}

} // namespace wg
