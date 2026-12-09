#include "renderer/Shaders.h"
#include "DetailPatch.h"
#include <chrono>
#include <future>
#include "world/WorldData.h"
#include "vegetation/Trees.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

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

f32 noise2impl(f64 x, f64 y) {      // ca. -0.7 … 0.7
    const f64 fx = std::floor(x), fy = std::floor(y);
    const i32 ix = (i32)(i64)fx, iy = (i32)(i64)fy;
    const f32 dx = (f32)(x - fx), dy = (f32)(y - fy);
    const f32 u = fade(dx), v = fade(dy);
    const f32 a = grad(ix, iy, dx, dy),         b = grad(ix + 1, iy, dx - 1.f, dy);
    const f32 c = grad(ix, iy + 1, dx, dy - 1.f), d = grad(ix + 1, iy + 1, dx - 1.f, dy - 1.f);
    return (a + (b - a) * u) + ((c + (d - c) * u) - (a + (b - a) * u)) * v;
}

inline f32 noise2(f64 x, f64 y) { return noise2impl(x, y); }

} // namespace

// Rauschen genau wie wg_noise im Shader (gleiche Formel, float)
f32 shaderNoise(f32 x, f32 y) {
    auto fr = [](f32 v) { return v - std::floor(v); };
    auto h = [&](f32 px, f32 py) {
        f32 a = fr(px * 0.1031f), b = fr(py * 0.1031f), c = fr(px * 0.1031f);
        const f32 d = a * (b + 33.33f) + b * (c + 33.33f) + c * (a + 33.33f);
        a += d; b += d; c += d;
        return fr((a + b) * c);
    };
    const f32 ix = std::floor(x), iy = std::floor(y), fx = x - ix, fy = y - iy;
    const f32 ux = fx * fx * (3.f - 2.f * fx), uy = fy * fy * (3.f - 2.f * fy);
    const f32 a = h(ix, iy), b = h(ix + 1.f, iy), c = h(ix, iy + 1.f), d = h(ix + 1.f, iy + 1.f);
    return (a + (b - a) * ux) + ((c + (d - c) * ux) - (a + (b - a) * ux)) * uy;
}
static f32 sstepf(f32 a, f32 b, f32 x) { const f32 t = std::clamp((x - a) / (b - a), 0.f, 1.f); return t * t * (3.f - 2.f * t); }
f32 forestGrassAt(f32 x, f32 z) {
    return sstepf(0.62f, 0.76f, shaderNoise(x / 38.f + 5.f, z / 38.f - 11.f) * 0.7f + shaderNoise(x / 11.f - 2.f, z / 11.f + 4.f) * 0.3f);
}
f32 meadowBareAt(f32 x, f32 z) {
    const f32 n = shaderNoise(x / 85.f, z / 85.f) * 0.65f + shaderNoise(x / 29.f + 7.f, z / 29.f - 3.f) * 0.35f;
    return sstepf(0.68f, 0.80f, n);   // wie wg_meadowBare im Shader
}
f32 pathAt(f32 x, f32 z) {
    const f32 region = sstepf(0.50f, 0.62f, shaderNoise(x / 1100.f + 3.f, z / 1100.f - 8.f));
    if (region <= 0.f) return 0.f;
    const f32 wx = x + shaderNoise(x / 140.f, z / 140.f) * 70.f, wz = z + shaderNoise(x / 140.f + 7.f, z / 140.f + 2.f) * 70.f;
    const f32 d = std::abs(shaderNoise(wx / 320.f + 11.f, wz / 320.f + 4.f) - 0.5f);
    const f32 wid = 0.0045f + 0.0025f * shaderNoise(x / 60.f, z / 60.f);
    return (1.f - sstepf(wid * 0.45f, wid, d)) * region;
}
f32 rockPeekAt(f32 x, f32 z) {
    return sstepf(0.70f, 0.88f, shaderNoise(x / 47.f - 13.f, z / 47.f + 21.f) * 0.7f + shaderNoise(x / 13.f + 3.f, z / 13.f + 9.f) * 0.3f);
}

f32 gradientNoise(f64 x, f64 y) { return noise2impl(x, y); }

f32 groundDetail(f64 x, f64 z) {
    // rollende Hügelwellen (260 m, 90 m) + Buckel (30 m) + Unruhe (9 m, 2,7 m)
    f32 n = noise2(x / 260.0, z / 260.0) * 8.0f
          + noise2(x / 90.0 + 17.3, z / 90.0 - 4.1) * 3.0f
          + noise2(x / 30.0 - 31.7, z / 30.0 + 12.9) * 0.7f
          + noise2(x / 9.0 + 5.5, z / 9.0 + 77.0) * 0.22f
          + noise2(x / 2.7 - 91.1, z / 2.7 + 3.3) * 0.06f;
    return std::max(n * 0.75f + 6.5f, 0.f);   // immer ≥ 0 → liegt über dem groben Gelände
}

