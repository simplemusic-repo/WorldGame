#include "DetailPatch.h"
#include "world/WorldData.h"

#include <algorithm>
#include <cmath>

namespace wg {

namespace {

// ── Gradientenrauschen (2D), deterministisch ─────────────────
inline u32 hash2(i32 x, i32 y) {
    u32 h = (u32)x * 0x8da6b343u ^ (u32)y * 0xd8163841u;
    h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;
    return h;
}
inline f32 grad(i32 x, i32 y, f32 dx, f32 dy) {
    const f32 a = (f32)(hash2(x, y) & 1023u) * (6.2831853f / 1024.f);
    return std::cos(a) * dx + std::sin(a) * dy;
}
inline f32 fade(f32 t) { return t * t * t * (t * (t * 6.f - 15.f) + 10.f); }

f32 noise2(f64 x, f64 y) {          // ca. -0.7 … 0.7
    const f64 fx = std::floor(x), fy = std::floor(y);
    const i32 ix = (i32)(i64)fx, iy = (i32)(i64)fy;
    const f32 dx = (f32)(x - fx), dy = (f32)(y - fy);
    const f32 u = fade(dx), v = fade(dy);
    const f32 a = grad(ix, iy, dx, dy),         b = grad(ix + 1, iy, dx - 1.f, dy);
    const f32 c = grad(ix, iy + 1, dx, dy - 1.f), d = grad(ix + 1, iy + 1, dx - 1.f, dy - 1.f);
    return (a + (b - a) * u) + ((c + (d - c) * u) - (a + (b - a) * u)) * v;
}

} // namespace

f32 groundDetail(f64 x, f64 z) {
    // rollende Hügelwellen (260 m, 90 m) + Buckel (30 m) + Unruhe (9 m, 2,7 m)
    f32 n = noise2(x / 260.0, z / 260.0) * 8.0f
          + noise2(x / 90.0 + 17.3, z / 90.0 - 4.1) * 3.0f
          + noise2(x / 30.0 - 31.7, z / 30.0 + 12.9) * 0.7f
          + noise2(x / 9.0 + 5.5, z / 9.0 + 77.0) * 0.22f
          + noise2(x / 2.7 - 91.1, z / 2.7 + 3.3) * 0.06f;
    return std::max(n * 0.75f + 6.5f, 0.f);   // immer ≥ 0 → liegt über dem groben Gelände
}

glm::vec3 groundTint(f64 x, f64 z, const glm::vec3& base) {
    // fleckige Grüntöne + vereinzelt trockenere, gelbliche Stellen (wie gemalt)
    const f32 a = noise2(x / 45.0 + 101.0, z / 45.0 - 33.0);    // -0.7 … 0.7
    const f32 b = noise2(x / 140.0 - 7.0, z / 140.0 + 55.0);
    const f32 c = noise2(x / 11.0 + 3.0, z / 11.0 + 9.0);
    glm::vec3 col = base * (1.0f + a * 0.22f + c * 0.08f);
    const f32 dry = std::clamp((b - 0.25f) * 2.5f, 0.f, 1.f);
    return col + (glm::vec3(205, 200, 100) - col) * dry * 0.45f;
}

namespace {
inline f32 catmull(f32 p0, f32 p1, f32 p2, f32 p3, f32 t) {
    return p1 + 0.5f * t * (p2 - p0 + t * (2.f * p0 - 5.f * p1 + 4.f * p2 - p3 + t * (3.f * (p1 - p2) + p3 - p0)));
}
// Weich interpolierte Höhe (ohne die Knicke der 1,8-km-Dreiecke)
f32 smoothHeightAt(WorldData& world, f64 lat, f64 lon) {
    const f64 deg = world.info().cellDeg;
    const f64 fr = (90.0 - lat) / deg - 0.5, fc = (lon + 180.0) / deg - 0.5;
    const i64 r = (i64)std::floor(fr), c = (i64)std::floor(fc);
    const f32 v = (f32)(fr - r), u = (f32)(fc - c);
    f32 rows[4];
    for (int i = 0; i < 4; ++i) {
        f32 h[4]; bool w;
        for (int j = 0; j < 4; ++j) world.sample(r - 1 + i, c - 1 + j, h[j], w);
        rows[i] = catmull(h[0], h[1], h[2], h[3], u);
    }
    return catmull(rows[0], rows[1], rows[2], rows[3], v);
}
} // namespace

f32 detailedHeight(WorldData& world, const WorldOrigin& o, f32 x, f32 z, f32 weight, bool* waterOut) {
    f64 lat, lon;
    o.toLatLon({ x, 0.f, z }, lat, lon);
    bool water = false;
    const f32 tri = terrainHeightAt(world, lat, lon, &water) * o.heightScale;
    if (waterOut) *waterOut = water;
    if (water || weight <= 0.f) return tri;
    const f32 sm = smoothHeightAt(world, lat, lon) * o.heightScale;
    return tri + (sm - tri) * weight + groundDetail(x, z) * weight;
}

DetailPatch::~DetailPatch() { release(); }

void DetailPatch::release() {
    if (bgfx::isValid(m_vbh)) bgfx::destroy(m_vbh);
    if (bgfx::isValid(m_ibh)) bgfx::destroy(m_ibh);
    m_vbh = BGFX_INVALID_HANDLE;
    m_ibh = BGFX_INVALID_HANDLE;
    m_center = glm::vec2(1e30f);   // beim nächsten update() neu bauen
}

f32 DetailPatch::fadeWeight(f32 x, f32 z) const {
    const f32 edge = std::min(kHalf - std::abs(x - m_center.x), kHalf - std::abs(z - m_center.y));
    const f32 t = std::clamp(edge / kFade, 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}

glm::vec4 DetailPatch::holeRect() const {
    const f32 h = kHalf - kSpacing * 0.5f;
    return { m_center.x - h, m_center.y - h, m_center.x + h, m_center.y + h };
}

f32 DetailPatch::groundY(f32 x, f32 z, WorldData& world, const WorldOrigin& o) const {
    const bool inside = valid() && std::abs(x - m_center.x) <= kHalf && std::abs(z - m_center.y) <= kHalf;
    return detailedHeight(world, o, x, z, inside ? fadeWeight(x, z) : 0.f, nullptr);
}

void DetailPatch::update(const glm::vec3& focus, WorldData& world, const WorldOrigin& o) {
    const glm::vec2 c(std::round(focus.x / kSpacing) * kSpacing, std::round(focus.z / kSpacing) * kSpacing);
    if (valid() && glm::length(c - m_center) < 150.f) return;
    m_center = c;

    constexpr i32 V = kQuads + 1;
    std::vector<f32> h((size_t)V * V);
    std::vector<u8>  wat((size_t)V * V);
    std::vector<TerrainVertex> verts((size_t)V * V);

    for (i32 i = 0; i < V; ++i)
        for (i32 j = 0; j < V; ++j) {
            const f32 x = c.x - kHalf + j * kSpacing;
            const f32 z = c.y - kHalf + i * kSpacing;
            f64 lat, lon;
            o.toLatLon({ x, 0.f, z }, lat, lon);
            bool water = false;
            const size_t k = (size_t)i * V + j;
            h[k] = detailedHeight(world, o, x, z, fadeWeight(x, z), &water);
            wat[k] = water;
            const f32 hm = h[k] / o.heightScale;   // für Schnee/Fels im Shader

            TerrainVertex& v = verts[k];
            v.x = x; v.y = h[k]; v.z = z;
            v.heightM = hm;
            v.latDeg  = (f32)lat;
            // Farbe wie das grobe Gelände, mit leichten natürlichen Farbtupfern
            glm::vec3 col = terrainColorAt(world, lat, lon);
            if (!water) col = groundTint(x, z, col);
            v.abgr = (water ? 0xFFu << 24 : 0u)
                   | (u32)std::clamp(col.b, 0.f, 255.f) << 16
                   | (u32)std::clamp(col.g, 0.f, 255.f) << 8
                   | (u32)std::clamp(col.r, 0.f, 255.f);
        }

    for (i32 i = 0; i < V; ++i)
        for (i32 j = 0; j < V; ++j) {
            const size_t k = (size_t)i * V + j;
            glm::vec3 n(0, 1, 0);
            if (!wat[k]) {
                const f32 hl = h[(size_t)i * V + std::max(j - 1, 0)], hr = h[(size_t)i * V + std::min(j + 1, V - 1)];
                const f32 hu = h[(size_t)std::max(i - 1, 0) * V + j], hd = h[(size_t)std::min(i + 1, V - 1) * V + j];
                n = glm::normalize(glm::vec3(-(hr - hl) / (2.f * kSpacing), 1.f, -(hd - hu) / (2.f * kSpacing)));
            }
            verts[k].nx = n.x; verts[k].ny = n.y; verts[k].nz = n.z;
        }

    if (bgfx::isValid(m_vbh)) bgfx::destroy(m_vbh);
    m_vbh = bgfx::createVertexBuffer(
        bgfx::copy(verts.data(), (u32)(verts.size() * sizeof(TerrainVertex))), TerrainVertex::layout);

    if (!bgfx::isValid(m_ibh)) {
        std::vector<u16> idx;
        idx.reserve((size_t)kQuads * kQuads * 6);
        for (i32 i = 0; i < kQuads; ++i)
            for (i32 j = 0; j < kQuads; ++j) {
                const u16 a = (u16)(i * V + j), b = (u16)(a + 1), cc = (u16)(a + V), d = (u16)(cc + 1);
                idx.insert(idx.end(), { a, cc, b, b, cc, d });
            }
        m_ibh = bgfx::createIndexBuffer(bgfx::copy(idx.data(), (u32)(idx.size() * sizeof(u16))));
    }
}

void DetailPatch::draw(bgfx::ViewId view, bgfx::ProgramHandle program) const {
    if (!valid()) return;
    bgfx::setVertexBuffer(0, m_vbh);
    bgfx::setIndexBuffer(m_ibh);
    bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_WRITE_Z
                   | BGFX_STATE_DEPTH_TEST_LESS | BGFX_STATE_MSAA);
    bgfx::submit(view, program);
}

} // namespace wg
