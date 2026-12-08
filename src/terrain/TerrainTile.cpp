#include "TerrainTile.h"
#include "world/WorldData.h"

#include <algorithm>
#include <cmath>

namespace wg {

bgfx::VertexLayout TerrainVertex::layout;
bgfx::VertexLayout WaterVertex::layout;

void WaterVertex::initLayout() {
    layout.begin()
        .add(bgfx::Attrib::Position,  3, bgfx::AttribType::Float)
        .add(bgfx::Attrib::TexCoord0, 2, bgfx::AttribType::Float)
        .add(bgfx::Attrib::TexCoord2, 2, bgfx::AttribType::Float)
        .end();
}

void TerrainVertex::initLayout() {
    layout.begin()
        .add(bgfx::Attrib::Position,  3, bgfx::AttribType::Float)
        .add(bgfx::Attrib::Normal,    3, bgfx::AttribType::Float)
        .add(bgfx::Attrib::Color0,    4, bgfx::AttribType::Uint8, true)
        .add(bgfx::Attrib::TexCoord0, 2, bgfx::AttribType::Float)
        .end();
}

namespace {

constexpr i32 N = TerrainTile::kCells;
constexpr i32 V = N + 1;          // Vertices pro Kante
constexpr i32 G = N + 3;          // Stichproben-Raster inkl. 1 Zelle Rand

// Grundfarben der Klimazonen (BotW-artig, leicht überzeichnet)
const glm::vec3 kClimateColor[(int)Climate::Count] = {
    { 86, 146,  62},   // Ozean (Ersatzfarbe für Küstenland)
    {236, 242, 248},   // Eis
    {168, 170, 132},   // Tundra
    { 52,  98,  66},   // Borealer Wald
    { 86, 146,  62},   // Gemäßigt
    {156, 168,  84},   // Mediterran
    {176, 184, 102},   // Steppe
    {230, 200, 140},   // Wüste
    {196, 176,  92},   // Savanne
    { 34, 112,  50},   // Regenwald
};

// Klimafarbe weich zwischen den 0,25°-Rasterpunkten überblenden
glm::vec3 climateColor(const WorldData& w, f64 lat, f64 lon) {
    const WorldInfo& in = w.info();
    const f64 cdeg = 180.0 / in.climateH;
    const f64 fr = (90.0 - lat) / cdeg - 0.5;
    const f64 fc = (lon + 180.0) / cdeg - 0.5;
    const i64 r0 = (i64)std::floor(fr), c0 = (i64)std::floor(fc);
    const f32 tr = (f32)(fr - r0), tc = (f32)(fc - c0);
    glm::vec3 sum(0.f);
    f32 wsum = 0.f;
    for (int dr = 0; dr <= 1; ++dr)
        for (int dc = 0; dc <= 1; ++dc) {
            const Climate z = w.climateCell(r0 + dr, c0 + dc);
            if (z == Climate::Ocean) continue;
            const f32 wt = (dr ? tr : 1.f - tr) * (dc ? tc : 1.f - tc);
            sum  += kClimateColor[(int)z] * wt;
            wsum += wt;
        }
    return wsum > 1e-4f ? sum / wsum : kClimateColor[(int)Climate::Temperate];
}

} // namespace

// Farben der natürlichen Vegetation (BotW-artig, saftig, leicht überzeichnet)
const glm::vec3 kVegColor[(int)Vegetation::Count] = {
    { 86, 146,  62},   // Wasser (Ersatzfarbe für Ufer)
    {236, 242, 248},   // Eis
    {160, 166, 120},   // Tundra
    { 48,  96,  64},   // Nadelwald
    { 70, 128,  60},   // Mischwald
    { 92, 152,  60},   // Laubwald
    { 40, 110,  62},   // gemäßigter Regenwald
    {150, 162,  80},   // Hartlaub / mediterran
    {150, 184,  88},   // Grasland / Steppe
    {196, 176,  92},   // Savanne
    {176, 160,  96},   // Trockenbusch
    {230, 200, 140},   // Wüste
    { 30, 110,  48},   // tropischer Regenwald
    {120, 150,  64},   // tropischer Trockenwald
    {120, 160,  80},   // lichter Wald
};

Vegetation vegetationAt(const WorldData& w, f64 lat, f64 lon) {
    const WorldInfo& in = w.info();
    if (w.hasVegetation()) {
        const f64 vdeg = 180.0 / in.vegH;
        return w.vegetationCell((i64)std::floor((90.0 - lat) / vdeg), (i64)std::floor((lon + 180.0) / vdeg));
    }
    static const Vegetation fromClimate[(int)Climate::Count] = {
        Vegetation::Water, Vegetation::Ice, Vegetation::Tundra, Vegetation::Conifer,
        Vegetation::Deciduous, Vegetation::Mediterranean, Vegetation::Grassland,
        Vegetation::Desert, Vegetation::Savanna, Vegetation::TropicalRainforest };
    const f64 cdeg = 180.0 / in.climateH;
    const Climate c = w.climateCell((i64)std::floor((90.0 - lat) / cdeg), (i64)std::floor((lon + 180.0) / cdeg));
    return (int)c < (int)Climate::Count ? fromClimate[(int)c] : Vegetation::Grassland;
}

glm::vec3 terrainColorAt(const WorldData& w, f64 lat, f64 lon) {
    if (!w.hasVegetation()) return climateColor(w, lat, lon);
    const WorldInfo& in = w.info();
    const f64 vdeg = 180.0 / in.vegH;
    const f64 fr = (90.0 - lat) / vdeg - 0.5, fc = (lon + 180.0) / vdeg - 0.5;
    const i64 r0 = (i64)std::floor(fr), c0 = (i64)std::floor(fc);
    const f32 tr = (f32)(fr - r0), tc = (f32)(fc - c0);
    glm::vec3 sum(0.f);
    f32 wsum = 0.f;
    for (int dr = 0; dr <= 1; ++dr)
        for (int dc = 0; dc <= 1; ++dc) {
            const Vegetation v = w.vegetationCell(r0 + dr, c0 + dc);
            if (v == Vegetation::Water || (int)v >= (int)Vegetation::Count) continue;
            const f32 wt = (dr ? tr : 1.f - tr) * (dc ? tc : 1.f - tc);
            sum  += kVegColor[(int)v] * wt;
            wsum += wt;
        }
    return wsum > 1e-4f ? sum / wsum : climateColor(w, lat, lon);
}

namespace {

u32 packAbgr(const glm::vec3& rgb, bool water) {
    auto c = [](f32 v) { return (u32)std::clamp(v, 0.f, 255.f); };
    return (water ? 0xFFu : 0x00u) << 24 | c(rgb.b) << 16 | c(rgb.g) << 8 | c(rgb.r);
}

bgfx::IndexBufferHandle g_ibh = BGFX_INVALID_HANDLE;

} // namespace

void sampleGround(WorldData& world, i64 row, i64 col, f32& ground, f32& level, bool& water) {
    f32 h;
    world.sample(row, col, h, water);
    level  = water ? h : kNoWater;
    ground = water ? h - kWaterDepth : h;
}

glm::vec2 flowFromLevels(const f32 l[3][3]) {
    f32 c = l[1][1];
    if (c == kNoWater)                       // Ufer: höchstes Nachbarwasser
        for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) c = std::max(c, l[i][j]);
    if (c == kNoWater) return { 0.f, 0.f };
    glm::vec2 g(0.f);
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) {
            if ((i == 1 && j == 1) || l[i][j] == kNoWater) continue;
            const glm::vec2 d((f32)(j - 1), (f32)(i - 1));      // x = Osten, y = Süden
            g += (c - l[i][j]) * d / glm::dot(d, d);           // Gefälle zu diesem Nachbarn
        }
    const f32 m = glm::length(g);
    if (m < 0.5f) return { 0.f, 0.f };       // ebener Spiegel: See oder Meer
    const f32 speed = std::clamp(0.5f + m * 0.08f, 0.5f, 1.0f) * 1.6f;   // m/s
    return g / m * speed;
}