// Gleiche Bodenwellen, aber an der Erde festgemacht (unabhängig vom
// Ursprung) → Karte und Welt zeigen dieselben Ufer
f32 groundDetailAt(f64 lat, f64 lon) {
    const f64 z = -lat * 111320.0;
    const f64 x = lon * 111320.0 * std::cos(lat * 3.14159265358979 / 180.0);
    return groundDetail(x, z);
}

// Bodenwellen, die unter Wasser mit der Tiefe verschwinden: am Ufer
// unregelmäßig, draußen ein glatter Grund (keine Inseln mitten im See)
// Wüste (weich zwischen den Zellen gemischt): 1 = Sandwüste, 0 = keine
f32 desertWeight(const WorldData& world, f64 lat, f64 lon) {
    const f64 cd = world.info().cellDeg;
    const f64 fr = (90.0 - lat) / cd - 0.5, fc = (lon + 180.0) / cd - 0.5;
    const f64 r0 = std::floor(fr), c0 = std::floor(fc);
    const f32 v = (f32)(fr - r0), u = (f32)(fc - c0);
    auto w = [&](f64 rr, f64 cc) {
        const Vegetation g = vegetationAt(world, 90.0 - (rr + 0.5) * cd, -180.0 + (cc + 0.5) * cd);
        return g == Vegetation::Desert ? 1.f : g == Vegetation::DryScrub ? 0.35f : 0.f;
    };
    const f32 a = w(r0, c0), b = w(r0, c0 + 1), c = w(r0 + 1, c0), d = w(r0 + 1, c0 + 1);
    return (a + (b - a) * u) + ((c + (d - c) * u) - (a + (b - a) * u)) * v;
}

// Tafelberg- und Canyon-Landschaft (wie im Südwesten der USA): in großen
// trockenen Gebieten zusammenhängende Hochflächen mit steilen, gestuften
// Wänden, dazwischen Schluchten und Täler – nicht einzelne Berge.
// Ergebnis in Höhen-Dateneinheiten (wie smoothHeightAt).
f32 mesaAt(const WorldData& world, f64 lat, f64 lon) {
    const f32 dry = desertWeight(world, lat, lon);
    if (dry < 0.02f) return 0.f;
    const f64 z = -lat * 111320.0, x = lon * 111320.0 * std::cos(lat * 3.14159265358979 / 180.0);
    // ganze Regionen (Dutzende km) sind Canyon-Land, andere bleiben Sand
    const f32 region = std::clamp((noise2(x / 26000.0 + 17.0, z / 26000.0 - 41.0) + 0.05f) * 3.0f, 0.f, 1.f) * std::min(1.f, dry * 1.4f);
    if (region < 0.01f) return 0.f;
    // Form der Hochflächen: groß und verzweigt, mit Schluchten
    const f64 wx = noise2(x / 5000.0 + 3.0, z / 5000.0) * 900.0, wz = noise2(x / 5000.0, z / 5000.0 + 7.0) * 900.0;
    const f32 m = noise2((x + wx) / 2600.0 - 5.0, (z + wz) / 2600.0 + 9.0) * 0.75f
                + noise2((x + wx) / 800.0 + 13.0, (z + wz) / 800.0 - 2.0) * 0.25f;
    auto cliff = [](f32 a, f32 b, f32 v) { const f32 t = std::clamp((v - a) / (b - a), 0.f, 1.f); return t * t * (3.f - 2.f * t); };
    const f32 lvl1 = cliff(0.040f, 0.050f, m);        // erste Wand (steil)
    const f32 lvl2 = cliff(0.300f, 0.310f, m) * 0.55f;  // obere Stufe
    const f32 talus = cliff(0.00f, 0.045f, m) * 0.12f; // Schuttfuß
    const f32 H = 55.f + 30.f * (noise2(x / 9000.0 - 7.0, z / 9000.0 + 3.0) + 0.7f);
    return region * H * (lvl1 * 0.88f + talus + lvl2);
}

// Sandverwehungen: geschwungene Dünenrücken quer zum Wind (sanfte Luv-,
// etwas steilere Leeseite, Kamm weich gerundet), nur hier und da
f32 duneAt(f64 x, f64 z) {
    // Wind aus Westsüdwest; Kämme durch Rauschen verbogen → nie gerade
    const f64 wx = 0.93, wz = 0.37;
    const f64 warp = noise2(x / 180.0 + 3.1, z / 180.0 - 7.7) * 38.0 + noise2(x / 55.0, z / 55.0 + 9.0) * 9.0;
    const f64 along = (x * wx + z * wz + warp) / 70.0;                 // Abstand der Kämme ~70 m
    f32 f = (f32)(along - std::floor(along));
    // schiefes Profil: 0 … 0,7 ansteigend, 0,7 … 1 abfallend, rund
    const f32 rise = f < 0.7f ? f / 0.7f : (1.f - f) / 0.3f;
    const f32 prof = rise * rise * (3.f - 2.f * rise);
    // Stärke wechselt großflächig: viele Flächen fast flach, manche Felder hoch
    const f32 patch = std::clamp((noise2(x / 420.0 - 11.0, z / 420.0 + 5.0) + 0.45f) * 1.6f, 0.f, 1.f);
    const f32 len = 0.6f + 0.4f * (noise2(x / 90.0 + 41.0, z / 90.0 - 2.0) + 0.7f) / 1.4f;   // Kämme mal kürzer
    // dazu unregelmäßige kleine Sandbuckel (verzweigte Kämme, keine Parallelen)
    const f32 rg = 1.f - std::abs(noise2(x / 22.0 - 5.0, z / 22.0 + 2.0) * 1.4f);
    const f32 patch2 = std::clamp((noise2(x / 160.0 + 23.0, z / 160.0 - 17.0) - 0.05f) * 2.5f, 0.f, 1.f);
    return prof * patch * len * 6.0f + rg * rg * rg * patch2 * 0.5f;   // bis ~5 m hoch
}

