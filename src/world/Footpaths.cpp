#include "world/Footpaths.h"
#include "renderer/Shaders.h"

#include <SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace wg {

namespace {
std::string pathFile() {
    char* base = SDL_GetPrefPath("WorldGame", "WorldGame");
    std::string p = base ? std::string(base) + "pfade.bin" : std::string("pfade.bin");
    if (base) SDL_free(base);
    return p;
}
i64 floorDiv(i64 a, i64 b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
} // namespace

Footpaths::~Footpaths() { release(); }

void Footpaths::release() {
    if (m_dirty) save();
    if (bgfx::isValid(m_tex)) bgfx::destroy(m_tex);
    if (bgfx::isValid(m_sampler)) bgfx::destroy(m_sampler);
    m_tex = BGFX_INVALID_HANDLE; m_sampler = BGFX_INVALID_HANDLE;
    m_texOrigin = glm::vec2(1e30f);
}

// Felder an der Erde festgemacht: 1 m nord-süd, ostwärts 1 m (je Breitengrad-Band gleich breit)
void Footpaths::cellOf(f64 lat, f64 lon, i64& cx, i64& cz) {
    const f64 band = std::floor(lat) + 0.5;
    const f64 mLon = 111320.0 * std::cos(band * 3.14159265358979 / 180.0);
    cx = (i64)std::floor(lon * mLon);
    cz = (i64)std::floor(-lat * 111320.0);
}

u8 Footpaths::countAt(i64 cx, i64 cz) const {
    const auto it = m_tiles.find(tileKey(floorDiv(cx, kTile), floorDiv(cz, kTile)));
    if (it == m_tiles.end()) return 0;
    const i64 lx = cx - floorDiv(cx, kTile) * kTile, lz = cz - floorDiv(cz, kTile) * kTile;
    const size_t i = (size_t)(lz * kTile + lx);
    return (u8)std::min<u32>((u32)it->second.week[i] + it->second.perm[i], kFull);
}

void Footpaths::add(i64 cx, i64 cz) {
    Tile& t = m_tiles[tileKey(floorDiv(cx, kTile), floorDiv(cz, kTile))];
    const i64 lx = cx - floorDiv(cx, kTile) * kTile, lz = cz - floorDiv(cz, kTile) * kTile;
    const size_t i = (size_t)(lz * kTile + lx);
    if ((u32)t.week[i] + t.perm[i] < kFull) { ++t.week[i]; ++t.version; m_dirty = true; m_texDirty = true; }
}

void Footpaths::step(f64 lat, f64 lon, f32 dt) {
    // Fußabdruck ~1,5 m breit: alle Felder, deren Mitte nah an der Figur liegt.
    // Jede Stelle zählt nur einmal je Überquerung (Stehenbleiben zählt nicht).
    const f64 band = std::floor(lat) + 0.5;
    const f64 mLon = 111320.0 * std::cos(band * 3.14159265358979 / 180.0);
    const f64 fx = lon * mLon, fz = -lat * 111320.0;
    const i64 cx = (i64)std::floor(fx), cz = (i64)std::floor(fz);
    for (i64 dz = -2; dz <= 2; ++dz)
        for (i64 dx = -2; dx <= 2; ++dx) {
            const f64 ddx = (f64)(cx + dx) + 0.5 - fx, ddz = (f64)(cz + dz) + 0.5 - fz;
            if (ddx * ddx + ddz * ddz > 0.95 * 0.95) continue;
            const i64 key = ((cx + dx) << 32) ^ ((cz + dz) & 0xFFFFFFFF);
            if (std::find(m_recent.begin(), m_recent.end(), key) != m_recent.end()) continue;
            m_recent[(size_t)m_recentPos] = key;
            m_recentPos = (m_recentPos + 1) % (int)m_recent.size();
            add(cx + dx, cz + dz);
        }
    // ungenutzte dauerhafte Pfade wachsen sehr langsam wieder zu (alle 2 h Spielzeit
    // eine Stufe, nur wo in dieser Woche niemand gelaufen ist)
    m_decayTimer += dt;
    if (m_decayTimer > 7200.f) {
        m_decayTimer = 0.f;
        for (auto it = m_tiles.begin(); it != m_tiles.end();) {
            bool any = false;
            Tile& t = it->second;
            for (size_t i = 0; i < t.perm.size(); ++i) {
                if (t.perm[i] && !t.week[i]) --t.perm[i];
                any |= t.perm[i] > 0 || t.week[i] > 0;
            }
            ++t.version;
            if (!any) it = m_tiles.erase(it); else ++it;
        }
        m_dirty = m_texDirty = true;
    }
    m_saveTimer += dt;
    if (m_dirty && m_saveTimer > 60.f) { m_saveTimer = 0.f; save(); }
}

void Footpaths::update(const glm::vec3& focus, const WorldOrigin& origin, f32 dt) {
    if (!bgfx::isValid(m_tex)) {
        m_tex = bgfx::createTexture2D(kTex, kTex, false, 1, bgfx::TextureFormat::R8,
                                      BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
        m_sampler = bgfx::createUniform("s_wearTex", bgfx::UniformType::Sampler);
        setWearTexture(m_sampler, m_tex);
        m_texData.assign((size_t)kTex * kTex, 0);
        m_texDirty = true;
    }
    const glm::vec2 o(std::floor(focus.x / 32.f) * 32.f - kTex * 0.5f, std::floor(focus.z / 32.f) * 32.f - kTex * 0.5f);
    m_texTimer += dt;
    const bool moved = o != m_texOrigin;
    if (!moved && !(m_texDirty && m_texTimer > 0.25f)) return;
    m_texTimer = 0.f; m_texDirty = false; m_texOrigin = o;
    if (m_tiles.empty()) std::fill(m_texData.begin(), m_texData.end(), (u8)0);
    else
        for (int j = 0; j < kTex; ++j)
            for (int i = 0; i < kTex; ++i) {
                f64 lat, lon;
                origin.toLatLon({ o.x + i + 0.5f, 0.f, o.y + j + 0.5f }, lat, lon);
                i64 cx, cz;
                cellOf(lat, lon, cx, cz);
                m_texData[(size_t)j * kTex + i] = (u8)((u32)countAt(cx, cz) * 255u / kFull);
            }
    // weich machen (2× 3er-Glättung): keine Treppen am 1-m-Raster
    if (!m_tiles.empty()) {
        std::vector<u8> tmp(m_texData.size());
        for (int pass = 0; pass < 3; ++pass) {   // breiter, weicher Rand
            for (int j = 0; j < kTex; ++j)
                for (int i = 0; i < kTex; ++i) {
                    const int a = m_texData[(size_t)j * kTex + std::max(i - 1, 0)], b = m_texData[(size_t)j * kTex + i],
                              c = m_texData[(size_t)j * kTex + std::min(i + 1, kTex - 1)];
                    tmp[(size_t)j * kTex + i] = (u8)((a + 2 * b + c + 2) / 4);
                }
            for (int j = 0; j < kTex; ++j)
                for (int i = 0; i < kTex; ++i) {
                    const int a = tmp[(size_t)std::max(j - 1, 0) * kTex + i], b = tmp[(size_t)j * kTex + i],
                              c = tmp[(size_t)std::min(j + 1, kTex - 1) * kTex + i];
                    m_texData[(size_t)j * kTex + i] = (u8)std::min(255, (a + 2 * b + c + 2) / 4 * 5 / 4);   // Mitte bleibt voll
                }
        }
    }
    bgfx::updateTexture2D(m_tex, 0, 0, 0, 0, kTex, kTex, bgfx::copy(m_texData.data(), (u32)m_texData.size()));
}

void Footpaths::bind() const {
    if (bgfx::isValid(m_tex)) bgfx::setTexture(11, m_sampler, m_tex);
}

glm::vec4 Footpaths::rect() const {
    return bgfx::isValid(m_tex) ? glm::vec4(m_texOrigin.x, m_texOrigin.y, 1.f / kTex, 1.f) : glm::vec4(0.f);
}

void Footpaths::newCycle(u32 cycle) {
    m_cycle = cycle;
    for (auto& [k, t] : m_tiles) {
        for (size_t i = 0; i < t.week.size(); ++i) {
            t.perm[i] = (u8)std::min<u32>((u32)t.perm[i] + t.week[i], kFull);
            t.week[i] = 0;
        }
        ++t.version;
    }
    m_dirty = m_texDirty = true;
}

void Footpaths::mergeArea(f64 lat0, f64 lon0, f64 lat1, f64 lon1) {
    i64 ax, az, bx, bz;
    cellOf(std::min(lat0, lat1), std::min(lon0, lon1), ax, bz);
    cellOf(std::max(lat0, lat1), std::max(lon0, lon1), bx, az);
    for (auto& [key, t] : m_tiles) {
        const i64 tx = key >> 32, tz = (i64)(i32)(key & 0xFFFFFFFF);
        for (int lz = 0; lz < kTile; ++lz)
            for (int lx = 0; lx < kTile; ++lx) {
                const i64 cx = tx * kTile + lx, cz = tz * kTile + lz;
                if (cx < ax || cx > bx || cz < az || cz > bz) continue;
                const size_t i = (size_t)(lz * kTile + lx);
                t.perm[i] = (u8)std::min<u32>((u32)t.perm[i] + t.week[i], kFull);
                t.week[i] = 0;
            }
        ++t.version;
    }
    m_dirty = m_texDirty = true;
}

bool Footpaths::load() {
    FILE* f = std::fopen(pathFile().c_str(), "rb");
    if (!f) return false;
    char magic[4];
    u32 cycle = 0, n = 0;
    bool ok = std::fread(magic, 1, 4, f) == 4 && std::memcmp(magic, "WGP2", 4) == 0
           && std::fread(&cycle, 4, 1, f) == 1 && std::fread(&n, 4, 1, f) == 1;
    if (ok) {
        m_cycle = cycle;
        for (u32 k = 0; k < n && ok; ++k) {
            i64 key; Tile t;
            ok = std::fread(&key, 8, 1, f) == 1 && std::fread(&t.version, 4, 1, f) == 1
              && std::fread(t.week.data(), 1, t.week.size(), f) == t.week.size()
              && std::fread(t.perm.data(), 1, t.perm.size(), f) == t.perm.size();
            if (ok) m_tiles[key] = t;
        }
    }
    std::fclose(f);
    m_texDirty = true;
    return ok;
}

void Footpaths::save() {
    const std::string p = pathFile(), tmp = p + ".neu";
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) return;
    const u32 n = (u32)m_tiles.size();
    std::fwrite("WGP2", 1, 4, f);
    std::fwrite(&m_cycle, 4, 1, f);
    std::fwrite(&n, 4, 1, f);
    for (const auto& [key, t] : m_tiles) {
        std::fwrite(&key, 8, 1, f); std::fwrite(&t.version, 4, 1, f);
        std::fwrite(t.week.data(), 1, t.week.size(), f); std::fwrite(t.perm.data(), 1, t.perm.size(), f);
    }
    std::fclose(f);
    std::remove(p.c_str());
    std::rename(tmp.c_str(), p.c_str());
    m_dirty = false;
}

} // namespace wg