glm::vec2 waterFlowAt(WorldData& world, f64 lat, f64 lon) {
    const f64 deg = world.info().cellDeg;
    const i64 r = (i64)std::floor((90.0 - lat) / deg), c = (i64)std::floor((lon + 180.0) / deg);
    f32 l[3][3];
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) {
            f32 g; bool w;
            sampleGround(world, r + i - 1, c + j - 1, g, l[i][j], w);
        }
    return flowFromLevels(l);
}

f32 waterLevelAt(WorldData& world, f64 lat, f64 lon) {
    const f64 deg = world.info().cellDeg;
    const i64 r = (i64)std::floor((90.0 - lat) / deg - 0.5), c = (i64)std::floor((lon + 180.0) / deg - 0.5);
    f32 best = kNoWater;
    for (i64 dr = -1; dr <= 2; ++dr)          // 4 × 4 Zellen ringsum: Ufer gehören dazu
        for (i64 dc = -1; dc <= 2; ++dc) {
            f32 g, l; bool w;
            sampleGround(world, r + dr, c + dc, g, l, w);
            if (w) best = std::max(best, l);
        }
    return best;
}

f32 terrainHeightAt(WorldData& world, f64 lat, f64 lon, bool* water) {
    const f64 deg = world.info().cellDeg;
    const f64 fr = (90.0 - lat) / deg - 0.5;     // Vertices liegen auf Zellmitten
    const f64 fc = (lon + 180.0) / deg - 0.5;
    const i64 r = (i64)std::floor(fr), c = (i64)std::floor(fc);
    const f32 v = (f32)(fr - r), u = (f32)(fc - c);   // v nach Süden, u nach Osten
    f32 ha, hb, hc, hd, la, lb, lc, ld; bool wa, wb, wc, wd;
    sampleGround(world, r,     c,     ha, la, wa);   // a ─ b
    sampleGround(world, r,     c + 1, hb, lb, wb);   // │ ╱ │
    sampleGround(world, r + 1, c,     hc, lc, wc);   // c ─ d
    sampleGround(world, r + 1, c + 1, hd, ld, wd);
    if (water) *water = (u + v <= 1.f) ? wa : wd;
    if (u + v <= 1.f) return ha + u * (hb - ha) + v * (hc - ha);
    return hd + (1.f - u) * (hc - hd) + (1.f - v) * (hb - hd);
}