// ── Großes Relief: die Erde ist nur die Grundlage, darüber eine gewölbte,
// hügelige Landschaft (Kuppen, Mulden, Felsbänder) – keine langen ebenen Flächen.
// Stärke je Gegend verschieden (sanft gewellte Ebenen, kräftiges Hügelland),
// in Wüsten schwächer (dort Dünen und Tafelberge), unter Wasser auslaufend.
namespace {
f32 reliefRaw(const WorldData& world, f64 lat, f64 lon, f64 x, f64 z, f32 dw) {
    // alte Hügelwellen (260 m, 90 m) – auch Grundlage für Karte/Ufer
    f32 h = (noise2(x / 260.0, z / 260.0) * 8.0f + noise2(x / 90.0 + 17.3, z / 90.0 - 4.1) * 3.0f) * 0.75f + 6.5f;
    // Gegend: mal ruhiges Land, mal kräftiges Hügelland (Dutzende km groß)
    const f32 region = sstepf(-0.35f, 0.35f, noise2(x / 14000.0 + 3.0, z / 14000.0 - 9.0) + 0.4f * noise2(x / 4000.0 - 1.0, z / 4000.0 + 5.0));
    f32 amp = 15.f + 30.f * region;
    switch (vegetationAt(world, lat, lon)) {
        case Vegetation::Ice: amp *= 0.6f; break;
        case Vegetation::Tundra: amp *= 0.8f; break;
        default: break;
    }
    amp *= 1.f - 0.7f * dw;
    // Kuppen und Mulden (520 m, 230 m, 95 m): leicht verbogen, Kuppen gerundet
    const f64 wx = noise2(x / 1500.0 + 7.0, z / 1500.0) * 260.0, wz = noise2(x / 1500.0, z / 1500.0 - 4.0) * 260.0;
    f32 n = noise2((x + wx) / 520.0 + 31.0, (z + wz) / 520.0 - 12.0) * 1.0f
          + noise2((x + wx) / 230.0 - 5.0, (z + wz) / 230.0 + 22.0) * 0.6f
          + noise2((x + wx) / 95.0 + 13.0, (z + wz) / 95.0 + 3.0) * 0.28f;   // ca. -1,3 … 1,3
    f32 t = std::clamp(0.5f + n * 0.85f, 0.f, 1.f);   // Rauschen liegt meist mittig → spreizen
    t = t * t * (3.f - 2.f * t);                     // weiche, gewölbte Kuppen und runde Mulden
    f32 hills = t * amp;
    // Felsbänder: in manchen Gegenden steigt das Land in Stufen (steile Kante, dann flacher)
    const f32 bands = sstepf(0.05f, 0.35f, noise2(x / 2600.0 - 19.0, z / 2600.0 + 7.0)) * region;
    if (bands > 0.01f) {
        const f32 stepH = 6.f + 4.f * (noise2(x / 700.0 + 2.0, z / 700.0) + 0.7f);
        const f32 q = hills / stepH, f = q - std::floor(q);
        const f32 stepped = (std::floor(q) + sstepf(0.25f, 0.75f, f)) * stepH;
        hills += (stepped - hills) * bands * 0.85f;
    }
    return h + hills;
}
f32 waterDamp(WorldData& world, f64 lat, f64 lon, f32 smoothM) {
    // derselbe Wasserspiegel wie Wasserfläche und Karte (auch in Ufernähe),
    // sonst springt die Dämpfung an Zellgrenzen → gerade Kanten am Strand
    const f32 l = waterLevelAt(world, lat, lon);
    if (l == kNoWater) return 1.f;
    const f32 below = l - smoothM;                       // so tief liegt der Grund unter dem Spiegel
    const f32 t = std::clamp(below / 6.f, 0.f, 1.f);
    return 1.f - t * t * (3.f - 2.f * t);
}
} // namespace

f32 largeBumpsAt(WorldData& world, f64 lat, f64 lon, f32 smoothM) {
    const f64 z = -lat * 111320.0, x = lon * 111320.0 * std::cos(lat * 3.14159265358979 / 180.0);
    const f32 dw = desertWeight(world, lat, lon);
    return std::max(reliefRaw(world, lat, lon, x, z, dw), 0.f) * waterDamp(world, lat, lon, smoothM);
}

