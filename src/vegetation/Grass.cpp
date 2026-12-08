#include "renderer/Shaders.h"
#include "Grass.h"
#include "terrain/DetailPatch.h"
#include "world/WorldData.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace wg {

bgfx::VertexLayout GrassVertex::layout;

void GrassVertex::initLayout() {
    layout.begin()
        .add(bgfx::Attrib::Position,  3, bgfx::AttribType::Float)
        .add(bgfx::Attrib::Normal,    3, bgfx::AttribType::Float)
        .add(bgfx::Attrib::Color0,    4, bgfx::AttribType::Uint8, true)
        .add(bgfx::Attrib::TexCoord0, 2, bgfx::AttribType::Float)
        .end();
}

namespace {

// Kleiner, schneller Zufallsgenerator mit festem Startwert je Stück
struct Rng {
    u32 s;
    explicit Rng(u32 seed) : s(seed ? seed : 0x9e3779b9u) {}
    u32 next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    f32 f() { return (f32)(next() & 0xFFFFFF) / (f32)0x1000000; }   // 0..1
};

// Gras je Vegetation: Halme pro m², mittlere Höhe (m)
struct GrassStyle { f32 density, height; };
GrassStyle styleFor(Vegetation v) {   // Büschel (je 3 Halme) pro m², mittlere Höhe (m) – dicht wie in BotW
    switch (v) {
        case Vegetation::Grassland:           return { 20.0f, 0.40f };
        case Vegetation::Savanna:             return { 14.0f, 0.50f };
        case Vegetation::Deciduous:           return { 13.0f, 0.30f };
        case Vegetation::Mixed:               return { 11.0f, 0.28f };
        case Vegetation::OpenWoodland:        return { 13.0f, 0.32f };
        case Vegetation::Mediterranean:       return { 9.0f, 0.26f };
        case Vegetation::TemperateRainforest: return { 11.0f, 0.34f };
        case Vegetation::TropicalRainforest:  return { 9.0f, 0.40f };
        case Vegetation::TropicalDryForest:   return { 10.0f, 0.34f };
        case Vegetation::Conifer:             return { 5.0f, 0.20f };
        case Vegetation::Tundra:              return { 8.0f, 0.12f };
        case Vegetation::DryScrub:            return { 4.0f, 0.24f };
        case Vegetation::Desert:              return { 0.0f, 0.00f };   // Wüste: kein Gras, dafür Steine
        default:                              return { 0.0f, 0.00f };   // Wasser, Eis
    }
}

u32 pack(const glm::vec3& c) {
    auto b = [](f32 v) { return (u32)std::clamp(v, 0.f, 255.f); };
    return 0xFF000000u | b(c.b) << 16 | b(c.g) << 8 | b(c.r);
}

} // namespace

GrassField::~GrassField() { release(); }

void GrassField::release() {
    for (auto& [k, c] : m_chunks) destroy(c);
    m_chunks.clear();
    m_blades = 0;
}

void GrassField::destroy(Chunk& c) {
    if (bgfx::isValid(c.vb)) bgfx::destroy(c.vb);
    if (bgfx::isValid(c.ib)) bgfx::destroy(c.ib);
    c.vb = BGFX_INVALID_HANDLE;
    c.ib = BGFX_INVALID_HANDLE;
}