TerrainTile::~TerrainTile() {
    if (bgfx::isValid(m_vbh)) bgfx::destroy(m_vbh);
    if (bgfx::isValid(m_waterVbh)) bgfx::destroy(m_waterVbh);
}

void TerrainTile::build(WorldData& world, const WorldOrigin& o) {
    const f64 deg = world.info().cellDeg;
    const i64 row0 = (i64)m_key.ty * N;
    const i64 col0 = (i64)m_key.tx * N;

    // Höhen + Wasser mit 1 Zelle Rand (für Normalen)
    std::vector<f32> h((size_t)G * G), lvl((size_t)G * G);
    std::vector<u8>  wat((size_t)G * G);
    bool anyWater = false;
    for (i32 i = 0; i < G; ++i)
        for (i32 j = 0; j < G; ++j) {
            f32 g, l; bool wt;
            sampleGround(world, row0 + i - 1, col0 + j - 1, g, l, wt);
            h[(size_t)i * G + j]   = g;
            lvl[(size_t)i * G + j] = l;
            wat[(size_t)i * G + j] = wt;
            anyWater |= wt;
        }

    const f32 s   = o.heightScale;
    const f32 dxm = (f32)(2.0 * deg * o.metersPerDegLon);
    const f32 dzm = (f32)(2.0 * deg * o.metersPerDegLat);

    m_verts.resize((size_t)V * V);
    for (i32 i = 0; i < V; ++i) {
        const f64 lat = world.cellLat(row0 + i);
        for (i32 j = 0; j < V; ++j) {
            const f64 lon = -180.0 + (col0 + j + 0.5) * deg;   // ungewickelt
            const size_t g = (size_t)(i + 1) * G + (j + 1);
            const bool water = wat[g] != 0;
            const f32 hm = h[g];

            const f32 dhdx = (h[g + 1] - h[g - 1]) * s / dxm;
            const f32 dhdz = (h[g + G] - h[g - G]) * s / dzm;   // +z = Süden
            const glm::vec3 n = glm::normalize(glm::vec3(-dhdx, 1.f, -dhdz));

            const glm::vec3 p = o.toLocal(lat, lon, hm);
            TerrainVertex& v = m_verts[(size_t)i * V + j];
            v.x = p.x; v.y = p.y; v.z = p.z;
            v.nx = n.x; v.ny = n.y; v.nz = n.z;
            v.abgr    = packAbgr(terrainColorAt(world, lat, lon), water);
            v.heightM = hm;
            v.latDeg  = (f32)lat;
        }
    }

    // Wasserfläche: Wasserspiegel der Zelle bzw. des Nachbarwassers am Ufer
    if (anyWater) {
        m_waterVerts.resize((size_t)V * V);
        for (i32 i = 0; i < V; ++i)
            for (i32 j = 0; j < V; ++j) {
                const size_t g = (size_t)(i + 1) * G + (j + 1);
                f32 level = lvl[g];
                if (level == kNoWater)
                    for (i32 di = -1; di <= 1; ++di)
                        for (i32 dj = -1; dj <= 1; ++dj)
                            level = std::max(level, lvl[(size_t)(i + 1 + di) * G + (j + 1 + dj)]);
                const TerrainVertex& tv = m_verts[(size_t)i * V + j];
                WaterVertex& w = m_waterVerts[(size_t)i * V + j];
                w.x = tv.x; w.z = tv.z; w.pad = 0.f;
                {
                    f32 l3[3][3];
                    for (i32 di = 0; di < 3; ++di)
                        for (i32 dj = 0; dj < 3; ++dj) l3[di][dj] = lvl[(size_t)(i + di) * G + (j + dj)];
                    const glm::vec2 f = flowFromLevels(l3);
                    w.fx = f.x; w.fz = f.y;
                }
                if (level == kNoWater) { w.y = tv.y - 3.f * s; w.depth = 0.f; }   // unter dem Land verstecken
                else { w.y = level * s; w.depth = std::max(level - h[g], 0.f); }
            }
    }
    m_built = true;
}

