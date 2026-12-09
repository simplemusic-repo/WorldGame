#include "renderer/Shaders.h"
#include "Rocks.h"
#include <SDL.h>
#include "renderer/Frustum.h"
#include "terrain/DetailPatch.h"
#include "world/WorldData.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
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
RockStyle styleFor(Vegetation v) {   // große Brocken nur selten
    switch (v) {
        case Vegetation::Desert:        return { 0.012f,  0.00060f, true  };   // große runde Brocken wie in BotW
        case Vegetation::DryScrub:      return { 0.010f,  0.00004f, true  };
        case Vegetation::Savanna:       return { 0.003f,  0.00002f, true  };
        case Vegetation::Mediterranean: return { 0.004f,  0.00008f, false };
        case Vegetation::Tundra:        return { 0.006f,  0.00010f, false };
        case Vegetation::Ice:           return { 0.0f,    0.0f,     false };
        case Vegetation::Water:         return { 0.0f,    0.0f,     false };
        default:                        return { 0.0015f, 0.00004f, false };   // Wiesen, Wälder
    }
}

u32 pack(const glm::vec3& c) {
    auto b = [](f32 v) { return (u32)std::clamp(v * 255.f + 0.5f, 0.f, 255.f); };
    return 0xFF000000u | b(c.b) << 16 | b(c.g) << 8 | b(c.r);
}