GrassField::Chunk GrassField::build(i32 cx, i32 cz, i32 lod, WorldData& world, const WorldOrigin& o) const {
    Chunk ch;
    ch.lod = lod;
    const f32 x0 = cx * kChunk, z0 = cz * kChunk;
    f64 lat, lon;
    o.toLatLon({ x0 + kChunk * 0.5f, 0.f, z0 + kChunk * 0.5f }, lat, lon);
    const GrassStyle st = styleFor(vegetationAt(world, lat, lon));
    if (st.density <= 0.f) return ch;

    // BotW-Grün: Bodenfarbe Richtung hell-gelbgrün verschoben
    const glm::vec3 baseCol = glm::mix(terrainColorAt(world, lat, lon), glm::vec3(150, 200, 82), 0.45f);
    const f32 snow = 5000.f - (f32)std::abs(lat) * 45.f;   // grob: kein Gras weit oben
    const f32 waterY = waterLevelAt(world, lat, lon) == kNoWater ? kNoWater
                     : waterLevelAt(world, lat, lon) * o.heightScale;

    static const f32 kLodDensity[3] = { 1.0f, 0.5f, 0.28f };   // passend zu vs_grass.sc
    const i32 bladesPerClump = lod == 2 ? 2 : 3;
    const i32 vertsPerBlade  = lod == 2 ? 3 : 5;

    // Jeder Kandidat bekommt seinen eigenen Zufallsgenerator → in allen
    // Detailstufen liegen dieselben Büschel an denselben Stellen
    // (fern = Teilmenge von nah), der Shader blendet stufenlos aus.
    const u32 chunkSeed = (u32)(cx * 73856093) ^ (u32)(cz * 19349663) ^ 0x5bd1e995u;
    const i32 tries = (i32)(kChunk * kChunk * st.density * 1.3f);

    // Bodenhöhe einmal auf einem feinen Raster (0,5 m) ausrechnen und dann
    // nur noch interpolieren – viel schneller bei dichtem Gras
    constexpr int G = 25;
    const f32 gs = kChunk / (G - 1);
    f32 hgrid[G * G];
    for (int gz = 0; gz < G; ++gz)
        for (int gx = 0; gx < G; ++gx)
            hgrid[gz * G + gx] = detailedHeight(world, o, x0 + gx * gs, z0 + gz * gs, 1.f, nullptr);
    auto heightAt = [&](f32 x, f32 z) {
        const f32 fx = std::clamp((x - x0) / gs, 0.f, G - 1.001f), fz = std::clamp((z - z0) / gs, 0.f, G - 1.001f);
        const int ix = (int)fx, iz = (int)fz;
        const f32 tx = fx - ix, tz = fz - iz;
        const f32 a = hgrid[iz * G + ix], b = hgrid[iz * G + ix + 1], c = hgrid[(iz + 1) * G + ix], d = hgrid[(iz + 1) * G + ix + 1];
        return (a + (b - a) * tx) * (1.f - tz) + (c + (d - c) * tx) * tz;
    };

    std::vector<GrassVertex> v;
    std::vector<u32> idx;
    v.reserve((size_t)(tries * kLodDensity[lod]) * bladesPerClump * vertsPerBlade + 16);
    idx.reserve((size_t)(tries * kLodDensity[lod]) * bladesPerClump * 9 + 16);

    for (i32 n = 0; n < tries; ++n) {
        Rng rng(chunkSeed ^ ((u32)n * 0x9E3779B1u + 0x7F4A7C15u));
        rng.next(); rng.next();
        const f32 x = x0 + rng.f() * kChunk, z = z0 + rng.f() * kChunk;
        const f32 thin = rng.f();                       // Ausdünnwert dieses Büschels
        if (thin >= kLodDensity[lod]) continue;         // in dieser Detailstufe nicht nötig
        // Büschel und lichtere Stellen: Dichte schwankt natürlich
        const f32 clump = groundDetail(x * 3.1 + 711.0, z * 3.1 - 413.0) / 8.f;   // ~0..1,5
        if (rng.f() > std::clamp(clump * 1.1f - 0.1f, 0.f, 1.f)) continue;

        const f32 y = heightAt(x, z);
        if (WorldData::realHeight(y / o.heightScale) > snow) continue;
        if (waterY != kNoWater && y < waterY + 0.05f) continue;   // kein Gras unter Wasser

        const glm::vec3 clumpCol = groundTint(x, z, baseCol);
        const f32 clumpH = st.height * (0.6f + 0.8f * rng.f()) * (0.75f + 0.5f * clump);

        for (i32 b = 0; b < bladesPerClump; ++b) {
            const f32 bx = x + (rng.f() - 0.5f) * 0.12f, bz = z + (rng.f() - 0.5f) * 0.12f;
            const f32 seed = thin;   // Shader blendet nach diesem Wert stufenlos aus
            const f32 h    = clumpH * (0.7f + 0.6f * rng.f());
            const f32 w    = (0.012f + 0.008f * rng.f()) * (lod == 2 ? 1.8f : 1.f);   // schmal
            const f32 yaw  = rng.f() * 6.2831853f;
            const f32 lean = (rng.f() - 0.5f) * 0.6f * h;
            const glm::vec2 side(std::cos(yaw), std::sin(yaw));
            const glm::vec2 fwd(-side.y, side.x);
            const u32 c = pack(clumpCol * (0.92f + 0.18f * rng.f()));

            auto add = [&](f32 sx, f32 t) {   // sx: -1..1 quer zum Halm, t: 0 Fuß … 1 Spitze
                const f32 width = w * (1.f - t * 0.9f);
                const f32 bend  = lean * t * t;
                v.push_back({ bx, y - 0.04f, bz,
                              side.x * sx * width + fwd.x * bend, h * t, side.y * sx * width + fwd.y * bend,
                              c, t, seed });
            };
            const u32 i0 = (u32)v.size();
            if (vertsPerBlade == 5) {
                add(-1.f, 0.f); add(1.f, 0.f); add(-1.f, 0.5f); add(1.f, 0.5f); add(0.f, 1.f);
                idx.insert(idx.end(), { i0, i0 + 1, i0 + 2, i0 + 2, i0 + 1, i0 + 3, i0 + 2, i0 + 3, i0 + 4 });
            } else {
                add(-1.f, 0.f); add(1.f, 0.f); add(0.f, 1.f);
                idx.insert(idx.end(), { i0, i0 + 1, i0 + 2 });
            }
            ++ch.blades;
        }
    }
    if (ch.blades == 0) return ch;
    ch.vb = bgfx::createVertexBuffer(bgfx::copy(v.data(), (u32)(v.size() * sizeof(GrassVertex))),
                                     GrassVertex::layout);
    ch.ib = bgfx::createIndexBuffer(bgfx::copy(idx.data(), (u32)(idx.size() * sizeof(u32))), BGFX_BUFFER_INDEX32);
    return ch;
}

