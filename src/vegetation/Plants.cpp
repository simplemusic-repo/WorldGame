#include "Plants.h"
#include "renderer/Frustum.h"
#include "renderer/Shaders.h"
#include "terrain/DetailPatch.h"
#include "world/WorldData.h"
#include "vegetation/Trees.h"

#include <SDL.h>
#include <algorithm>
#include <cmath>
#include <vector>

namespace wg {

namespace {

struct Rng {
    u32 s;
    explicit Rng(u32 seed) : s(seed ? seed : 0x9e3779b9u) {}
    u32 next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    f32 f() { return (f32)(next() & 0xFFFFFF) / (f32)0x1000000; }
};
f32 sstep(f32 a, f32 b, f32 x) { const f32 t = std::clamp((x - a) / (b - a), 0.f, 1.f); return t * t * (3.f - 2.f * t); }

// Atlas-Felder (siehe tools/textures_make_plants.py)
//  0–16 Wiesenblumen, 17–31 Kräuter/Grasbüschel, 32–47 Wüste/Steppe, 48–63 Winter
enum class Kind { None, Meadow, Forest, Dry, Winter };

Kind kindAt(const WorldData& world, f64 lat, f64 lon, f32 heightM) {
    const f64 al = std::abs(lat);
    // Schneegrenze wie im Gelände-Shader (grob)
    const f32 snow = al < 30 ? 5000.f - 13.3f * (f32)al : al < 45 ? 4600.f - 113.f * ((f32)al - 30.f)
                   : al < 60 ? 2900.f - 93.f * ((f32)al - 45.f) : 1500.f - 120.f * ((f32)al - 60.f);
    // auf Schnee und Eis wächst nichts – nur am Rand zwischen Erde und Schnee
    if (heightM > snow + 20.f) return Kind::None;
    if (heightM > snow - 180.f) return Kind::Winter;
    switch (vegetationAt(world, lat, lon)) {
        case Vegetation::Ice: return Kind::None;
        case Vegetation::Tundra: return Kind::Winter;
        case Vegetation::Desert: case Vegetation::Savanna: case Vegetation::DryScrub: return Kind::Dry;
        case Vegetation::Conifer: case Vegetation::Mixed: case Vegetation::Deciduous:
        case Vegetation::TemperateRainforest: case Vegetation::TropicalRainforest: return Kind::Forest;
        case Vegetation::Water: return Kind::None;
        default: return Kind::Meadow;
    }
}

} // namespace

PlantField::~PlantField() { release(); }

void PlantField::destroy(Chunk& c) {
    if (bgfx::isValid(c.vb)) bgfx::destroy(c.vb);
    if (bgfx::isValid(c.ib)) bgfx::destroy(c.ib);
    c.vb = BGFX_INVALID_HANDLE; c.ib = BGFX_INVALID_HANDLE;
}

void PlantField::release() {
    for (auto& [k, c] : m_chunks) destroy(c);
    m_chunks.clear();
}

PlantField::Chunk PlantField::build(i32 cx, i32 cz, WorldData& world, const WorldOrigin& o) const {
    Chunk ch;
    const f32 x0 = cx * kChunk, z0 = cz * kChunk;
    f64 lat, lon;
    o.toLatLon({ x0 + kChunk * 0.5f, 0.f, z0 + kChunk * 0.5f }, lat, lon);
    const f32 y0 = detailedHeight(world, o, x0 + kChunk * 0.5f, z0 + kChunk * 0.5f, 1.f, nullptr);
    const Kind kind = kindAt(world, lat, lon, WorldData::realHeight(y0 / o.heightScale));
    if (kind == Kind::None) return ch;
    const f32 wl = waterLevelAt(world, lat, lon);
    const f32 waterY = wl == kNoWater ? kNoWater : wl * o.heightScale;
    const glm::vec3 gnd = terrainColorAt(world, lat, lon) / 255.f;

    // Grunddichte je Landschaft (Pflanzen je m², vor der Gruppierung)
    const Vegetation veg = vegetationAt(world, lat, lon);
    const f32 base = kind == Kind::Meadow ? 0.13f : kind == Kind::Forest ? 0.09f
                   : kind == Kind::Dry ? (veg == Vegetation::Desert ? 0.004f : 0.035f) : 0.03f;
    const i32 tries = (i32)(kChunk * kChunk * base * 5.5f * density);
    std::vector<GrassVertex> v;
    std::vector<u32> idx;
    v.reserve(tries * 8); idx.reserve(tries * 12);
    Rng rng((u32)(cx * 73856093) ^ (u32)(cz * 19349663) ^ 0x71a3f2u);
    // Tümpel in der Nähe (für feuchte Ufer)
    std::vector<Pond> ponds;
    for (i32 gz = (i32)std::floor((z0 - 40.f) / 180.f); gz <= (i32)std::floor((z0 + kChunk + 40.f) / 180.f); ++gz)
        for (i32 gx = (i32)std::floor((x0 - 40.f) / 180.f); gx <= (i32)std::floor((x0 + kChunk + 40.f) / 180.f); ++gx) {
            const Pond pd = pondInCell(world, o, gx, gz);
            if (pd.ok) ponds.push_back(pd);
        }
    for (i32 i = 0; i < tries; ++i) {
        const f32 x = x0 + rng.f() * kChunk, z = z0 + rng.f() * kChunk;
        if (pathAt(x, z) > 0.3f) continue;   // nicht auf Pfaden
        if (pondAt(world, o, x, z)) continue; // nicht im Tümpel
        const f32 y = detailedHeight(world, o, x, z, 1.f, nullptr);
        if (waterY != kNoWater && y < waterY + 0.15f) continue;
        const f32 gx = detailedHeight(world, o, x + 0.6f, z, 1.f, nullptr) - y;
        const f32 gz = detailedHeight(world, o, x, z + 0.6f, 1.f, nullptr) - y;
        if (std::sqrt(gx * gx + gz * gz) > 0.55f) continue;   // nicht an steilen Hängen

        // ── Lebensraum: Pflanzen wachsen dort, wo es zu ihnen passt ──
        // Waldrand (halb offen), Mulden und Ufer (feucht), Fuß von Felsen und
        // kahlen Stellen, Wegränder; auf offener Wiese nur selten ein Grüppchen
        f64 pla, plo;
        o.toLatLon({ x, 0.f, z }, pla, plo);
        const f32 ff   = forestFloorAt(world, pla, plo, x, z);
        const f32 edge = std::clamp(ff * (1.f - ff) * 4.f, 0.f, 1.f);
        const f32 hol  = (detailedHeight(world, o, x + 4.f, z, 1.f, nullptr) + detailedHeight(world, o, x - 4.f, z, 1.f, nullptr)
                        + detailedHeight(world, o, x, z + 4.f, 1.f, nullptr) + detailedHeight(world, o, x, z - 4.f, 1.f, nullptr)) * 0.25f - y;
        f32 wet = sstep(0.05f, 0.45f, hol);                                   // Mulde
        if (waterY != kNoWater) wet = std::max(wet, 1.f - sstep(0.3f, 3.0f, y - waterY));   // Ufer
        for (const Pond& pd : ponds) {
            const f32 d = std::hypot(x - pd.cx, z - pd.cz) - pd.R;
            wet = std::max(wet, 1.f - sstep(0.f, 7.f, d));
        }
        const f32 rp = rockPeekAt(x, z), mb = meadowBareAt(x, z);
        const f32 rockE = std::max(rp * (1.f - rp), mb * (1.f - mb)) * 4.f;   // Rand von Fels und kahlen Flecken
        const f32 pa = pathAt(x, z), pathE = sstep(0.04f, 0.14f, pa) * (1.f - sstep(0.2f, 0.3f, pa));
        const f32 deep = sstep(0.7f, 0.95f, ff);                               // tief im Wald: wenig
        f32 hab = std::max({ edge * 0.95f, wet, rockE * 0.75f, pathE * 0.6f, 0.06f });
        hab *= 1.f - 0.6f * deep;
        if (kind == Kind::Dry || kind == Kind::Winter) hab = std::max(hab, 0.25f);   // karge Länder: Büschel überall verstreut

        // enge Grüppchen einer Sorte; in gutem Lebensraum größer, sonst winzig/selten
        const f32 clumpN = gradientNoise(x / 7.0 + 3.0, z / 7.0 - 11.0) * 0.7f + gradientNoise(x / 2.6 - 7.0, z / 2.6 + 2.0) * 0.3f + 0.5f;
        const f32 thr  = 0.78f - 0.42f * hab;
        const f32 inC  = sstep(thr, thr + 0.12f, clumpN);
        if (rng.f() > inC * (0.35f + 0.65f * hab)) continue;
        const f32 edgeShrink = 0.55f + 0.45f * sstep(thr + 0.05f, thr + 0.2f, clumpN);   // am Rand der Gruppe kleiner

        // Art wählen: in einer Gruppe meist dieselbe Sorte (wie gewachsen)
        const f32 sortN = gradientNoise(x / 9.0 + 41.0, z / 9.0 - 5.0) * 0.5f + 0.5f;
        i32 cell;
        f32 size;
        if (kind == Kind::Meadow || kind == Kind::Forest) {
            // feucht und offen: Blumen; Waldrand, Fels, Wegrand: Kräuter und Büschel
            const f32 flowerP = std::clamp(wet * 0.8f + (1.f - ff) * 0.35f - rockE * 0.3f - edge * 0.25f, 0.05f, 0.85f)
                              * (kind == Kind::Forest ? 0.5f : 1.f);
            const bool flower = (gradientNoise(x / 5.0 - 13.0, z / 5.0 + 29.0) * 0.5f + 0.5f) < flowerP;
            cell = flower ? (i32)(std::clamp(sortN + (rng.f() - 0.5f) * 0.15f, 0.f, 0.999f) * 17.f)
                          : 17 + (i32)(std::clamp(sortN + (rng.f() - 0.5f) * 0.2f, 0.f, 0.999f) * 14.99f);
            size = (flower ? 0.5f + 0.3f * rng.f() : 0.65f + 0.45f * rng.f()) * (0.85f + 0.3f * wet);
        } else if (kind == Kind::Dry) {
            cell = 32 + (i32)(std::clamp(sortN + (rng.f() - 0.5f) * 0.3f, 0.f, 0.999f) * 16.f);
            size = 0.7f + 0.6f * rng.f();
        } else {
            cell = 48 + (i32)(std::clamp(sortN + (rng.f() - 0.5f) * 0.3f, 0.f, 0.999f) * 14.f);
            size = 0.55f + 0.45f * rng.f();
        }
        size *= edgeShrink;
        const f32 u0 = (f32)(cell % 8) / 8.f, v0 = (f32)(cell / 8) / 8.f, du = 1.f / 8.f;
        // Farbe: Bodenfarbe (der Shader färbt damit den Fuß und tönt leicht),
        // Alpha = Helligkeit dieser Pflanze
        const glm::vec3 g = glm::clamp(gnd, glm::vec3(0.f), glm::vec3(1.f));
        const u32 abgr = (u32)(std::clamp(0.45f + 0.35f * rng.f(), 0.f, 1.f) * 255.f) << 24
                       | (u32)(g.b * 255.f) << 16 | (u32)(g.g * 255.f) << 8 | (u32)(g.r * 255.f);
        const f32 rot = rng.f() * 3.1416f;
        for (int q = 0; q < 2; ++q) {   // zwei gekreuzte Karten
            const f32 a = rot + q * 1.5708f;
            const glm::vec3 side(std::cos(a) * size * 0.5f, 0.f, std::sin(a) * size * 0.5f);
            const u32 b = (u32)v.size();
            auto put = [&](glm::vec3 off, f32 uu, f32 vv) {
                v.push_back({ x, y - 0.05f, z, off.x, off.y, off.z, abgr, u0 + uu * du, v0 + vv * du });
            };
            put(-side,                          0.02f, 0.99f);
            put( side,                          0.98f, 0.99f);
            put( side + glm::vec3(0, size, 0),  0.98f, 0.01f);
            put(-side + glm::vec3(0, size, 0),  0.02f, 0.01f);
            idx.insert(idx.end(), { b, b + 1, b + 2, b, b + 2, b + 3 });
        }
    }
    // Seerosen auf Tümpeln, deren Mitte in diesem Stück liegt (flach auf dem Wasser)
    for (i32 gz = (i32)std::floor((z0 - 20.f) / 180.f); gz <= (i32)std::floor((z0 + kChunk + 20.f) / 180.f); ++gz)
        for (i32 gx = (i32)std::floor((x0 - 20.f) / 180.f); gx <= (i32)std::floor((x0 + kChunk + 20.f) / 180.f); ++gx) {
            const Pond pd = pondInCell(world, o, gx, gz);
            if (!pd.ok || pd.cx < x0 || pd.cx >= x0 + kChunk || pd.cz < z0 || pd.cz >= z0 + kChunk) continue;
            Rng pr((u32)(gx * 9973) ^ (u32)(gz * 7919) ^ 0x11ccu);
            const int n = 4 + (int)(pr.f() * 8.f);
            for (int k = 0; k < n; ++k) {
                const f32 a = pr.f() * 6.2831f, r = pd.R * (0.2f + 0.6f * pr.f());
                const f32 x = pd.cx + std::cos(a) * r, z = pd.cz + std::sin(a) * r;
                if (pondShape(pd, x, z) < 0.25f) continue;
                const i32 cell = pr.f() < 0.25f ? 63 : 62;
                const f32 size = 1.0f + 0.7f * pr.f(), rot = pr.f() * 6.2831f;
                const f32 u0 = (f32)(cell % 8) / 8.f, v0 = (f32)(cell / 8) / 8.f, du = 1.f / 8.f;
                const glm::vec3 ax(std::cos(rot) * size * 0.5f, 0.f, std::sin(rot) * size * 0.5f), az(-ax.z, 0.f, ax.x);
                const u32 b = (u32)v.size();
                auto put = [&](glm::vec3 off, f32 uu, f32 vv) {
                    v.push_back({ x, pd.waterY + 0.22f, z, off.x, off.y, off.z, 0xFFFFFFFFu, u0 + uu * du, v0 + vv * du });
                };
                put(-ax - az, 0.02f, 0.99f); put(ax - az, 0.98f, 0.99f); put(ax + az, 0.98f, 0.01f); put(-ax + az, 0.02f, 0.01f);
                idx.insert(idx.end(), { b, b + 1, b + 2, b, b + 2, b + 3, b, b + 2, b + 1, b, b + 3, b + 2 });
            }
        }
    if (idx.empty()) return ch;
    ch.mn = glm::vec3(x0, y0 - 60.f, z0); ch.mx = glm::vec3(x0 + kChunk, y0 + 60.f, z0 + kChunk);
    ch.vb = bgfx::createVertexBuffer(bgfx::copy(v.data(), (u32)(v.size() * sizeof(GrassVertex))), GrassVertex::layout);
    ch.ib = bgfx::createIndexBuffer(bgfx::copy(idx.data(), (u32)(idx.size() * sizeof(u32))), BGFX_BUFFER_INDEX32);
    return ch;
}

void PlantField::update(const glm::vec3& focus, WorldData& world, const WorldOrigin& o) {
    if (density <= 0.f) { release(); return; }
    const i32 fcx = (i32)std::floor(focus.x / kChunk), fcz = (i32)std::floor(focus.z / kChunk);
    for (auto it = m_chunks.begin(); it != m_chunks.end();) {
        const i32 cx = (i32)(it->first >> 32), cz = (i32)(u32)(it->first & 0xFFFFFFFF);
        if (std::abs(cx - fcx) > kRadius + 1 || std::abs(cz - fcz) > kRadius + 1) { destroy(it->second); it = m_chunks.erase(it); }
        else ++it;
    }
    const u64 t0 = SDL_GetPerformanceCounter();
    const f64 limit = 0.0015 * (f64)SDL_GetPerformanceFrequency();
    i32 built = 0;
    for (i32 r = 0; r <= kRadius; ++r)
        for (i32 dz = -r; dz <= r; ++dz)
            for (i32 dx = -r; dx <= r; ++dx) {
                if (std::max(std::abs(dx), std::abs(dz)) != r) continue;
                if (built > 0 && (f64)(SDL_GetPerformanceCounter() - t0) > limit) return;
                const i64 k = key(fcx + dx, fcz + dz);
                if (m_chunks.count(k)) continue;
                m_chunks[k] = build(fcx + dx, fcz + dz, world, o);
                ++built;
            }
}

void PlantField::draw(bgfx::ViewId view, bgfx::ProgramHandle program, bgfx::UniformHandle sampler, bgfx::TextureHandle atlas) const {
    for (const auto& [k, c] : m_chunks) {
        if (!bgfx::isValid(c.vb)) continue;
        if (!cullFrustum().visible(c.mn, c.mx, 2.f)) continue;
        bgfx::setVertexBuffer(0, c.vb);
        bgfx::setIndexBuffer(c.ib);
        bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS | BGFX_STATE_MSAA
                     | BGFX_STATE_BLEND_ALPHA_TO_COVERAGE);
        bindShadowMap();
        bindWear();
        bgfx::setTexture(0, sampler, atlas);
        bgfx::submit(view, program);
    }
}