f32 groundBumpsAt(WorldData& world, f64 lat, f64 lon, f32 smoothM) {
    const f64 z = -lat * 111320.0, x = lon * 111320.0 * std::cos(lat * 3.14159265358979 / 180.0);
    const f32 dw = desertWeight(world, lat, lon);
    // großes Relief + kleine Buckel (30 m, 9 m, 2,7 m)
    f32 gd = std::max(reliefRaw(world, lat, lon, x, z, dw), 0.f)
           + (noise2(x / 30.0 - 31.7, z / 30.0 + 12.9) * 0.7f + noise2(x / 9.0 + 5.5, z / 9.0 + 77.0) * 0.22f
              + noise2(x / 2.7 - 91.1, z / 2.7 + 3.3) * 0.06f) * 0.75f;
    {   // Wüste: Verwehungen
        if (dw > 0.001f) gd += duneAt(x, z) * dw * (mesaAt(world, lat, lon) > 2.f ? 0.15f : 1.f);
        // kleines Relief je nach Boden: Wiesen leicht buckelig, Wälder mit Hügelchen
        // und Wurzelbuckeln, alles mal ruhiger, mal unruhiger (nie gleichförmig)
        if (dw < 0.999f) {
            f32 rough = 0.45f;
            switch (vegetationAt(world, lat, lon)) {
                case Vegetation::Conifer: case Vegetation::Mixed: case Vegetation::Deciduous:
                case Vegetation::TemperateRainforest: case Vegetation::TropicalRainforest: rough = 1.0f; break;
                case Vegetation::OpenWoodland: case Vegetation::TropicalDryForest: rough = 0.8f; break;
                case Vegetation::Tundra: case Vegetation::DryScrub: rough = 0.7f; break;
                case Vegetation::Ice: rough = 0.25f; break;
                default: break;
            }
            const f32 field = std::clamp(0.35f + 0.9f * (noise2(x / 240.0 + 61.0, z / 240.0 - 13.0) + 0.3f), 0.15f, 1.3f);
            const f32 hum = noise2(x / 6.5 - 13.0, z / 6.5 + 29.0) * 0.30f
                          + noise2(x / 14.0 + 7.0, z / 14.0 - 3.0) * 0.45f
                          + noise2(x / 33.0 - 2.0, z / 33.0 + 11.0) * 0.55f;
            gd += hum * rough * field * (1.f - dw);
        }
    }
    return std::max(gd, 0.f) * waterDamp(world, lat, lon, smoothM);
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
} // namespace

// Weich interpolierte Höhe (ohne die Knicke der 1,8-km-Dreiecke)
f32 smoothHeightAt(WorldData& world, f64 lat, f64 lon) {
    const f64 deg = world.info().cellDeg;
    const f64 fr = (90.0 - lat) / deg - 0.5, fc = (lon + 180.0) / deg - 0.5;
    const i64 r = (i64)std::floor(fr), c = (i64)std::floor(fc);
    const f32 v = (f32)(fr - r), u = (f32)(fc - c);
    f32 rows[4];
    for (int i = 0; i < 4; ++i) {
        f32 h[4], l; bool w;
        for (int j = 0; j < 4; ++j) sampleGround(world, r - 1 + i, c - 1 + j, h[j], l, w);
        rows[i] = catmull(h[0], h[1], h[2], h[3], u);
    }
    return catmull(rows[0], rows[1], rows[2], rows[3], v) + mesaAt(world, lat, lon);
}

static f32 detailedHeightBase(WorldData& world, const WorldOrigin& o, f32 x, f32 z, f32 weight, bool* waterOut);

// ── Kleine Tümpel (selten): flache Mulde mit Wasser und Seerosen ──
namespace {
constexpr f32 kPondCell = 180.f;
u32 pondHash(i32 gx, i32 gz, u32 salt) {
    u32 h = (u32)gx * 0x8da6b343u ^ (u32)gz * 0xd8163841u ^ salt;
    h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;
    return h;
}
f32 pondU(u32 h) { return (f32)(h & 0xFFFFFF) / (f32)0x1000000; }
}

