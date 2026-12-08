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
GrassStyle styleFor(Vegetation v) {
    switch (v) {
        case Vegetation::Grassland:           return { 7.0f, 0.33f };
        case Vegetation::Savanna:             return { 5.0f, 0.42f };
        case Vegetation::Deciduous:           return { 5.0f, 0.25f };
        case Vegetation::Mixed:               return { 4.0f, 0.24f };
        case Vegetation::OpenWoodland:        return { 4.5f, 0.27f };
        case Vegetation::Mediterranean:       return { 3.5f, 0.23f };
        case Vegetation::TemperateRainforest: return { 4.0f, 0.30f };
        case Vegetation::TropicalRainforest:  return { 3.0f, 0.36f };
        case Vegetation::TropicalDryForest:   return { 3.5f, 0.30f };
        case Vegetation::Conifer:             return { 2.0f, 0.18f };
        case Vegetation::Tundra:              return { 3.0f, 0.11f };
        case Vegetation::DryScrub:            return { 1.5f, 0.21f };
        case Vegetation::Desert:              return { 0.05f, 0.18f };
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
    for (auto& [k, c] : m_chunks) {
        if (bgfx::isValid(c.vb)) bgfx::destroy(c.vb);
        if (bgfx::isValid(c.ib)) bgfx::destroy(c.ib);
    }
    m_chunks.clear();
    m_blades = 0;
}

GrassField::Chunk GrassField::build(i32 cx, i32 cz, WorldData& world, const WorldOrigin& o) const {
    Chunk ch;
    const f32 x0 = cx * kChunk, z0 = cz * kChunk;
    f64 lat, lon;
    o.toLatLon({ x0 + kChunk * 0.5f, 0.f, z0 + kChunk * 0.5f }, lat, lon);
    const GrassStyle st = styleFor(vegetationAt(world, lat, lon));
    if (st.density <= 0.f) return ch;

    const glm::vec3 baseCol = terrainColorAt(world, lat, lon);
    const f32 snow = 5000.f - (f32)std::abs(lat) * 45.f;   // grob: kein Gras weit oben

    Rng rng((u32)(cx * 73856093) ^ (u32)(cz * 19349663) ^ 0x5bd1e995u);
    const i32 tries = (i32)(kChunk * kChunk * st.density * 1.6f);   // ~60 % bleiben stehen

    std::vector<GrassVertex> v;
    std::vector<u16> idx;
    v.reserve((size_t)tries * 5);
    idx.reserve((size_t)tries * 9);

    for (i32 n = 0; n < tries && v.size() + 5 < 65535; ++n) {
        const f32 x = x0 + rng.f() * kChunk, z = z0 + rng.f() * kChunk;
        // Büschel und kahle Stellen: Dichte schwankt natürlich
        const f32 clump = groundDetail(x * 3.1 + 711.0, z * 3.1 - 413.0) / 8.f;   // ~0..1,5
        const f32 keep  = std::clamp(clump * 1.1f - 0.15f, 0.f, 1.f);
        if (rng.f() > keep) continue;

        bool water = false;
        const f32 y = detailedHeight(world, o, x, z, 1.f, &water);
        if (water || y / o.heightScale > snow) continue;

        const f32 seed = rng.f();
        const f32 h    = st.height * (0.55f + 0.9f * rng.f()) * (0.7f + 0.6f * clump);
        const f32 w    = 0.035f + 0.03f * rng.f();
        const f32 yaw  = rng.f() * 6.2831853f;
        const f32 lean = (rng.f() - 0.5f) * 0.5f * h;
        const glm::vec2 side(std::cos(yaw), std::sin(yaw));
        const glm::vec2 fwd(-side.y, side.x);
        const glm::vec3 col = groundTint(x, z, baseCol) * (0.95f + 0.15f * rng.f());
        const u32 c = pack(col);

        auto add = [&](f32 sx, f32 t) {   // sx: -1..1 quer zum Halm, t: 0 Fuß … 1 Spitze
            const f32 width = w * (1.f - t * 0.85f);
            const f32 bend  = lean * t * t;
            v.push_back({ x, y - 0.05f, z,
                          side.x * sx * width + fwd.x * bend, h * t, side.y * sx * width + fwd.y * bend,
                          c, t, seed });
        };
        const u16 b = (u16)v.size();
        add(-1.f, 0.f); add(1.f, 0.f);
        add(-1.f, 0.5f); add(1.f, 0.5f);
        add(0.f, 1.f);
        idx.insert(idx.end(), { b, (u16)(b + 1), (u16)(b + 2), (u16)(b + 2), (u16)(b + 1), (u16)(b + 3),
                                (u16)(b + 2), (u16)(b + 3), (u16)(b + 4) });
        ++ch.blades;
    }
    if (ch.blades == 0) return ch;
    ch.vb = bgfx::createVertexBuffer(bgfx::copy(v.data(), (u32)(v.size() * sizeof(GrassVertex))),
                                     GrassVertex::layout);
    ch.ib = bgfx::createIndexBuffer(bgfx::copy(idx.data(), (u32)(idx.size() * sizeof(u16))));
    return ch;
}

void GrassField::update(const glm::vec3& focus, WorldData& world, const WorldOrigin& o) {
    const i32 fcx = (i32)std::floor(focus.x / kChunk), fcz = (i32)std::floor(focus.z / kChunk);

    // zu weit entfernte Stücke freigeben
    for (auto it = m_chunks.begin(); it != m_chunks.end();) {
        const i32 cx = (i32)(it->first >> 32), cz = (i32)(u32)(it->first & 0xFFFFFFFF);
        if (std::abs(cx - fcx) > kRadius + 1 || std::abs(cz - fcz) > kRadius + 1) {
            if (bgfx::isValid(it->second.vb)) bgfx::destroy(it->second.vb);
            if (bgfx::isValid(it->second.ib)) bgfx::destroy(it->second.ib);
            m_blades -= it->second.blades;
            it = m_chunks.erase(it);
        } else ++it;
    }

    // fehlende Stücke bauen – nah zuerst, höchstens 3 pro Bild (kein Ruckeln)
    i32 built = 0;
    for (i32 r = 0; r <= kRadius && built < 3; ++r)
        for (i32 dz = -r; dz <= r && built < 3; ++dz)
            for (i32 dx = -r; dx <= r && built < 3; ++dx) {
                if (std::max(std::abs(dx), std::abs(dz)) != r) continue;
                const i64 k = key(fcx + dx, fcz + dz);
                if (m_chunks.count(k)) continue;
                Chunk c = build(fcx + dx, fcz + dz, world, o);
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
        bgfx::submit(view, program);
    }
}

} // namespace wg
