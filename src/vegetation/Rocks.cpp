#include "Rocks.h"
#include "terrain/DetailPatch.h"
#include "world/WorldData.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace wg {

bgfx::VertexLayout RockVertex::layout;

void RockVertex::initLayout() {
    layout.begin()
        .add(bgfx::Attrib::Position,  3, bgfx::AttribType::Float)
        .add(bgfx::Attrib::Normal,    3, bgfx::AttribType::Float)
        .add(bgfx::Attrib::Color0,    4, bgfx::AttribType::Uint8, true)
        .add(bgfx::Attrib::TexCoord1, 3, bgfx::AttribType::Float)
        .end();
}

namespace {

constexpr f32 kPi = 3.14159265358979f;

struct Rng {
    u32 s;
    explicit Rng(u32 seed) : s(seed ? seed : 0x9e3779b9u) {}
    u32 next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    f32 f() { return (f32)(next() & 0xFFFFFF) / (f32)0x1000000; }
};

// Steine pro m²: klein, groß; Farbton
struct RockStyle { f32 small, big; bool sandstone; };
RockStyle styleFor(Vegetation v) {
    switch (v) {
        case Vegetation::Desert:      return { 0.020f,  0.0015f,  true  };
        case Vegetation::DryScrub:    return { 0.010f,  0.0008f,  true  };
        case Vegetation::Savanna:     return { 0.003f,  0.0003f,  true  };
        case Vegetation::Mediterranean: return { 0.004f, 0.0004f, false };
        case Vegetation::Tundra:      return { 0.006f,  0.0006f,  false };
        case Vegetation::Ice:         return { 0.0f,    0.0f,     false };
        case Vegetation::Water:       return { 0.0f,    0.0f,     false };
        default:                      return { 0.0015f, 0.00015f, false };   // Wiesen, Wälder: selten
    }
}

u32 pack(const glm::vec3& c) {
    auto b = [](f32 v) { return (u32)std::clamp(v * 255.f + 0.5f, 0.f, 255.f); };
    return 0xFF000000u | b(c.b) << 16 | b(c.g) << 8 | b(c.r);
}

// Ein Stein: verformte Kugel (Höcker + abgeflachte Seiten), etwas eingesunken
void addRock(std::vector<RockVertex>& v, std::vector<u16>& idx, Rng& rng,
             const glm::vec3& base, f32 size, const glm::vec3& col) {
    constexpr int R = 7, S = 10;
    const glm::vec3 scale(size * (0.8f + 0.5f * rng.f()), size * (0.45f + 0.35f * rng.f()),
                          size * (0.8f + 0.5f * rng.f()));
    const f32 yaw = rng.f() * 2.f * kPi;
    const f32 cy = std::cos(yaw), sy = std::sin(yaw);
    // Zufällige Ebenen schneiden Facetten ab → kantiger, natürlicher Stein
    glm::vec3 cutN[4]; f32 cutD[4];
    for (int k = 0; k < 4; ++k) {
        const f32 a = rng.f() * 2.f * kPi, e = (rng.f() - 0.3f) * 1.2f;
        cutN[k] = glm::normalize(glm::vec3(std::cos(a) * std::cos(e), std::sin(e), std::sin(a) * std::cos(e)));
        cutD[k] = 0.62f + 0.25f * rng.f();
    }
    const f32 ph1 = rng.f() * 6.f, ph2 = rng.f() * 6.f;
    const glm::vec3 center = base + glm::vec3(0.f, scale.y * 0.35f, 0.f);   // ~⅓ steckt im Boden

    const u16 b0 = (u16)v.size();
    std::vector<glm::vec3> pts((R + 1) * (S + 1));
    for (int r = 0; r <= R; ++r) {
        const f32 th = kPi * (f32)r / (f32)R;
        for (int s = 0; s <= S; ++s) {
            const f32 ph = 2.f * kPi * (f32)(s % S) / (f32)S;
            glm::vec3 d(std::sin(th) * std::cos(ph), std::cos(th), std::sin(th) * std::sin(ph));
            f32 rad = 1.f + 0.10f * std::sin(ph * 3.f + ph1) * std::sin(th * 2.f + ph2);
            for (int k = 0; k < 4; ++k) {   // Facetten
                const f32 dn = glm::dot(d, cutN[k]) * rad;
                if (dn > cutD[k]) rad *= cutD[k] / dn;
            }
            glm::vec3 p = d * rad * scale;
            p = glm::vec3(p.x * cy - p.z * sy, p.y, p.x * sy + p.z * cy);
            pts[r * (S + 1) + s] = center + p;
        }
    }
    for (int r = 0; r <= R; ++r)
        for (int s = 0; s <= S; ++s) {
            const glm::vec3& p = pts[r * (S + 1) + s];
            const glm::vec3& pu = pts[std::max(r - 1, 0) * (S + 1) + s];
            const glm::vec3& pd = pts[std::min(r + 1, R) * (S + 1) + s];
            const glm::vec3& pl = pts[r * (S + 1) + (s + S - 1) % S];
            const glm::vec3& pr = pts[r * (S + 1) + (s + 1) % S];
            glm::vec3 n = glm::cross(pr - pl, pd - pu);
            if (r == 0) n = { 0, 1, 0 };
            if (r == R) n = { 0, -1, 0 };
            const f32 l = glm::length(n);
            n = l > 1e-6f ? n / l : glm::vec3(0, 1, 0);
            if (glm::dot(n, p - center) < 0.f) n = -n;
            // oben heller (Sonne/ausgeblichen), unten dunkler (Erde, Moos)
            const f32 up = (p.y - base.y) / (scale.y * 1.35f);
            const glm::vec3 c = col * (0.82f + 0.28f * std::clamp(up, 0.f, 1.f));
            v.push_back({ p.x, p.y, p.z, n.x, n.y, n.z, pack(c), center.x, base.y, center.z });
        }
    for (int r = 0; r < R; ++r)
        for (int s = 0; s < S; ++s) {
            const u16 a = (u16)(b0 + r * (S + 1) + s), b = (u16)(a + S + 1);
            idx.insert(idx.end(), { a, (u16)(a + 1), b, (u16)(a + 1), (u16)(b + 1), b });
        }
}

} // namespace

