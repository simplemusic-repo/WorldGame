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
        .add(bgfx::Attrib::TexCoord2, 2, bgfx::AttribType::Float)
        .end();
}

namespace {

constexpr i32 N = TerrainTile::kCells;
constexpr i32 S = TerrainTile::kSub;   // Unterteilung je Zelle (weiche Hügel statt 1,8-km-Dreiecke)
constexpr i32 Q = N * S;               // Vierecke pro Kante
constexpr i32 V = Q + 1;               // Vertices pro Kante
constexpr i32 B = 2;                   // Rand in Zellen (für die weiche Interpolation)
constexpr i32 G = N + 1 + 2 * B;       // Stichproben-Raster inkl. Rand

inline f32 catmullRom(f32 p0, f32 p1, f32 p2, f32 p3, f32 t) {
    return p1 + 0.5f * t * (p2 - p0 + t * (2.f * p0 - 5.f * p1 + 4.f * p2 - p3 + t * (3.f * (p1 - p2) + p3 - p0)));
}

// Grundfarben der Klimazonen (BotW-artig, leicht überzeichnet)
const glm::vec3 kClimateColor[(int)Climate::Count] = {
    { 86, 146,  62},   // Ozean (Ersatzfarbe für Küstenland)
    {236, 242, 248},   // Eis
    {168, 170, 132},   // Tundra
    { 52,  98,  66},   // Borealer Wald
    { 86, 146,  62},   // Gemäßigt
    {156, 168,  84},   // Mediterran
    {176, 184, 102},   // Steppe
    {214, 194, 162},   // Wüste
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
    { 60, 118,  66},   // Nadelwald
    { 86, 146,  62},   // Mischwald
    {106, 168,  64},   // Laubwald
    { 54, 130,  66},   // gemäßigter Regenwald
    {150, 162,  80},   // Hartlaub / mediterran
    {136, 188,  74},   // Grasland / Steppe
    {196, 176,  92},   // Savanne
    {176, 160,  96},   // Trockenbusch
    {214, 194, 162},   // Wüste
    { 40, 128,  56},   // tropischer Regenwald
    {120, 150,  64},   // tropischer Trockenwald
    {118, 174,  70},   // lichter Wald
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

u32 shoreAlpha(f32 depthM) {
    const f32 a = std::clamp(0.5f + depthM * 0.25f, 0.f, 1.f);
    return (u32)(a * 255.f + 0.5f) << 24;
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
    // Flüsse und Seen: tiefes Bett, damit das Wasser nach dem Glätten der
    // Hänge sichtbar bleibt (statt nur als dünne Linie)
    ground = water ? h - kRiverDepth : h;
    // Meer: echter Meeresgrund (flach am Strand, tief draußen)
    if (water && h == 0.f && world.hasOceanDepth()) {
        const f32 d = world.oceanDepth(row, col);
        if (d > 0.f) ground = -std::max(d, 0.6f);
    }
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
    // eigene Zelle, sonst der NIEDRIGSTE Wasserspiegel ringsum: an Flüssen im
    // Gebirge läge der höchste (oberhalb) sonst als Wasserfläche über dem Hang
    const f64 deg = world.info().cellDeg;
    const i64 r = (i64)std::floor((90.0 - lat) / deg), c = (i64)std::floor((lon + 180.0) / deg);
    f32 g, l; bool w;
    sampleGround(world, r, c, g, l, w);
    if (w) return l;
    f32 best = kNoWater;
    for (i64 dr = -1; dr <= 1; ++dr)
        for (i64 dc = -1; dc <= 1; ++dc) {
            sampleGround(world, r + dr, c + dc, g, l, w);
            if (w) best = best == kNoWater ? l : std::min(best, l);
        }
    // Meer reicht weiter: der geglättete Boden (4×4 Zellen) sinkt bis zu zwei
    // Zellen vor der Küste unter null. Ohne Meeresspiegel dort entstünden
    // trockene Senken mit geraden Zellkanten (Treppen in der Karte).
    if (best == kNoWater)
        for (i64 dr = -2; dr <= 2; ++dr)
            for (i64 dc = -2; dc <= 2; ++dc) {
                if (std::abs(dr) < 2 && std::abs(dc) < 2) continue;
                sampleGround(world, r + dr, c + dc, g, l, w);
                if (w && l == 0.f) return 0.f;
            }
    return best;
}

f32 cellHeightAt(WorldData& world, f64 lat, f64 lon, bool* water) {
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

// Weiche Höhe an einer (gebrochenen) Zellkoordinate: Catmull-Rom über 4×4 Zellen
f32 mesaAt(const WorldData& world, f64 lat, f64 lon);   // DetailPatch.cpp

f32 smoothCellHeight(WorldData& world, f64 fr, f64 fc) {
    const i64 r = (i64)std::floor(fr), c = (i64)std::floor(fc);
    const f32 v = (f32)(fr - r), u = (f32)(fc - c);
    f32 rows[4];
    for (int i = 0; i < 4; ++i) {
        f32 h[4], l; bool w;
        for (int j = 0; j < 4; ++j) sampleGround(world, r - 1 + i, c - 1 + j, h[j], l, w);
        rows[i] = catmullRom(h[0], h[1], h[2], h[3], u);
    }
    const f64 deg = world.info().cellDeg;
    return catmullRom(rows[0], rows[1], rows[2], rows[3], v) + mesaAt(world, 90.0 - (fr + 0.5) * deg, -180.0 + (fc + 0.5) * deg);
}

// Exakt die Oberfläche der Gelände-Kacheln (weiche Punkte im 1/S-Raster, dazwischen Dreiecke)
f32 terrainHeightAt(WorldData& world, f64 lat, f64 lon, bool* water) {
    const f64 deg = world.info().cellDeg;
    const f64 fr = ((90.0 - lat) / deg - 0.5) * S, fc = ((lon + 180.0) / deg - 0.5) * S;
    const f64 r = std::floor(fr), c = std::floor(fc);
    const f32 v = (f32)(fr - r), u = (f32)(fc - c);
    const f32 ha = smoothCellHeight(world, r / S, c / S), hb = smoothCellHeight(world, r / S, (c + 1) / S);
    const f32 hc = smoothCellHeight(world, (r + 1) / S, c / S), hd = smoothCellHeight(world, (r + 1) / S, (c + 1) / S);
    if (water) {
        f32 g, l; bool w;
        sampleGround(world, (i64)std::floor(fr / S + 0.5), (i64)std::floor(fc / S + 0.5), g, l, w);
        *water = w;
    }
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

    // Zellhöhen + Wasser mit B Zellen Rand
    std::vector<f32> h((size_t)G * G), lvl((size_t)G * G);
    std::vector<u8>  wat((size_t)G * G);
    bool anyWater = false;
    for (i32 i = 0; i < G; ++i)
        for (i32 j = 0; j < G; ++j) {
            f32 g, l; bool wt;
            sampleGround(world, row0 + i - B, col0 + j - B, g, l, wt);
            h[(size_t)i * G + j]   = g;
            lvl[(size_t)i * G + j] = l;
            wat[(size_t)i * G + j] = wt;
            anyWater |= (i >= B && i <= N + B && j >= B && j <= N + B && wt);
        }
    auto cellH = [&](i32 ci, i32 cj) { return h[(size_t)(ci + B) * G + (cj + B)]; };
    auto cellL = [&](i32 ci, i32 cj) { return lvl[(size_t)(std::clamp(ci, -B, N + B) + B) * G + (std::clamp(cj, -B, N + B) + B)]; };
    // weiche Höhe an gebrochener Zellkoordinate (relativ zu row0/col0)
    auto smoothAt = [&](f32 fr, f32 fc) {
        const f32 mesa = mesaAt(world, 90.0 - (row0 + fr + 0.5) * deg, -180.0 + (col0 + fc + 0.5) * deg);
        const i32 r = (i32)std::floor(fr), c = (i32)std::floor(fc);
        const f32 v = fr - r, u = fc - c;
        f32 rows[4];
        for (int i = 0; i < 4; ++i) {
            const i32 ri = std::clamp(r - 1 + i, -B, N + B);
            rows[i] = catmullRom(cellH(ri, std::clamp(c - 1, -B, N + B)), cellH(ri, std::clamp(c, -B, N + B)),
                                 cellH(ri, std::clamp(c + 1, -B, N + B)), cellH(ri, std::clamp(c + 2, -B, N + B)), u);
        }
        return catmullRom(rows[0], rows[1], rows[2], rows[3], v) + mesa;
    };

    const f32 s   = o.heightScale;
    const f32 step = 1.f / S;
    const f32 dxm = (f32)(2.0 * deg / S * o.metersPerDegLon);
    const f32 dzm = (f32)(2.0 * deg / S * o.metersPerDegLat);

    m_verts.resize((size_t)V * V);
    std::vector<f32> vh((size_t)V * V);
    for (i32 i = 0; i < V; ++i) {
        const f32 fr = i * step;
        const f64 lat = 90.0 - (row0 + fr + 0.5) * deg;
        for (i32 j = 0; j < V; ++j) {
            const f32 fc = j * step;
            const f64 lon = -180.0 + (col0 + fc + 0.5) * deg;   // ungewickelt
            const f32 hm = smoothAt(fr, fc);
            vh[(size_t)i * V + j] = hm;
            const i32 ni = (i32)std::lround(fr), nj = (i32)std::lround(fc);   // nächste Zelle
            const bool water = wat[(size_t)(ni + B) * G + (nj + B)] != 0;

            const f32 dhdx = (smoothAt(fr, fc + step) - smoothAt(fr, fc - step)) * s / dxm;
            const f32 dhdz = (smoothAt(fr + step, fc) - smoothAt(fr - step, fc)) * s / dzm;   // +z = Süden
            const glm::vec3 n = glm::normalize(glm::vec3(-dhdx, 1.f, -dhdz));

            const glm::vec3 p = o.toLocal(lat, lon, hm);
            TerrainVertex& v = m_verts[(size_t)i * V + j];
            v.x = p.x; v.y = p.y; v.z = p.z;
            v.nx = n.x; v.ny = n.y; v.nz = n.z;
            v.abgr    = packAbgr(terrainColorAt(world, lat, lon), water);
            v.heightM = WorldData::realHeight(hm);   // echte Meter für Schnee/Fels
            v.latDeg  = (f32)lat;
        }
    }

    // Wasserfläche: Spiegel der nächsten Zelle bzw. des Nachbarwassers am Ufer.
    // Punkte ohne Wasser in der Nähe liegen IMMER unter dem benachbarten
    // Wasserspiegel und unter dem Land → keine Splitter am Hang.
    if (anyWater) {
        m_waterVerts.resize((size_t)V * V);
        std::vector<f32> lv((size_t)V * V, kNoWater);
        for (i32 i = 0; i < V; ++i)
            for (i32 j = 0; j < V; ++j) {
                const i32 ni = (i32)std::lround(i * step), nj = (i32)std::lround(j * step);
                f32 level = cellL(ni, nj);
                if (level == kNoWater)   // Ufer: niedrigster Nachbarspiegel (nie über dem Hang)
                    for (i32 di = -1; di <= 1; ++di)
                        for (i32 dj = -1; dj <= 1; ++dj) {
                            const f32 l = cellL(ni + di, nj + dj);
                            if (l != kNoWater) level = level == kNoWater ? l : std::min(level, l);
                        }
                if (level == kNoWater)   // Meer reicht zwei Zellen weit (wie waterLevelAt)
                    for (i32 di = -2; di <= 2 && level == kNoWater; ++di)
                        for (i32 dj = -2; dj <= 2; ++dj)
                            if (cellL(ni + di, nj + dj) == 0.f) { level = 0.f; break; }
                lv[(size_t)i * V + j] = level;
                WaterVertex& w = m_waterVerts[(size_t)i * V + j];
                f32 l3[3][3];
                for (i32 di = 0; di < 3; ++di)
                    for (i32 dj = 0; dj < 3; ++dj) l3[di][dj] = cellL(ni + di - 1, nj + dj - 1);
                const glm::vec2 f = flowFromLevels(l3);
                w.fx = f.x; w.fz = f.y;
            }
        // Wasser liegt IMMER waagerecht: springt der Spiegel zwischen Nachbarpunkten
        // stärker als ~2 % Gefälle, dort keine (schräge) Wasserfläche
        {
            const f32 spacing = std::max(1.f, std::abs(m_verts[1].x - m_verts[0].x) + std::abs(m_verts[1].z - m_verts[0].z));
            const f32 maxStep = std::max(1.5f * s, spacing * 0.02f);
            std::vector<u8> steep(lv.size(), 0);
            for (i32 i = 0; i < V; ++i)
                for (i32 j = 0; j < V; ++j) {
                    const size_t k = (size_t)i * V + j;
                    if (lv[k] == kNoWater || lv[k] == 0.f) continue;   // Meer ist immer flach
                    const i32 nb[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
                    for (const auto& d : nb) {
                        const i32 ii = i + d[0], jj = j + d[1];
                        if (ii < 0 || jj < 0 || ii >= V || jj >= V) continue;
                        const size_t n = (size_t)ii * V + jj;
                        if (lv[n] != kNoWater && std::abs(lv[n] - lv[k]) * s > maxStep) { steep[k] = 1; break; }
                    }
                }
            for (size_t k = 0; k < lv.size(); ++k) if (steep[k]) lv[k] = kNoWater;
        }
        for (i32 i = 0; i < V; ++i)
            for (i32 j = 0; j < V; ++j) {
                const size_t k = (size_t)i * V + j;
                const TerrainVertex& tv = m_verts[k];
                WaterVertex& w = m_waterVerts[k];
                w.x = tv.x; w.z = tv.z; w.pad = 0.f;
                const f32 level = lv[k];
                if (level != kNoWater) {
                    w.y = level * s; w.depth = std::max(level - vh[k], 0.f);
                    m_verts[k].abgr = (m_verts[k].abgr & 0x00FFFFFFu) | shoreAlpha(level - vh[k]);
                    continue;
                }
                f32 nearL = 1e30f;   // niedrigster Wasserspiegel der Nachbarpunkte
                for (i32 di = -1; di <= 1; ++di)
                    for (i32 dj = -1; dj <= 1; ++dj) {
                        const i32 ii = i + di, jj = j + dj;
                        if (ii < 0 || jj < 0 || ii >= V || jj >= V) continue;
                        const f32 l = lv[(size_t)ii * V + jj];
                        if (l != kNoWater) nearL = std::min(nearL, l * s);
                    }
                w.y = std::min(tv.y, nearL) - 25.f * s;
                w.depth = 0.f;
                m_verts[k].abgr = (m_verts[k].abgr & 0x00FFFFFFu)
                                | (nearL < 1e29f ? shoreAlpha(nearL / s - vh[k]) : 0u);
            }
    }
    // Umriss: Gelände und Wasser zusammen
    boundsMin = glm::vec3(1e30f); boundsMax = glm::vec3(-1e30f);
    for (const auto& v : m_verts) { boundsMin = glm::min(boundsMin, glm::vec3(v.x, v.y, v.z)); boundsMax = glm::max(boundsMax, glm::vec3(v.x, v.y, v.z)); }
    for (const auto& w : m_waterVerts) { boundsMin.y = std::min(boundsMin.y, w.y); boundsMax.y = std::max(boundsMax.y, w.y); }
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
        idx.reserve((size_t)Q * Q * 6);
        for (i32 i = 0; i < Q; ++i)
            for (i32 j = 0; j < Q; ++j) {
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