// Ein Stein wie in BotW: gerundeter Vieleck-Brocken (große, flache Facetten
// mit weichen Kanten), leicht eingesunken. Gibt die Kollisionsform zurück.
RockField::Collider addRock(std::vector<RockVertex>& v, std::vector<u16>& idx, Rng& rng,
                            const glm::vec3& base, f32 size, const glm::vec3& col, f32 moss,
                            glm::vec2 grad = { 0.f, 0.f }, f32 sink = 0.f) {
    // Auflösung nach Größe: Kiesel brauchen kein feines Netz (spart viele Dreiecke)
    const int R = size < 0.4f ? 6 : size < 0.9f ? 9 : 12, S = size < 0.4f ? 10 : size < 0.9f ? 15 : 20;
    const bool big = size > 0.8f;
    const glm::vec3 scale(size * (0.85f + 0.3f * rng.f()),
                          size * (big ? 0.72f + 0.25f * rng.f() : 0.45f + 0.3f * rng.f()),
                          size * (0.85f + 0.3f * rng.f()));
    const f32 yaw = rng.f() * 2.f * kPi;
    const f32 cy = std::cos(yaw), sy = std::sin(yaw);
    // Facetten: 11–15 Ebenen, gleichmäßig verteilt (Fibonacci) mit Zufall
    constexpr int kMaxCuts = RockField::kMaxCuts;
    const int cuts = 11 + (int)(rng.f() * 5.f);
    glm::vec3 cutN[kMaxCuts]; f32 cutD[kMaxCuts];
    const f32 rot0 = rng.f() * 6.2831853f;
    for (int k = 0; k < cuts; ++k) {
        const f32 yk = 1.f - 2.f * (k + 0.5f) / cuts;
        const f32 rk = std::sqrt(std::max(0.f, 1.f - yk * yk));
        const f32 ph = rot0 + k * 2.39996323f + (rng.f() - 0.5f) * 0.5f;
        cutN[k] = glm::normalize(glm::vec3(rk * std::cos(ph), yk + (rng.f() - 0.5f) * 0.25f, rk * std::sin(ph)));
        cutD[k] = 0.80f + 0.14f * rng.f();
    }
    const f32 ph1 = rng.f() * 6.f, ph2 = rng.f() * 6.f;
    // gut eingesunken (wie gewachsen); am Hang tief im Berg → nur eine Wölbung schaut heraus
    const glm::vec3 center = base + glm::vec3(0.f, scale.y * (0.40f - sink), 0.f);
    // Boden unter einem Punkt (Hangebene) – für Fußfarbe und Ausblenden
    auto groundAt = [&](const glm::vec3& p) { return base.y + grad.x * (p.x - base.x) + grad.y * (p.z - base.z); };

    const u16 b0 = (u16)v.size();
    std::vector<glm::vec3> pts((R + 1) * (S + 1));
    for (int r = 0; r <= R; ++r) {
        const f32 th = kPi * (f32)r / (f32)R;
        for (int s = 0; s <= S; ++s) {
            const f32 ph = 2.f * kPi * (f32)(s % S) / (f32)S;
            const glm::vec3 d(std::sin(th) * std::cos(ph), std::cos(th), std::sin(th) * std::sin(ph));
            // weiches Minimum der Ebenenabstände → flache Facetten mit runden Kanten
            constexpr f32 k = 0.035f;
            f32 sum = std::exp(-1.f / k);   // Kugel als äußere Grenze
            for (int c = 0; c < cuts; ++c) {
                const f32 dn = glm::dot(d, cutN[c]);
                if (dn > 0.05f) sum += std::exp(-(cutD[c] / dn) / k);
            }
            f32 rad = -k * std::log(sum);
            rad *= 1.f + 0.025f * std::sin(ph * 5.f + ph1) * std::sin(th * 4.f + ph2);   // kleine Dellen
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
            // unten dunkler (Erde, Schatten am Boden), oben heller
            const f32 gy = groundAt(p);
            const f32 up = std::clamp((p.y - gy) / (scale.y * 1.5f), 0.f, 1.f);
            const glm::vec3 c = col * (0.70f + 0.36f * std::sqrt(up));
            // Alpha: oberstes Bit = Moos, Rest = Größe in Viertelmetern (Texturmaßstab)
            const u32 sizeQ = (u32)std::clamp(std::max(scale.x, scale.z) * 4.f, 0.f, 127.f);
            const u32 packed = (pack(c) & 0x00FFFFFFu) | (((moss > 0.5f ? 128u : 0u) | sizeQ) << 24);
            v.push_back({ p.x, p.y, p.z, n.x, n.y, n.z, packed, center.x, gy, center.z });
        }
    // Teile tief unter der Oberfläche gar nicht erst zeichnen
    auto buried = [&](int r, int s2) { const glm::vec3& p = pts[r * (S + 1) + s2]; return p.y < groundAt(p) - 0.25f; };
    for (int r = 0; r < R; ++r)
        for (int s = 0; s < S; ++s) {
            if (buried(r, s) && buried(r, s + 1) && buried(r + 1, s) && buried(r + 1, s + 1)) continue;
            const u16 a = (u16)(b0 + r * (S + 1) + s), b = (u16)(a + S + 1);
            idx.insert(idx.end(), { a, (u16)(a + 1), b, (u16)(a + 1), (u16)(b + 1), b });
        }
    // Kollision: Ellipsoid etwas kleiner als die Hülle (Facetten schneiden ab)
    RockField::Collider cl;
    cl.c = center; cl.r = scale; cl.cs = cy; cl.sn = sy;
    cl.cuts = cuts;
    for (int c = 0; c < cuts; ++c) cl.cut[c] = glm::vec4(cutN[c], cutD[c]);
    return cl;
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
    // überall ganz normale graue Steine (BotW: helles, leicht warmes Grau);
    // in trockenen Gegenden (st.sandstone) ohne Moos und etwas heller
    (void)ground;
    const glm::vec3 rockBase = st.sandstone ? glm::vec3(0.82f, 0.68f, 0.52f) : glm::vec3(0.72f, 0.70f, 0.68f);   // Sandstein warm
    const f32 moss = st.sandstone ? 0.f : 1.f;   // Moos nur in grünen Gegenden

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
    // Steine liegen in Ansammlungen (hier und da ein Feld), dazwischen
    // größtenteils kahl – nicht gleichmäßig verstreut
    auto cluster = [](f32 x, f32 z) {
        const f32 n = gradientNoise(x / 38.0 + 7.3, z / 38.0 - 1.9) + 0.45f * gradientNoise(x / 11.0 - 3.0, z / 11.0 + 8.0);
        const f32 t = std::clamp((n - 0.36f) / 0.30f, 0.f, 1.f);
        return 0.005f + 0.995f * t * t * (3.f - 2.f * t);
    };
    const i32 nSmall = count(st.small * 3.f), nBig = count(st.big * 2.f);
    for (i32 i = 0; i < nSmall + nBig; ++i) {
        if (v.size() > 65535 - 2 * 273 * 4) break;
        const bool big = i >= nSmall;
        const f32 x = x0 + rng.f() * kChunk, z = z0 + rng.f() * kChunk;
        if (rng.f() > cluster(x, z) * (big ? 1.f : 1.f)) { rng.next(); rng.next(); continue; }
        const f32 y = detailedHeight(world, o, x, z, 1.f, nullptr);
        f32 size = big ? 1.2f + 1.8f * rng.f() : 0.12f + 0.3f * rng.f() * rng.f();
        if (waterY != kNoWater && y < waterY - size * 0.3f) { rng.next(); continue; }
        // Hangneigung: am Berg werden große Brocken zu mächtigen Felsrücken,
        // die tief im Hang stecken (bis ~10× so groß, nur die Wölbung sichtbar)
        const f32 e = 1.5f;
        const glm::vec2 grad((detailedHeight(world, o, x + e, z, 1.f, nullptr) - detailedHeight(world, o, x - e, z, 1.f, nullptr)) / (2.f * e),
                             (detailedHeight(world, o, x, z + e, 1.f, nullptr) - detailedHeight(world, o, x, z - e, 1.f, nullptr)) / (2.f * e));
        const f32 g = glm::length(grad);
        const f32 sl = std::clamp((g - 0.18f) / 0.5f, 0.f, 1.f);
        const f32 slopeF = sl * sl * (3.f - 2.f * sl);
        // Steine liegen an Hängen, auf kahlen Stellen und an Wegen – kaum als Streusel auf der Wiese
        {
            const f32 habitat = std::max({ slopeF * 1.5f, meadowBareAt(x, z), rockPeekAt(x, z), pathAt(x, z) * 0.6f });
            if (rng.f() > 0.18f + 0.82f * std::min(habitat, 1.f)) continue;
        }
        const f32 grow = rng.f();
        if (big) size *= 1.f + slopeF * (1.5f + 4.5f * grow * grow);
        if (big && st.sandstone) size *= 1.4f + 1.2f * rng.f();   // Wüste: mächtige, rund geschliffene Brocken
        const f32 sink = big ? std::max(slopeF * (0.45f + 0.15f * rng.f()), st.sandstone ? 0.25f + 0.15f * rng.f() : 0.f) : slopeF * 0.25f;   // im Sand halb eingesunken
        const glm::vec3 c = rockBase * (0.85f + 0.3f * rng.f());
        ch.colliders.push_back(addRock(v, idx, rng, { x, y, z }, size, c, moss, grad, sink));
        // Große Brocken haben oft kleine Begleiter
        if (big) {
            const i32 extra = (i32)(rng.f() * 3.f);
            for (i32 e = 0; e < extra; ++e) {
                const f32 a = rng.f() * 2.f * kPi, d = size * (1.0f + 0.8f * rng.f());
                const f32 ex = x + std::cos(a) * d, ez = z + std::sin(a) * d;
                ch.colliders.push_back(addRock(v, idx, rng, { ex, detailedHeight(world, o, ex, ez, 1.f, nullptr), ez },
                                               size * (0.2f + 0.25f * rng.f()), c * 0.95f, moss));
            }
        }
    }
    // Test (WG_ROCKTEST): Brocken direkt vor dem Startpunkt, für Bildvergleiche
    if (cx == 0 && cz == 0 && std::getenv("WG_ROCKTEST")) {
        Rng tr(77u);
        for (int k = 0; k < 3; ++k) {
            const f32 rx = 4.f + k * 3.2f, rz = 7.f + (k % 2) * 2.f;
            ch.colliders.push_back(addRock(v, idx, tr, { rx, detailedHeight(world, o, rx, rz, 1.f, nullptr), rz },
                                           1.3f + 0.3f * k, rockBase * (0.95f + 0.05f * k), moss));
        }
    }
    if (idx.empty()) return ch;
    ch.mn = glm::vec3(1e30f); ch.mx = glm::vec3(-1e30f);
    for (const auto& rv : v) { ch.mn = glm::min(ch.mn, glm::vec3(rv.x, rv.y, rv.z)); ch.mx = glm::max(ch.mx, glm::vec3(rv.x, rv.y, rv.z)); }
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
    // mit Zeitbudget je Bild (~1,5 ms) → kein Ruckeln
    const u64 t0 = SDL_GetPerformanceCounter();
    const f64 budget = 0.0015 * (f64)SDL_GetPerformanceFrequency();
    i32 built = 0;
    auto more = [&] { return built == 0 || (f64)(SDL_GetPerformanceCounter() - t0) < budget; };
    for (i32 r = 0; r <= kRadius && more(); ++r)
        for (i32 dz = -r; dz <= r && more(); ++dz)
            for (i32 dx = -r; dx <= r && more(); ++dx) {
                if (std::max(std::abs(dx), std::abs(dz)) != r) continue;
                const i64 k = key(fcx + dx, fcz + dz);
                if (m_chunks.count(k)) continue;
                m_chunks[k] = build(fcx + dx, fcz + dz, world, o);
                ++built;
            }
}

bool RockField::Collider::top(f32 x, f32 z, f32& y, glm::vec3& nOut) const {
    const f32 ox = x - c.x, oz = z - c.z;
    const f32 ux = (ox * cs + oz * sn) / r.x, uz = (-ox * sn + oz * cs) / r.z;
    const f32 q = ux * ux + uz * uz;
    if (q >= 1.f) return false;
    f32 hi = std::sqrt(1.f - q), lo = -hi;
    glm::vec3 an(ux, hi, uz);                     // Normale der obersten Begrenzung
    for (int k = 0; k < cuts; ++k) {
        const glm::vec4& p = cut[k];
        const f32 rhs = p.w - p.x * ux - p.z * uz;
        if (p.y > 1e-4f)       { const f32 t = rhs / p.y; if (t < hi) { hi = t; an = glm::vec3(p); } }
        else if (p.y < -1e-4f) lo = std::max(lo, rhs / p.y);
        else if (rhs < 0.f)    return false;
    }
    if (hi <= lo) return false;
    // weiche Kanten des Meshs liegen minimal innerhalb der Facetten
    y = c.y + hi * r.y - 0.02f * r.y;
    // Normale in Weltkoordinaten (Skalierung, dann Drehung um y)
    glm::vec3 nl(an.x / r.x, an.y / r.y, an.z / r.z);
    nl = glm::normalize(nl);
    nOut = glm::vec3(nl.x * cs - nl.z * sn, nl.y, nl.x * sn + nl.z * cs);
    return true;
}

bool RockField::surfaceAt(f32 x, f32 z, f32 pad, f32& top, glm::vec3* normal) const {
    const i32 cx = (i32)std::floor(x / kChunk), cz = (i32)std::floor(z / kChunk);
    bool hit = false;
    top = -1e30f;
    for (i32 dz = -2; dz <= 2; ++dz)          // große Felsen ragen in Nachbarstücke
        for (i32 dx = -2; dx <= 2; ++dx) {
            auto it = m_chunks.find(key(cx + dx, cz + dz));
            if (it == m_chunks.end()) continue;
            for (const Collider& c : it->second.colliders) {
                if (c.r.y < 0.12f) continue;   // Kiesel: darüber läuft man einfach
                const f32 rr = std::max(c.r.x, c.r.z) + pad;
                if (std::abs(x - c.c.x) > rr || std::abs(z - c.c.z) > rr) continue;
                // Mitte und (mit pad) ein Kreis von Punkten → Körperbreite
                const int n = pad > 0.f ? 9 : 1;
                for (int k = 0; k < n; ++k) {
                    const f32 a = k * 0.785398f;
                    const f32 sx = k == 0 ? x : x + std::cos(a) * pad, sz = k == 0 ? z : z + std::sin(a) * pad;
                    f32 y; glm::vec3 nn;
                    if (!c.top(sx, sz, y, nn)) continue;
                    if (y > top) { top = y; hit = true; if (normal) *normal = nn; }
                }
            }
        }
    return hit;
}

void RockField::draw(bgfx::ViewId view, bgfx::ProgramHandle program, bool cull) const {
    for (const auto& [k, c] : m_chunks) {
        if (!bgfx::isValid(c.vb)) continue;
        if (cull && !cullFrustum().visible(c.mn, c.mx, 1.f)) continue;   // nicht im Bild
        bgfx::setVertexBuffer(0, c.vb);
        bgfx::setIndexBuffer(c.ib);
        bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_WRITE_Z
                       | BGFX_STATE_DEPTH_TEST_LESS | BGFX_STATE_MSAA);
        bindShadowMap();
        bgfx::submit(view, program);
    }
}

} // namespace wg