void TerrainTile::upload() {
    if (!m_built || bgfx::isValid(m_vbh)) return;
    m_vbh = bgfx::createVertexBuffer(
        bgfx::copy(m_verts.data(), (u32)(m_verts.size() * sizeof(TerrainVertex))),
        TerrainVertex::layout);
    if (!m_waterVerts.empty()) {
        m_waterVbh = bgfx::createVertexBuffer(
            bgfx::copy(m_waterVerts.data(), (u32)(m_waterVerts.size() * sizeof(WaterVertex))),
            WaterVertex::layout);
        m_waterVerts.clear();
        m_waterVerts.shrink_to_fit();
    }
    m_verts.clear();
    m_verts.shrink_to_fit();
}

bgfx::IndexBufferHandle TerrainTile::sharedIndexBuffer() {
    if (!bgfx::isValid(g_ibh)) {
        std::vector<u16> idx;
        idx.reserve((size_t)N * N * 6);
        for (i32 i = 0; i < N; ++i)
            for (i32 j = 0; j < N; ++j) {
                const u16 a = (u16)(i * V + j), b = (u16)(a + 1);
                const u16 c = (u16)(a + V),     d = (u16)(c + 1);
                // Gegen den Uhrzeigersinn von oben gesehen (y nach oben, z = Süden)
                idx.insert(idx.end(), { a, c, b, b, c, d });
            }
        g_ibh = bgfx::createIndexBuffer(bgfx::copy(idx.data(), (u32)(idx.size() * sizeof(u16))));
    }
    return g_ibh;
}

void TerrainTile::destroyShared() {
    if (bgfx::isValid(g_ibh)) { bgfx::destroy(g_ibh); g_ibh = BGFX_INVALID_HANDLE; }
}

} // namespace wg
