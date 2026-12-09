#include "renderer/Shaders.h"
#include "Grass.h"
#include <SDL.h>
#include "renderer/Frustum.h"
#include "terrain/DetailPatch.h"
#include "world/WorldData.h"
#include "vegetation/Trees.h"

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

// Dichte/Höhe weich zwischen den Vegetationszellen überblenden → keine Kanten
GrassStyle styleAt(const WorldData& w, f64 lat, f64 lon) {
    const f64 cd = w.hasVegetation() ? 180.0 / w.info().vegH : 180.0 / w.info().climateH;
    const f64 fr = (90.0 - lat) / cd - 0.5, fc = (lon + 180.0) / cd - 0.5;
    const f64 r = std::floor(fr), c = std::floor(fc);
    const f32 v = (f32)(fr - r), u = (f32)(fc - c);
    auto at = [&](f64 rr, f64 cc) { return styleFor(vegetationAt(w, 90.0 - (rr + 0.5) * cd, -180.0 + (cc + 0.5) * cd)); };
    const GrassStyle a = at(r, c), b = at(r, c + 1), e = at(r + 1, c), d = at(r + 1, c + 1);
    auto mixs = [](f32 p, f32 q, f32 t) { return p + (q - p) * t; };
    return { mixs(mixs(a.density, b.density, u), mixs(e.density, d.density, u), v),
             mixs(mixs(a.height, b.height, u), mixs(e.height, d.height, u), v) };
}