Pond pondInCell(WorldData& world, const WorldOrigin& o, i32 gx, i32 gz) {
    Pond p;
    if (pondU(pondHash(gx, gz, 0x71u)) > 0.09f) return p;   // nur in jeder ~11. Zelle
    // Ergebnis merken (Höhenabfragen sind teuer); Ursprung gehört zum Schlüssel
    thread_local std::unordered_map<i64, Pond> cache;
    thread_local f64 cLat = 1e9, cLon = 1e9;
    if (cLat != o.lat0 || cLon != o.lon0 || cache.size() > 8192) { cache.clear(); cLat = o.lat0; cLon = o.lon0; }
    const i64 key = ((i64)gx << 32) ^ (u32)gz;
    if (auto it = cache.find(key); it != cache.end()) return it->second;
    p.cx = (gx + 0.2f + 0.6f * pondU(pondHash(gx, gz, 0x13u))) * kPondCell;
    p.cz = (gz + 0.2f + 0.6f * pondU(pondHash(gx, gz, 0x29u))) * kPondCell;
    p.R  = 4.5f + 6.f * pondU(pondHash(gx, gz, 0x47u));
    p.ph = pondU(pondHash(gx, gz, 0x5au)) * 6.2831f;
    f64 lat, lon;
    o.toLatLon({ p.cx, 0.f, p.cz }, lat, lon);
    const Vegetation v = vegetationAt(world, lat, lon);
    bool ok = v != Vegetation::Desert && v != Vegetation::Ice && v != Vegetation::Water && v != Vegetation::DryScrub
           && waterLevelAt(world, lat, lon) == kNoWater;
    f32 lo = 1e30f, hi = -1e30f;
    if (ok)
        for (int k = 0; k < 8; ++k) {
            const f32 a = k * 0.785f;
            const f32 h = detailedHeightBase(world, o, p.cx + std::cos(a) * p.R * 1.2f, p.cz + std::sin(a) * p.R * 1.2f, 1.f, nullptr);
            lo = std::min(lo, h); hi = std::max(hi, h);
        }
    ok = ok && hi - lo < 0.9f && WorldData::realHeight(lo / o.heightScale) < 2200.f;   // nur auf ebenem Boden
    p.ok = ok;
    p.waterY = lo - 0.18f;
    cache[key] = p;
    return p;
}

// 0 = außerhalb … 1 = Mitte (unregelmäßiger Rand)
f32 pondShape(const Pond& p, f32 x, f32 z) {
    const f32 dx = x - p.cx, dz = z - p.cz;
    const f32 a = std::atan2(dz, dx);
    const f32 R = p.R * (1.f + 0.22f * std::sin(3.f * a + p.ph) + 0.12f * std::sin(5.f * a - p.ph * 1.7f));
    const f32 r = std::sqrt(dx * dx + dz * dz) / R;
    return std::clamp(1.f - r * r, 0.f, 1.f);
}

bool pondAt(WorldData& world, const WorldOrigin& o, f32 x, f32 z, Pond* out) {
    const Pond p = pondInCell(world, o, (i32)std::floor(x / kPondCell), (i32)std::floor(z / kPondCell));
    if (!p.ok) return false;
    if (std::abs(x - p.cx) > p.R * 1.6f || std::abs(z - p.cz) > p.R * 1.6f) return false;
    if (out) *out = p;
    return pondShape(p, x, z) > 0.f;
}

f32 detailedHeight(WorldData& world, const WorldOrigin& o, f32 x, f32 z, f32 weight, bool* waterOut) {
    const f32 h = detailedHeightBase(world, o, x, z, weight, waterOut);
    Pond p;
    if (weight > 0.5f && pondAt(world, o, x, z, &p)) {
        const f32 d = pondShape(p, x, z);
        return h - 1.7f * std::pow(d, 0.7f);   // Mulde: Rand wird zum Ufer
    }
    return h;
}

static f32 detailedHeightBase(WorldData& world, const WorldOrigin& o, f32 x, f32 z, f32 weight, bool* waterOut) {
    f64 lat, lon;
    o.toLatLon({ x, 0.f, z }, lat, lon);
    if (waterOut) {
        f32 g, l; bool w;
        const f64 deg = world.info().cellDeg;
        sampleGround(world, (i64)std::floor((90.0 - lat) / deg), (i64)std::floor((lon + 180.0) / deg), g, l, w);
        *waterOut = w;
    }
    // auch unter Wasser glätten und wellen → Ufer werden weich und unregelmäßig
    const f32 sm = smoothHeightAt(world, lat, lon) * o.heightScale;
    const f32 gd = groundBumpsAt(world, lat, lon, sm / o.heightScale);
    if (weight >= 1.f) return sm + gd;
    // am Rand exakt in das 24-m-Netz des mittleren Rings übergehen (keine Naht)
    const f32 mid = midLattice(world, o, x, z);
    if (weight <= 0.f) return mid;
    return mid + (sm + gd - mid) * weight;
}

f32 midSurface(WorldData& world, const WorldOrigin& o, f32 x, f32 z) {
    f64 lat, lon;
    o.toLatLon({ x, 0.f, z }, lat, lon);
    const f32 sm = smoothHeightAt(world, lat, lon);
    return sm * o.heightScale + largeBumpsAt(world, lat, lon, sm);
}

f32 midLattice(WorldData& world, const WorldOrigin& o, f32 x, f32 z) {
    // gleiche Dreiecksteilung wie das Netz (a,c,b / b,c,d): Diagonale von (j+1,i) nach (j,i+1)
    constexpr f32 S = DetailPatch::kMidSpacing;
    const f32 gx = std::floor(x / S), gz = std::floor(z / S);
    const f32 u = x / S - gx, v = z / S - gz;
    const f32 x0 = gx * S, z0 = gz * S;
    const f32 b = midSurface(world, o, x0 + S, z0), c = midSurface(world, o, x0, z0 + S);
    if (u + v <= 1.f) {
        const f32 a = midSurface(world, o, x0, z0);
        return a + (b - a) * u + (c - a) * v;
    }
    const f32 d = midSurface(world, o, x0 + S, z0 + S);
    return d + (c - d) * (1.f - u) + (b - d) * (1.f - v);
}