PondWater::~PondWater() { release(); }
void PondWater::release() {
    for (auto& [k, m] : m_ponds) {
        if (bgfx::isValid(m.vb)) bgfx::destroy(m.vb);
        if (bgfx::isValid(m.ib)) bgfx::destroy(m.ib);
    }
    m_ponds.clear();
}
void PondWater::update(const glm::vec3& focus, WorldData& world, const WorldOrigin& o) {
    if (m_lat0 != o.lat0 || m_lon0 != o.lon0) { release(); m_lat0 = o.lat0; m_lon0 = o.lon0; }
    const i32 fx = (i32)std::floor(focus.x / 180.f), fz = (i32)std::floor(focus.z / 180.f);
    for (auto it = m_ponds.begin(); it != m_ponds.end();) {
        const i32 gx = (i32)(it->first >> 32), gz = (i32)(u32)(it->first & 0xFFFFFFFF);
        if (std::abs(gx - fx) > 3 || std::abs(gz - fz) > 3) {
            if (bgfx::isValid(it->second.vb)) bgfx::destroy(it->second.vb);
            if (bgfx::isValid(it->second.ib)) bgfx::destroy(it->second.ib);
            it = m_ponds.erase(it);
        } else ++it;
    }
    int built = 0;
    for (i32 gz = fz - 2; gz <= fz + 2 && built < 2; ++gz)
        for (i32 gx = fx - 2; gx <= fx + 2 && built < 2; ++gx) {
            const i64 key = ((i64)gx << 32) ^ (u32)gz;
            if (m_ponds.count(key)) continue;
            Mesh& m = m_ponds[key];
            const Pond pd = pondInCell(world, o, gx, gz);
            ++built;
            if (!pd.ok) continue;
            constexpr int RINGS = 8, SEG = 36;
            std::vector<WaterVertex> wv;
            std::vector<u16> idx;
            for (int r = 0; r <= RINGS; ++r)
                for (int s = 0; s < SEG; ++s) {
                    const f32 rad = pd.R * 1.6f * (f32)r / RINGS, a = 6.2831f * s / SEG;
                    const f32 x = pd.cx + std::cos(a) * rad, z = pd.cz + std::sin(a) * rad;
                    const f32 g = detailedHeight(world, o, x, z, 1.f, nullptr);
                    WaterVertex w{};
                    w.x = x; w.z = z;
                    const f32 dep = pd.waterY - g;
                    if (dep > 0.f) { w.y = pd.waterY; w.depth = dep / o.heightScale; }
                    else           { w.y = std::min(g, pd.waterY) - 0.6f; w.depth = 0.f; }   // unter dem Ufer verstecken
                    wv.push_back(w);
                    if (r < RINGS) {
                        const u16 i0 = (u16)(r * SEG + s), i1 = (u16)(r * SEG + (s + 1) % SEG);
                        const u16 j0 = (u16)((r + 1) * SEG + s), j1 = (u16)((r + 1) * SEG + (s + 1) % SEG);
                        idx.insert(idx.end(), { i0, j0, i1, i1, j0, j1 });
                    }
                }
            m.vb = bgfx::createVertexBuffer(bgfx::copy(wv.data(), (u32)(wv.size() * sizeof(WaterVertex))), WaterVertex::layout);
            m.ib = bgfx::createIndexBuffer(bgfx::copy(idx.data(), (u32)(idx.size() * sizeof(u16))));
        }
}
void PondWater::draw(bgfx::ViewId view, bgfx::ProgramHandle program) const {
    for (const auto& [k, m] : m_ponds) {
        if (!bgfx::isValid(m.vb)) continue;
        bgfx::setVertexBuffer(0, m.vb);
        bgfx::setIndexBuffer(m.ib);
        bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_DEPTH_TEST_LESS
                       | BGFX_STATE_BLEND_ALPHA | BGFX_STATE_MSAA);
        bindShadowMap();
        bgfx::submit(view, program);
    }
}

} // namespace wg