f32 snowLineM(f64 alat) {   // wie im Gelände-Shader
    if (alat < 30.0) return (f32)(5000.0 + (4600.0 - 5000.0) * alat / 30.0);
    if (alat < 45.0) return (f32)(4600.0 + (2900.0 - 4600.0) * (alat - 30.0) / 15.0);
    if (alat < 60.0) return (f32)(2900.0 + (1500.0 - 2900.0) * (alat - 45.0) / 15.0);
    if (alat < 70.0) return (f32)(1500.0 + (300.0 - 1500.0) * (alat - 60.0) / 10.0);
    return (f32)(300.0 + (-100.0 - 300.0) * (alat - 70.0) / 20.0);
}
f32 sstep(f32 a, f32 b, f32 x) { const f32 t = std::clamp((x - a) / (b - a), 0.f, 1.f); return t * t * (3.f - 2.f * t); }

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
    // irgendwo im Stück Gras? (sonst sofort fertig)
    f32 maxD = 0.f;
    for (int k = 0; k < 4; ++k) {
        f64 la, lo;
        o.toLatLon({ x0 + (k & 1) * kChunk, 0.f, z0 + (k >> 1) * kChunk }, la, lo);
        maxD = std::max(maxD, styleAt(world, la, lo).density);
    }
    if (maxD <= 0.01f) return ch;
    constexpr f32 kMaxDensity = 20.f;

    // BotW-Grün: Bodenfarbe Richtung hell-gelbgrün verschoben
    const glm::vec3 baseCol = glm::mix(terrainColorAt(world, lat, lon), glm::vec3(150, 200, 82), 0.45f);
    const f32 tree = snowLineM(std::abs(lat)) - 900.f;   // Baumgrenze: darüber wird es kahl (wie im Shader)
    const f32 waterY = waterLevelAt(world, lat, lon) == kNoWater ? kNoWater
                     : waterLevelAt(world, lat, lon) * o.heightScale;

    static const f32 kLodDensity[3] = { 1.0f, 0.5f, 0.28f };   // passend zu vs_grass.sc
    const i32 bladesPerClump = lod == 2 ? 2 : 3;
    const i32 vertsPerBlade  = lod == 2 ? 3 : 5;

    // Jeder Kandidat bekommt seinen eigenen Zufallsgenerator → in allen
    // Detailstufen liegen dieselben Büschel an denselben Stellen
    // (fern = Teilmenge von nah), der Shader blendet stufenlos aus.
    const u32 chunkSeed = (u32)(cx * 73856093) ^ (u32)(cz * 19349663) ^ 0x5bd1e995u;
    // Sattes Dickicht: an manchen Stellen ~5× so dicht, weich eingemischt
    auto lushAt = [](f32 x, f32 z) {
        const f32 a = groundDetail(x * 0.075 + 1201.0, z * 0.075 - 377.0) / 8.f;
        const f32 b = groundDetail(x * 0.21 - 55.0, z * 0.21 + 913.0) / 8.f;
        return sstep(0.62f, 0.95f, a * 0.8f + b * 0.2f);
    };
    f32 maxLush = 0.f;
    for (int gz = 0; gz <= 4; ++gz)
        for (int gx = 0; gx <= 4; ++gx)
            maxLush = std::max(maxLush, lushAt(x0 + gx * kChunk * 0.25f, z0 + gz * kChunk * 0.25f));
    const f32 lushBoost = 1.f + 4.5f * maxLush;
    const i32 tries = (i32)(kChunk * kChunk * std::min(maxD * 1.15f, kMaxDensity) * 1.75f * lushBoost * m_density * 1.3f);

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
        if (rng.f() > std::clamp(clump * 1.1f - 0.1f + 0.8f * lushAt(x, z), 0.f, 1.f)) continue;   // im Dickicht kaum Lücken

        // örtliche Dichte: weich zwischen Vegetationszonen, lückig zur
        // Baumgrenze hin, nichts an steilen Felswänden → keine Graskanten
        f64 la, lo;
        o.toLatLon({ x, 0.f, z }, la, lo);
        const GrassStyle st = styleAt(world, la, lo);
        // im Wald unter den Bäumen wächst kaum Gras (nur vereinzelte Büschel)
        if (rng.f() < forestFloorAt(world, la, lo, x, z) * 0.72f * (1.f - forestGrassAt(x, z))) continue;   // Unterwuchs in Büscheln
        if (rng.f() < pathAt(x, z) * 1.3f) continue;   // auf Trampelpfaden kaum Gras
        if (pondAt(world, o, x, z)) continue;           // nicht im Tümpel
        const f32 y = heightAt(x, z);
        const f32 wob = (groundDetail(x * 0.35 + 91.0, z * 0.35 - 17.0) / 8.f - 0.8f) * 350.f;
        const f32 bare = sstep(tree - 150.f, tree + 700.f, WorldData::realHeight(y / o.heightScale) + wob);
        const f32 gx = heightAt(x + 0.5f, z) - heightAt(x - 0.5f, z), gz = heightAt(x, z + 0.5f) - heightAt(x, z - 0.5f);
        const f32 steep = sstep(0.6f, 1.0f, std::sqrt(gx * gx + gz * gz));
        // Dichte schwankt natürlich: Flecken mit sattem, dichtem Gras und lichtere Stellen
        const f32 patch = std::clamp((groundDetail(x * 0.55 + 333.0, z * 0.55 - 71.0) / 8.f - 0.45f) * 2.2f, 0.3f, 1.75f);
        const f32 lush  = lushAt(x, z);
        // große kahle Stellen und durchschimmerndes Gestein (wie im Boden-Shader)
        {
            const f32 mb = meadowBareAt(x, z), rp = rockPeekAt(x, z) * (1.f - mb);
            if (rng.f() < mb * 1.1f || rng.f() < rp * 0.6f) continue;
        }
        // kleine kahle Stellen (1–6 m), weich ausgefranst
        const f32 holeN = gradientNoise(x / 6.5 + 311.0, z / 6.5 - 97.0) + 0.5f * gradientNoise(x / 2.3 - 5.0, z / 2.3 + 41.0);
        const f32 hole  = sstep(0.32f, 0.52f, holeN);
        if (hole > 0.f && rng.f() < hole) continue;
        // sichtbar wechselnde Dichte: lichte und volle Flächen (10–40 m)
        const f32 varN  = gradientNoise(x / 23.0 - 71.0, z / 23.0 + 19.0) * 0.8f + gradientNoise(x / 9.0 + 3.0, z / 9.0 - 8.0) * 0.4f;
        const f32 vary  = std::clamp(0.55f + varN * 1.1f, 0.15f, 1.f);
        if (rng.f() > vary) continue;
        const f32 local = st.density * patch * (1.f + 4.5f * lush) / (std::min(maxD * 1.15f, kMaxDensity) * 1.75f * lushBoost)
                        * std::pow(1.f - bare, 1.5f) * (1.f - steep);
        if (rng.f() > local) continue;
        if (waterY != kNoWater && y < waterY + 0.05f) continue;   // kein Gras unter Wasser

        glm::vec3 clumpCol = groundTint(x, z, baseCol);
        // Farbflecken wie im Vorbild: hier sattes Grün, dort gelblich-trockene Halme
        {
            const f32 cN = gradientNoise(x / 14.0 + 77.0, z / 14.0 - 31.0) + 0.4f * gradientNoise(x / 4.5 - 3.0, z / 4.5 + 8.0);
            const f32 dryP = sstep(0.25f, 0.6f, cN), lushP = sstep(0.25f, 0.6f, -cN);
            clumpCol = glm::mix(clumpCol, clumpCol * glm::vec3(1.25f, 1.08f, 0.62f), dryP * 0.7f);
            clumpCol = glm::mix(clumpCol, clumpCol * glm::vec3(0.78f, 0.96f, 0.86f), lushP * 0.6f);
        }
        // Höhe wechselt ständig: Felder von kurzem und hohem Gras, dazu je Büschel Zufall
        const f32 hN = gradientNoise(x / 17.0 + 57.0, z / 17.0 - 23.0) * 0.9f + gradientNoise(x / 5.5 - 9.0, z / 5.5 + 66.0) * 0.45f;
        const f32 hVar = std::clamp(1.0f + hN * 0.95f, 0.4f, 1.75f);
        // kurze Rasenflächen und hohe Büschel wechseln sich ab (nicht überall gleich hoch)
        const f32 tallN = gradientNoise(x / 11.0 - 41.0, z / 11.0 + 17.0) * 0.8f + gradientNoise(x / 3.5 + 9.0, z / 3.5 - 2.0) * 0.35f;
        const f32 lawn = 0.42f + 0.95f * sstep(-0.05f, 0.45f, tallN);
        const f32 clumpH = st.height * (0.55f + 0.9f * rng.f()) * (0.75f + 0.5f * clump) * (1.f + 0.35f * lush) * hVar * lawn;

        for (i32 b = 0; b < bladesPerClump; ++b) {
            const f32 bx = x + (rng.f() - 0.5f) * 0.22f, bz = z + (rng.f() - 0.5f) * 0.22f;   // Büschel etwas auffächern
            const f32 seed = thin;   // Shader blendet nach diesem Wert stufenlos aus
            const f32 h    = clumpH * (0.7f + 0.6f * rng.f());
            const f32 w    = (0.020f + 0.014f * rng.f()) * (lod == 2 ? 1.8f : 1.f);   // breiter, weicher Halm (satt statt stachelig)
            const f32 yaw  = rng.f() * 6.2831853f;
            const f32 lean = (rng.f() - 0.5f) * 0.9f * h;   // stärker gebogen, fällt weich auseinander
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
    ch.mn = glm::vec3(x0, 1e30f, z0); ch.mx = glm::vec3(x0 + kChunk, -1e30f, z0 + kChunk);
    for (f32 hh : hgrid) { ch.mn.y = std::min(ch.mn.y, hh); ch.mx.y = std::max(ch.mx.y, hh + 1.5f); }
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
        if (std::abs(cx - fcx) > m_radius + 1 || std::abs(cz - fcz) > m_radius + 1) {
            m_blades -= it->second.blades;
            destroy(it->second);
            it = m_chunks.erase(it);
        } else ++it;
    }

    // fehlende Stücke bauen bzw. Detailstufe anpassen – nah zuerst,
    // mit Zeitbudget je Bild (höchstens ~2 ms) → kein Ruckeln
    if (m_density <= 0.f) return;
    const u64 t0 = SDL_GetPerformanceCounter();
    const f64 budget = 0.002 * (f64)SDL_GetPerformanceFrequency();
    i32 built = 0;
    auto more = [&] { return built == 0 || (f64)(SDL_GetPerformanceCounter() - t0) < budget; };
    for (i32 r = 0; r <= m_radius && more(); ++r)
        for (i32 dz = -r; dz <= r && more(); ++dz)
            for (i32 dx = -r; dx <= r && more(); ++dx) {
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
        if (!cullFrustum().visible(c.mn, c.mx, 1.f)) continue;   // nicht im Bild
        bgfx::setVertexBuffer(0, c.vb);
        bgfx::setIndexBuffer(c.ib);
        bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_WRITE_Z
                       | BGFX_STATE_DEPTH_TEST_LESS | BGFX_STATE_MSAA);
        bindShadowMap();
        bindWear();   // Trampelpfade: Gras weicht zurück
        bgfx::submit(view, program);
    }
}

void GrassField::setQuality(f32 density, i32 radius) {
    radius = std::clamp(radius, 1, kRadius);
    if (density == m_density && radius == m_radius) return;
    m_density = density; m_radius = radius;
    for (auto& [k, c] : m_chunks) destroy(c);   // neu bauen
    m_chunks.clear();
    m_blades = 0;
}

} // namespace wg