RockField::~RockField() { release(); }

void RockField::release() {
    for (auto& [k, c] : m_chunks) destroy(c);
    m_chunks.clear();
}

void RockField::destroy(Chunk& c) {
    if (bgfx::isValid(c.vb)) bgfx::destroy(c.vb);
    if (bgfx::isValid(c.ib)) bgfx::destroy(c.ib);
    c.vb = BGFX_INVALID_HANDLE;
    c.ib = BGFX_INVALID_HANDLE;
}

RockField::Chunk RockField::build(i32 cx, i32 cz, WorldData& world, const WorldOrigin& o) const {
    Chunk ch;
    const f32 x0 = cx * kChunk, z0 = cz * kChunk;
    f64 lat, lon;
    o.toLatLon({ x0 + kChunk * 0.5f, 0.f, z0 + kChunk * 0.5f }, lat, lon);
    const RockStyle st = styleFor(vegetationAt(world, lat, lon));
    if (st.small <= 0.f) return ch;

    const f32 wl = waterLevelAt(world, lat, lon);
    const f32 waterY = wl == kNoWater ? kNoWater : wl * o.heightScale;
    const glm::vec3 ground = terrainColorAt(world, lat, lon) / 255.f;
    const glm::vec3 rockBase = st.sandstone
        ? glm::mix(glm::vec3(0.78f, 0.56f, 0.38f), ground, 0.25f)
        : glm::vec3(0.58f, 0.58f, 0.56f);

    std::vector<RockVertex> v;
    std::vector<u16> idx;
    const u32 seed = (u32)(cx * 83492791) ^ (u32)(cz * 2654435761u) ^ 0x2c1b3c6du;
    Rng rng(seed);
    rng.next();
    // Anzahl aus Dichte, Bruchteil zufällig → im Mittel genau die Dichte
    auto count = [&](f32 dens) {
        const f32 n = dens * kChunk * kChunk;
        return (i32)n + (rng.f() < n - std::floor(n) ? 1 : 0);
    };
    const i32 nSmall = count(st.small), nBig = count(st.big);
    for (i32 i = 0; i < nSmall + nBig; ++i) {
        if (v.size() > 60000) break;
        const bool big = i >= nSmall;
        const f32 x = x0 + rng.f() * kChunk, z = z0 + rng.f() * kChunk;
        const f32 y = detailedHeight(world, o, x, z, 1.f, nullptr);
        const f32 size = big ? 1.2f + 1.8f * rng.f() : 0.12f + 0.3f * rng.f() * rng.f();
        if (waterY != kNoWater && y < waterY - size * 0.3f) { rng.next(); continue; }
        const glm::vec3 c = rockBase * (0.85f + 0.3f * rng.f());
        addRock(v, idx, rng, { x, y, z }, size, c);
        // Große Brocken haben oft kleine Begleiter
        if (big) {
            const i32 extra = (i32)(rng.f() * 3.f);
            for (i32 e = 0; e < extra; ++e) {
                const f32 a = rng.f() * 2.f * kPi, d = size * (1.0f + 0.8f * rng.f());
                const f32 ex = x + std::cos(a) * d, ez = z + std::sin(a) * d;
                addRock(v, idx, rng, { ex, detailedHeight(world, o, ex, ez, 1.f, nullptr), ez },
                        size * (0.2f + 0.25f * rng.f()), c * 0.95f);
            }
        }
    }
    if (idx.empty()) return ch;
    ch.vb = bgfx::createVertexBuffer(bgfx::copy(v.data(), (u32)(v.size() * sizeof(RockVertex))),
                                     RockVertex::layout);
    ch.ib = bgfx::createIndexBuffer(bgfx::copy(idx.data(), (u32)(idx.size() * sizeof(u16))));
    return ch;
}

void RockField::update(const glm::vec3& focus, WorldData& world, const WorldOrigin& o) {
    const i32 fcx = (i32)std::floor(focus.x / kChunk), fcz = (i32)std::floor(focus.z / kChunk);
    for (auto it = m_chunks.begin(); it != m_chunks.end();) {
        const i32 cx = (i32)(it->first >> 32), cz = (i32)(u32)(it->first & 0xFFFFFFFF);
        if (std::abs(cx - fcx) > kRadius + 1 || std::abs(cz - fcz) > kRadius + 1) {
            destroy(it->second);
            it = m_chunks.erase(it);
        } else ++it;
    }
    i32 built = 0;
    for (i32 r = 0; r <= kRadius && built < 3; ++r)
        for (i32 dz = -r; dz <= r && built < 3; ++dz)
            for (i32 dx = -r; dx <= r && built < 3; ++dx) {
                if (std::max(std::abs(dx), std::abs(dz)) != r) continue;
                const i64 k = key(fcx + dx, fcz + dz);
                if (m_chunks.count(k)) continue;
                m_chunks[k] = build(fcx + dx, fcz + dz, world, o);
                ++built;
            }
}

void RockField::draw(bgfx::ViewId view, bgfx::ProgramHandle program) const {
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