void GrassField::update(const glm::vec3& focus, WorldData& world, const WorldOrigin& o) {
    const i32 fcx = (i32)std::floor(focus.x / kChunk), fcz = (i32)std::floor(focus.z / kChunk);

    // zu weit entfernte Stücke freigeben
    for (auto it = m_chunks.begin(); it != m_chunks.end();) {
        const i32 cx = (i32)(it->first >> 32), cz = (i32)(u32)(it->first & 0xFFFFFFFF);
        if (std::abs(cx - fcx) > kRadius + 1 || std::abs(cz - fcz) > kRadius + 1) {
            m_blades -= it->second.blades;
            destroy(it->second);
            it = m_chunks.erase(it);
        } else ++it;
    }

    // fehlende Stücke bauen bzw. Detailstufe anpassen – nah zuerst,
    // höchstens 3 pro Bild (kein Ruckeln)
    i32 built = 0;
    for (i32 r = 0; r <= kRadius && built < 4; ++r)
        for (i32 dz = -r; dz <= r && built < 4; ++dz)
            for (i32 dx = -r; dx <= r && built < 4; ++dx) {
                if (std::max(std::abs(dx), std::abs(dz)) != r) continue;
                const i64 k = key(fcx + dx, fcz + dz);
                const i32 lod = lodFor(r);
                auto it = m_chunks.find(k);
                if (it != m_chunks.end() && it->second.lod == lod) continue;
                if (it != m_chunks.end()) { m_blades -= it->second.blades; destroy(it->second); }
                Chunk c = build(fcx + dx, fcz + dz, lod, world, o);
                m_blades += c.blades;
                m_chunks[k] = c;
                ++built;
            }
}

void GrassField::draw(bgfx::ViewId view, bgfx::ProgramHandle program) const {
    for (const auto& [k, c] : m_chunks) {
        if (!bgfx::isValid(c.vb)) continue;
        bgfx::setVertexBuffer(0, c.vb);
        bgfx::setIndexBuffer(c.ib);
        bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_WRITE_Z
                       | BGFX_STATE_DEPTH_TEST_LESS | BGFX_STATE_MSAA);
        bindShadowMap();
        bgfx::submit(view, program);
    }
}

} // namespace wg