DetailPatch::~DetailPatch() { release(); }

void DetailPatch::release() {
    if (m_job.valid()) m_job.wait();   // Hintergrund-Rechnung erst beenden
    if (m_job.valid()) m_job.get();
    if (bgfx::isValid(m_vbh)) bgfx::destroy(m_vbh);
    if (bgfx::isValid(m_ibh)) bgfx::destroy(m_ibh);
    if (bgfx::isValid(m_waterVbh)) bgfx::destroy(m_waterVbh);
    m_vbh = BGFX_INVALID_HANDLE;
    m_ibh = BGFX_INVALID_HANDLE;
    m_waterVbh = BGFX_INVALID_HANDLE;
    m_center = glm::vec2(1e30f);   // beim nächsten update() neu bauen
}

f32 DetailPatch::fadeWeight(f32 x, f32 z) const { return fadeAt(m_p, m_center, x, z); }

f32 DetailPatch::fadeAt(const Params& p, glm::vec2 c, f32 x, f32 z) {
    const f32 hf = p.quads * p.spacing * 0.5f;
    const f32 edge = std::min(hf - std::abs(x - c.x), hf - std::abs(z - c.y));
    const f32 t = std::clamp(edge / p.fade, 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}

glm::vec4 DetailPatch::holeRect() const {
    // fein: ganz aussparen (Rand liegt exakt auf dem mittleren Netz);
    // mittel: die groben Kacheln eine Masche innerhalb des Randes aussparen
    const f32 h = m_p.mid ? half() - m_p.spacing * 1.5f : half();
    return { m_center.x - h, m_center.y - h, m_center.x + h, m_center.y + h };
}

f32 DetailPatch::waterY(f32 x, f32 z, WorldData& world, const WorldOrigin& o) const {
    f64 lat, lon;
    o.toLatLon({ x, 0.f, z }, lat, lon);
    const f32 l = waterLevelAt(world, lat, lon);
    return l == kNoWater ? kNoWater : l * o.heightScale;
}

f32 DetailPatch::groundY(f32 x, f32 z, WorldData& world, const WorldOrigin& o) const {
    const bool inside = valid() && std::abs(x - m_center.x) <= half() && std::abs(z - m_center.y) <= half();
    return detailedHeight(world, o, x, z, inside ? fadeWeight(x, z) : 0.f, nullptr);
}

// Netz auf der CPU berechnen (läuft im Hintergrund, ohne Grafik-Aufrufe)
DetailPatch::Built DetailPatch::compute(Params p, glm::vec2 c, WorldData& world, const WorldOrigin& o) {
    auto fadeWeight = [&](f32 x, f32 z) { return fadeAt(p, c, x, z); };
    const f32 kHalf = p.quads * p.spacing * 0.5f, kSpacing = p.spacing;
    const i32 V = p.quads + 1;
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
            if (p.mid) {   // mittlerer Ring: großes Relief, am Rand in die groben Kacheln
                const f32 w = fadeWeight(x, z);
                const f32 tri = terrainHeightAt(world, lat, lon) * o.heightScale;
                h[k] = w >= 1.f ? midSurface(world, o, x, z) : tri + (midSurface(world, o, x, z) - tri) * w;
                f32 g, l; bool wt;
                const f64 deg = world.info().cellDeg;
                sampleGround(world, (i64)std::floor((90.0 - lat) / deg), (i64)std::floor((lon + 180.0) / deg), g, l, wt);
                water = wt;
            } else
                h[k] = detailedHeight(world, o, x, z, fadeWeight(x, z), &water);
            wat[k] = water;
            const f32 hm = WorldData::realHeight(h[k] / o.heightScale);   // echte Meter für Schnee/Fels im Shader

            TerrainVertex& v = verts[k];
            v.x = x; v.y = h[k]; v.z = z;
            v.heightM = hm;
            v.latDeg  = (f32)lat;
            {   // Waldboden: wo nah Bäume dicht stehen (gleiche Rechnung wie die Bäume)
                f32 nd = 0.f;
                // fein: volle Stärke bis zum Rand (der mittlere Ring macht weiter), mittel: zum Rand aus
                v.forest = forestFloorAt(world, lat, lon, x, z, &nd) * (p.mid ? fadeWeight(x, z) : 1.f);
                v.needle = nd;
            }
            // Farbe wie das grobe Gelände, mit leichten natürlichen Farbtupfern
            // zum Rand hin genau wie das grobe Gelände (keine sichtbare Kante)
            const glm::vec3 base = terrainColorAt(world, lat, lon);
            const glm::vec3 col = p.mid ? base : glm::mix(base, groundTint(x, z, base), fadeWeight(x, z));
            v.abgr = (water ? 0xFFu << 24 : 0u)
                   | (u32)std::clamp(col.b, 0.f, 255.f) << 16
                   | (u32)std::clamp(col.g, 0.f, 255.f) << 8
                   | (u32)std::clamp(col.r, 0.f, 255.f);
        }

    for (i32 i = 0; i < V; ++i)
        for (i32 j = 0; j < V; ++j) {
            const size_t k = (size_t)i * V + j;
            glm::vec3 n(0, 1, 0);
            {
                const f32 hl = h[(size_t)i * V + std::max(j - 1, 0)], hr = h[(size_t)i * V + std::min(j + 1, V - 1)];
                const f32 hu = h[(size_t)std::max(i - 1, 0) * V + j], hd = h[(size_t)std::min(i + 1, V - 1) * V + j];
                n = glm::normalize(glm::vec3(-(hr - hl) / (2.f * kSpacing), 1.f, -(hd - hu) / (2.f * kSpacing)));
            }
            verts[k].nx = n.x; verts[k].ny = n.y; verts[k].nz = n.z;
        }


    // Wasserfläche (Wasserspiegel je Zelle zwischenspeichern – viele Punkte teilen sich Zellen)
    std::vector<WaterVertex> wv((size_t)V * V);
    const f64 deg = world.info().cellDeg;
    std::unordered_map<i64, f32> levelCache;
    std::unordered_map<i64, glm::vec2> flowCache;
    bool anyWater = false;
    for (i32 i = 0; i < V; ++i)
        for (i32 j = 0; j < V; ++j) {
            const size_t k = (size_t)i * V + j;
            const f32 x = verts[k].x, z = verts[k].z;
            f64 lat, lon;
            o.toLatLon({ x, 0.f, z }, lat, lon);
            const i64 r = (i64)std::floor((90.0 - lat) / deg), cc = (i64)std::floor((lon + 180.0) / deg);
            const i64 key = (r << 32) ^ (cc & 0xFFFFFFFF);
            auto it = levelCache.find(key);
            f32 level;
            if (it == levelCache.end()) { level = waterLevelAt(world, lat, lon); levelCache[key] = level; }
            else level = it->second;
            WaterVertex& w = wv[k];
            w.x = x; w.z = z; w.pad = 0.f; w.fx = w.fz = 0.f;
            if (level != kNoWater) {
                auto fi = flowCache.find(key);
                const glm::vec2 f = fi != flowCache.end() ? fi->second : (flowCache[key] = waterFlowAt(world, lat, lon));
                w.fx = f.x; w.fz = f.y;
            }
            if (level == kNoWater) { w.y = kNoWater; w.depth = 0.f; }   // unten im zweiten Durchgang
            else {
                const f32 ly = level * o.heightScale;
                w.y = ly;
                w.depth = std::max((ly - h[k]) / o.heightScale, 0.f);
                anyWater |= ly > h[k];
            }
            // Alpha = 0.5 + Tiefe/4 m: der Shader färbt Seegrund/nassen Sand
            // entlang der echten (weichen) Uferlinie statt dreieckig
            verts[k].abgr = (verts[k].abgr & 0x00FFFFFFu) | (level == kNoWater ? 0u
                          : shoreAlpha((level * o.heightScale - h[k]) / o.heightScale));
        }
    // Punkte ohne Wasser: immer unter dem benachbarten Spiegel und unter dem
    // Land verstecken → keine hellen Splitter/Linien am Hang
    {
        // Wasser liegt IMMER waagerecht: wo der Spiegel zwischen Nachbarpunkten
        // springt (Gebirgsbach, Gletscher), keine schräge Wasserfläche zeichnen
        {
            std::vector<u8> steep(wv.size(), 0);
            const f32 maxStep = 1.2f * o.heightScale;
            for (i32 i = 0; i < V; ++i)
                for (i32 j = 0; j < V; ++j) {
                    const size_t k = (size_t)i * V + j;
                    if (wv[k].y == kNoWater) continue;
                    const i32 nb[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
                    for (const auto& d : nb) {
                        const i32 ii = i + d[0], jj = j + d[1];
                        if (ii < 0 || jj < 0 || ii >= V || jj >= V) continue;
                        const size_t n = (size_t)ii * V + jj;
                        if (wv[n].y != kNoWater && std::abs(wv[n].y - wv[k].y) > maxStep) { steep[k] = 1; break; }
                    }
                }
            for (size_t k = 0; k < wv.size(); ++k)
                if (steep[k]) { wv[k].y = kNoWater; wv[k].depth = 0.f; verts[k].abgr &= 0x00FFFFFFu; }
        }
        std::vector<u8> has(wv.size());
        for (size_t k = 0; k < wv.size(); ++k) has[k] = wv[k].y != kNoWater;
        for (i32 i = 0; i < V; ++i)
            for (i32 j = 0; j < V; ++j) {
                const size_t k = (size_t)i * V + j;
                if (has[k]) continue;
                f32 nearL = 1e30f;
                for (i32 di = -1; di <= 1; ++di)
                    for (i32 dj = -1; dj <= 1; ++dj) {
                        const i32 ii = i + di, jj = j + dj;
                        if (ii < 0 || jj < 0 || ii >= V || jj >= V) continue;
                        const size_t n = (size_t)ii * V + jj;
                        if (has[n]) nearL = std::min(nearL, wv[n].y);
                    }
                wv[k].y = std::min(h[k], nearL) - 25.f;
                if (nearL < 1e29f)   // Land neben Wasser: Höhe über dem Nachbarspiegel
                    verts[k].abgr = (verts[k].abgr & 0x00FFFFFFu) | shoreAlpha((nearL - h[k]) / o.heightScale);
            }
    }
    Built r;
    // Tümpel: Ufer/Grund wie am See färben (nasser Rand, Seegrund)
    for (size_t k = 0; k < verts.size() && !p.mid; ++k) {
        Pond pd;
        if (!pondAt(world, o, verts[k].x, verts[k].z, &pd)) continue;
        verts[k].abgr = (verts[k].abgr & 0x00FFFFFFu) | shoreAlpha((pd.waterY - h[k]) / o.heightScale);
    }
    r.c = c; r.verts = std::move(verts); r.water = std::move(wv); r.anyWater = anyWater;
    return r;
}

// Fertiges Netz auf die Grafikkarte laden und übernehmen
void DetailPatch::upload(Built& r) {
    const i32 V = m_p.quads + 1, kQuads = m_p.quads;
    m_center = r.c;
    auto& verts = r.verts; auto& wv = r.water; const bool anyWater = r.anyWater;
    if (bgfx::isValid(m_waterVbh)) bgfx::destroy(m_waterVbh);
    m_waterVbh = BGFX_INVALID_HANDLE;
    if (bgfx::isValid(m_vbh)) bgfx::destroy(m_vbh);
    m_vbh = bgfx::createVertexBuffer(
        bgfx::copy(verts.data(), (u32)(verts.size() * sizeof(TerrainVertex))), TerrainVertex::layout);

    if (anyWater)
        m_waterVbh = bgfx::createVertexBuffer(
            bgfx::copy(wv.data(), (u32)(wv.size() * sizeof(WaterVertex))), WaterVertex::layout);

    if (!bgfx::isValid(m_ibh)) {
        std::vector<u32> idx;
        idx.reserve((size_t)kQuads * kQuads * 6);
        for (i32 i = 0; i < kQuads; ++i)
            for (i32 j = 0; j < kQuads; ++j) {
                const u32 a = (u32)(i * V + j), b = a + 1, cc = a + (u32)V, d = cc + 1;
                idx.insert(idx.end(), { a, cc, b, b, cc, d });
            }
        if (V * V < 65536) {
            std::vector<u16> i16(idx.begin(), idx.end());
            m_ibh = bgfx::createIndexBuffer(bgfx::copy(i16.data(), (u32)(i16.size() * sizeof(u16))));
        } else
            m_ibh = bgfx::createIndexBuffer(bgfx::copy(idx.data(), (u32)(idx.size() * sizeof(u32))), BGFX_BUFFER_INDEX32);
    }
}


void DetailPatch::update(const glm::vec3& focus, WorldData& world, const WorldOrigin& o) {
    // fertig gerechnetes Netz übernehmen
    if (m_job.valid() && m_job.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        Built r = m_job.get();
        upload(r);
    }
    const f32 sp = m_p.spacing;
    const glm::vec2 c(std::round(focus.x / sp) * sp, std::round(focus.z / sp) * sp);
    if (valid() && glm::length(c - m_center) < m_p.recenter) return;
    if (!valid()) {   // erstes Mal (oder nach dem Teleport): sofort
        if (m_job.valid()) m_job.wait();
        if (m_job.valid()) m_job.get();
        Built r = compute(m_p, c, world, o);
        upload(r);
        return;
    }
    // sonst im Hintergrund neu rechnen – das Spiel läuft ohne Ruckler weiter
    if (!m_job.valid())
        m_job = std::async(std::launch::async, [p = m_p, c, &world, o] { return compute(p, c, world, o); });
}

void DetailPatch::drawWater(bgfx::ViewId view, bgfx::ProgramHandle program) const {
    if (!bgfx::isValid(m_waterVbh)) return;
    bgfx::setVertexBuffer(0, m_waterVbh);
    bgfx::setIndexBuffer(m_ibh);
    bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_DEPTH_TEST_LESS
                   | BGFX_STATE_BLEND_ALPHA | BGFX_STATE_MSAA);
    bindShadowMap();
    bgfx::submit(view, program);
}

void DetailPatch::draw(bgfx::ViewId view, bgfx::ProgramHandle program) const {
    if (!valid()) return;
    bgfx::setVertexBuffer(0, m_vbh);
    bgfx::setIndexBuffer(m_ibh);
    bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_WRITE_Z
                   | BGFX_STATE_DEPTH_TEST_LESS | BGFX_STATE_MSAA);
    bindShadowMap();
    bindForestFloor();
    bgfx::submit(view, program);
}

} // namespace wg
