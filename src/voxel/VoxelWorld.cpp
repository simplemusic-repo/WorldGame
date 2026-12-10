#include "voxel/VoxelWorld.h"
#include "core/Log.h"
#include "renderer/Frustum.h"
#include "terrain/DetailPatch.h"
#include "vegetation/Trees.h"
#include "world/WorldData.h"
#include "world/CityGrid.h"

#include <SDL.h>
#include <algorithm>
#include <climits>
#include <unordered_set>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace wg {

bgfx::VertexLayout BlockVertex::layout;
void BlockVertex::initLayout() {
    layout.begin()
        .add(bgfx::Attrib::Position,  3, bgfx::AttribType::Float)
        .add(bgfx::Attrib::Color0,    4, bgfx::AttribType::Uint8, true)
        .add(bgfx::Attrib::TexCoord3, 4, bgfx::AttribType::Uint8, true)   // normiert (überall unterstützt), im Shader ×255
        .end();
}

namespace {

constexpr i32 C  = VoxelWorld::kChunk;
constexpr i32 CP = VoxelWorld::kChunk + 2;   // mit Rand

inline u32 hash3(i32 x, i32 y, u32 s) {
    u32 h = (u32)x * 0x8da6b343u ^ (u32)y * 0xd8163841u ^ s * 0xcb1ab31fu;
    h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;
    return h;
}
inline f32 u01(u32 h) { return (f32)(h & 0xFFFFFF) / (f32)0x1000000; }

struct Rng {
    u32 s;
    explicit Rng(u32 seed) : s(seed ? seed : 1u) {}
    u32 next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    f32 f() { return u01(next()); }
    i32 i(i32 lo, i32 hi) { return lo + (i32)(f() * (f32)(hi - lo + 1)); }
};

inline u32 packTint(const glm::vec3& c, f32 ao) {
    auto b = [](f32 v) { return (u32)std::clamp((i32)std::lround(v * 255.f), 0, 255); };
    return b(c.r * 0.5f) | (b(c.g * 0.5f) << 8) | (b(c.b * 0.5f) << 16) | (b(ao) << 24);
}

// ── Säulen: Höhe, Wasser, Material, Biomfarbe ──────────────
struct Col {
    i32 top = 0;            // oberster fester Block
    i32 wtop = INT_MIN;     // Wasser füllt top+1 … wtop-1
    f32 wlv = 0.f;          // echter Wasserspiegel (m) – grobe Stufen zeichnen die Fläche dort
    u8  surf = BGrass, sub = BDirt, subN = 3;
    u8  rock = BStone;      // Fels darunter und an Steilwänden (trocken: Sandstein, passt zum Sand)
    i32 deck = INT_MIN;     // Brücke: Fahrbahnplatte in dieser Höhe (darunter Wasser/Tal)
    u8  deckB = 0, rail = 0;   // Material der Platte; Gleis obenauf
    u8  slab = 0;           // Halbblock auf der Fahrbahn (sanfte Steigung)
    u8  ramp = 0;           // Rampe auf der Fahrbahn: führt eine Blockstufe hinauf
    i32 tunLo = 0, tunHi = -1;   // Tunnel: diese Höhen sind hohl (Straße/Gleis durch den Berg)
    u8  paved = 0;          // 1 Straße, 2 Gleis (Fahrbahn/Schotterbett, nicht Brücke)
    bool between = false;   // zwischen zwei parallelen Strecken aufgefüllt
    bool flowers = false;   // Verkehrsinsel/Kreisverkehr: Wiese mit Blumen, eben auf Fahrbahnhöhe
    // Angleichungsstreifen neben einer Strecke (mind. ein Block breit): schräge Fläche mit diesen Eckhöhen
    bool skirt = false;
    f32  skH[4] = { 0.f, 0.f, 0.f, 0.f };   // Ecken (x0,z0) (x1,z0) (x1,z1) (x0,z1), Meter
    RoadSeg skSeg{};                        // Strecke, an deren Bankett die Fläche beginnt
    u8   skLook = BGrass;                   // Oberseite des angrenzenden Blocks (Textur)
    glm::vec3 skTint{ 1.f };
    glm::vec2 pdir{ 0.f };  // Richtung der Straße/des Gleises hier
    bool pillar = false;    // Brückenpfeiler bis zum Grund
    bool noTree = false;    // Straße/Gleis/Böschung: hier wächst nichts
    u8  canopyLeaf = 0;     // ferne Stufen: Laub als Waldmasse
    i16 canopyH = 0;        // Blöcke Laub über dem Boden (ferne Stufen)
    glm::vec3 tint{ 1.f };
    f32 fc = 0.f, needle = 0.f, hm = 0.f, treeLine = 0.f;
    bool desert = false, savanna = false, tropical = false;
    f32 lone = 0.f, bush = 0.f, level = kNoWater;
};

struct Gen {
    WorldData* W;
    WorldOrigin o;

    Col column(i32 bx, i32 bz, i32 S, i32 L) const {
        const f32 x = ((f32)bx + 0.5f) * (f32)S, z = ((f32)bz + 0.5f) * (f32)S;
        bool wf = false;
        const f32 h = detailedHeight(*W, o, x, z, 1.f, &wf);
        f64 lat, lon;
        o.toLatLon({ x, 0.f, z }, lat, lon);
        Col c;
        c.top = (i32)std::floor(h / (f32)S);
        const f32 lv = waterLevelAt(*W, lat, lon);
        c.level = lv == kNoWater ? kNoWater : lv * o.heightScale;
        // Wasser überall, wo der Boden unter dem Wasserspiegel der Umgebung liegt (wie die alte
        // Landschaft: das Ufer entsteht, wo das Gelände die Wasserfläche schneidet)
        f32 wl = c.level;
        (void)wf;
        Pond pd;
        if (S <= 2 && pondAt(*W, o, x, z, &pd)) wl = std::max(wl, pd.waterY);
        // Wasser füllt alle Blöcke bis zur Stufe des Spiegels; die Fläche liegt 10 % unter der Oberkante
        // des Uferblocks (man kommt bequem heraus, das Ufer ist eine flache Kante statt einer Wand)
        if (wl != kNoWater) {
            const i32 wt = (i32)std::floor(wl + 0.5f);          // Wasser in den Blöcken … wt-1, wt
            const f32 surf = (f32)wt + 0.9f;                     // Wasseroberfläche (m)
            if (S == 1) {
                if (wt > c.top) { c.wtop = wt + 1; c.wlv = surf; }
            } else if (h < (f32)wt + std::min(0.5f * (f32)S, 1.5f)) {   // nur Land knapp über dem Spiegel (sonst überflutet die grobe Stufe ganze Niederungen)
                // (auch Land knapp über dem Spiegel: grob auf die Blockgröße gerundet würde es meterhoch
                //  aus dem Wasser ragen und beim Näherkommen verschwinden – Sandbänke blitzen sonst durch)
                // grobe Stufe: gleiche Uferlinie wie fein (Boden unter der Stufe = unter Wasser), Grund unter
                // die Fläche drücken und die Fläche auf denselben Spiegel legen – nichts ragt fern heraus
                c.top = std::min(c.top, (i32)std::floor(surf / (f32)S) - 1);
                c.wtop = (i32)std::floor(surf / (f32)S) + 1;
                c.wlv = surf;
            }
        }

        const BiomeSpot b = biomeAt(*W, lat, lon);
        c.desert = b.desert; c.savanna = b.savanna; c.tropical = b.tropical; c.lone = b.lone; c.bush = b.bush;
        c.hm = WorldData::realHeight(h / o.heightScale);
        c.treeLine = b.snowM - 900.f;
        c.fc = b.cover > 0.05f ? forestCoverAt(b.cover, x, z) : 0.f;
        c.needle = std::clamp(standNeedleAt(x, z, b.needle) + std::clamp((c.hm - (c.treeLine - 500.f)) / 500.f, 0.f, 1.f), 0.f, 1.f);
        const f32 n1 = gradientNoise(x / 37.0 + 3.0, z / 37.0 - 5.0);
        const f32 n2 = gradientNoise(x / 23.0 - 11.0, z / 23.0 + 2.0);
        const bool under = c.wtop > c.top + 1;
        if (b.desert || b.savanna) c.rock = BSandstone;

        if (under) {
            c.surf = (wl - h < 4.f) ? BSand : (n1 > 0.f ? BGravel : BDirt);   // flaches Wasser: Sandgrund
            c.sub = c.surf == BSand ? BSand : BDirt;
        } else if (c.hm > b.snowM + n1 * 260.f) {
            c.surf = BSnow; c.sub = c.rock; c.subN = 1;
        } else if (c.hm > c.treeLine + 150.f + n1 * 200.f) {
            c.surf = n2 > 0.22f ? BScree : (n2 < -0.28f ? BGravel : (n1 > 0.2f ? BGrass : c.rock));
            c.sub = c.rock; c.subN = 1;
        } else if (b.desert) {
            c.surf = n1 > 0.32f ? BDryEarth : BSand; c.sub = BSand; c.subN = 4;
        } else if (c.level != kNoWater && h < c.level + 2.6f + n1 * 0.8f && !under) {
            c.surf = BSand; c.sub = BSand; c.subN = 3;   // Strand
        } else if (c.fc > 0.45f) {
            c.surf = BForest;
        } else if (b.savanna && n1 > 0.35f) {
            c.surf = BDryEarth;
        } else {
            c.surf = BGrass;
        }
        // Biomfarbe für Gras und Laub
        glm::vec3 t(0.86f, 0.90f, 0.80f);   // gemäßigt: etwas ruhiger als das Tileset
        if (b.tropical)                 t = { 0.82f, 1.04f, 0.78f };
        else if (b.savanna || b.desert) t = { 1.22f, 1.02f, 0.56f };
        else if (c.needle > 0.6f)       t = { 0.86f, 0.96f, 0.84f };
        if (c.hm > c.treeLine - 300.f && !b.tropical) t *= glm::vec3(1.02f, 0.94f, 0.72f);   // Almwiese
        c.tint = t * (1.f + 0.08f * n1);

        // ferne Stufen: Wald als blockige Laubmasse
        if (L >= 1 && L <= 4 && !under && c.fc > 0.32f && (c.surf == BForest || c.surf == BGrass)) {
            const u32 hh = hash3(bx, bz, 0x77u + (u32)L);
            const f32 f = std::clamp((c.fc - 0.32f) / 0.28f, 0.f, 1.f);   // wie die nahen Bäume: erst ab richtigem Wald
            if (u01(hh) < f * (0.55f + 0.4f * c.fc)) {
                const f32 hM = (c.needle > 0.5f ? 12.f : 9.f) + 6.f * u01(hh >> 3);
                c.canopyH = (i16)std::max(1, (i32)std::lround(hM / (f32)S));
                c.canopyLeaf = b.tropical ? BLeafJungle : (c.needle > 0.5f ? BLeafSpruce : BLeafOak);
            }
        }
        return c;
    }
};

// ── Bäume (nur 1-m-Stufe) ──────────────────────────────────
enum TreeType : u8 { TOak, TBirch, TSpruce, TFir, TPine, TJungle, TAcacia, TPalm, TBush, TDead, TBanana };
struct TreeSpec { i32 x, y, z; u8 type, leaf; u32 seed; };

template <class SetFn>
void placeTree(const TreeSpec& t, SetFn&& set) {
    Rng r(t.seed);
    auto log = [&](i32 x, i32 y, i32 z, u8 b) { set(x, y, z, b, true); };
    auto leaf = [&](i32 x, i32 y, i32 z) { set(x, y, z, t.leaf, false); };
    auto blobAt = [&](f32 cx, f32 cy, f32 cz, f32 rx, f32 ry, f32 holes) {
        const i32 ix = (i32)std::ceil(rx), iy = (i32)std::ceil(ry);
        for (i32 dy = -iy; dy <= iy; ++dy)
            for (i32 dz = -ix; dz <= ix; ++dz)
                for (i32 dx = -ix; dx <= ix; ++dx) {
                    const f32 fx = (f32)dx + 0.5f - (cx - std::floor(cx)), fz = (f32)dz + 0.5f - (cz - std::floor(cz));
                    const f32 fy = (f32)dy;
                    const f32 d = (fx * fx + fz * fz) / (rx * rx) + fy * fy / (ry * ry);
                    if (d > 1.f) continue;
                    if (d > 0.55f && r.f() < holes) continue;   // ausgefranster Rand
                    leaf((i32)std::floor(cx) + dx, (i32)std::floor(cy) + dy, (i32)std::floor(cz) + dz);
                }
    };
    const i32 x = t.x, y = t.y, z = t.z;
    switch (t.type) {
    case TOak: {
        const i32 h = r.i(4, 7);
        const f32 rr = 2.2f + 1.2f * r.f();
        blobAt((f32)x + 0.5f, (f32)(y + h), (f32)z + 0.5f, rr, rr * (0.75f + 0.2f * r.f()), 0.4f);
        // 1–3 Äste mit eigenem kleinen Laubballen
        const i32 nb = r.i(1, 3);
        for (i32 k = 0; k < nb; ++k) {
            const f32 a = r.f() * 6.2832f;
            const i32 dx = (i32)std::lround(std::cos(a) * 2.f), dz = (i32)std::lround(std::sin(a) * 2.f);
            const i32 by = y + h - 2 - r.i(0, 1);
            log(x + dx / 2, by, z + dz / 2, BLogOak);
            log(x + dx, by + 1, z + dz, BLogOak);
            blobAt((f32)(x + dx) + 0.5f, (f32)(by + 2), (f32)(z + dz) + 0.5f, 1.6f, 1.2f, 0.45f);
        }
        for (i32 k = 0; k < h; ++k) log(x, y + k, z, r.f() < 0.12f ? BLogMoss : BLogOak);
        break;
    }
    case TBirch: {
        const i32 h = r.i(5, 8);
        blobAt((f32)x + 0.5f, (f32)(y + h - 1), (f32)z + 0.5f, 1.8f + 0.5f * r.f(), 2.4f, 0.35f);
        for (i32 k = 0; k < h; ++k) log(x, y + k, z, BLogBirch);
        break;
    }
    case TSpruce: case TFir: {
        // Etagen von unten breit nach oben schmal, abwechselnd weit/eng (gestufte Zweige);
        // der Stamm endet unter der Spitze, oben ein Nadelkreuz und eine Spitze aus Nadeln
        const i32 h = t.type == TSpruce ? r.i(9, 15) : r.i(8, 12);
        const i32 start = r.i(2, 3);
        const f32 wide = t.type == TFir ? 0.62f : 0.46f;
        for (i32 k = start; k <= h; ++k) {
            const f32 u = (f32)(h - k) / (f32)(h - start + 1);
            const bool narrow = (k - start) % 2 == 1;
            f32 rr = 1.05f + u * (2.0f + 2.4f * wide) * (narrow ? 0.70f : 1.f);
            if (k >= h - 1) rr = 1.05f;   // oben: Kreuz aus Nadeln
            const i32 ir = (i32)std::ceil(rr);
            for (i32 dz = -ir; dz <= ir; ++dz)
                for (i32 dx = -ir; dx <= ir; ++dx) {
                    const f32 d = std::sqrt((f32)(dx * dx + dz * dz));
                    if (d > rr) continue;
                    if (d > rr - 0.9f && r.f() < 0.28f) continue;
                    leaf(x + dx, y + k, z + dz);
                }
        }
        leaf(x, y + h + 1, z);
        if (t.type == TSpruce) leaf(x, y + h + 2, z);
        for (i32 k = 0; k < h - 2; ++k) log(x, y + k, z, BLogSpruce);
        break;
    }
    case TPine: {
        const i32 h = r.i(9, 13);
        blobAt((f32)x + 0.5f, (f32)(y + h), (f32)z + 0.5f, 2.4f + r.f(), 1.3f, 0.35f);
        if (r.f() < 0.6f) blobAt((f32)x + 0.5f + (r.f() - 0.5f) * 2.f, (f32)(y + h - 3), (f32)z + 0.5f + (r.f() - 0.5f) * 2.f, 1.6f, 0.9f, 0.4f);
        for (i32 k = 0; k < h; ++k) log(x, y + k, z, BLogOak);
        break;
    }
    case TJungle: {
        // Urwaldriese: Brettwurzeln, schlanker hoher Stamm, breite flache Krone in zwei Lagen,
        // Seitenäste mit eigenen Laubballen, Lianen hängen aus der Krone
        const i32 h = r.i(9, 17);
        const bool thick = h > 12 && r.f() < 0.6f;
        const f32 cx = (f32)x + (thick ? 1.f : 0.5f), cz = (f32)z + (thick ? 1.f : 0.5f);
        const f32 rr = 3.0f + 1.1f * r.f();
        blobAt(cx, (f32)(y + h), cz, rr, 1.5f, 0.35f);
        blobAt(cx + (r.f() - 0.5f) * 2.f, (f32)(y + h + 1), cz + (r.f() - 0.5f) * 2.f, rr * 0.6f, 1.0f, 0.4f);
        const i32 nb = r.i(1, 3);
        for (i32 k = 0; k < nb; ++k) {
            const f32 a = r.f() * 6.2832f;
            const i32 dx = (i32)std::lround(std::cos(a) * 2.f), dz = (i32)std::lround(std::sin(a) * 2.f);
            const i32 by = y + h - 3 - r.i(0, 3);
            log(x + dx / 2, by, z + dz / 2, BLogMoss);
            log(x + dx, by + 1, z + dz, BLogMoss);
            blobAt((f32)(x + dx) + 0.5f, (f32)(by + 2), (f32)(z + dz) + 0.5f, 1.7f, 0.9f, 0.4f);
        }
        // Lianen: einzelne Laubstränge hängen am Kronenrand herab
        const i32 nv = r.i(2, 5);
        for (i32 k = 0; k < nv; ++k) {
            const f32 a = r.f() * 6.2832f, d = rr * (0.6f + 0.3f * r.f());
            const i32 vx = (i32)std::floor(cx + std::cos(a) * d), vz = (i32)std::floor(cz + std::sin(a) * d);
            const i32 len = r.i(2, 6);
            for (i32 q = 1; q <= len; ++q) leaf(vx, y + h - 1 - q, vz);
        }
        for (i32 k = 0; k < h; ++k) {
            const u8 bark = k < 3 ? BLogMoss : BLogOak;
            log(x, y + k, z, bark);
            if (thick) { log(x + 1, y + k, z, bark); log(x, y + k, z + 1, bark); log(x + 1, y + k, z + 1, bark); }
        }
        // Brettwurzeln am Fuß
        const i32 w = thick ? 2 : 1;
        for (i32 q = 0; q < 4; ++q) {
            if (r.f() < 0.35f) continue;
            const i32 dx = q == 0 ? w : q == 1 ? -1 : 0, dz = q == 2 ? w : q == 3 ? -1 : 0;
            log(x + dx + (q >= 2 && thick ? r.i(0, 1) : 0), y, z + dz + (q < 2 && thick ? r.i(0, 1) : 0), BLogMoss);
            if (r.f() < 0.5f) log(x + dx, y + 1, z + dz, BLogMoss);
        }
        break;
    }
    case TBanana: {
        // Bananenstaude: kurzer grüner Scheinstamm, große Blätter schräg nach oben und außen
        const i32 h = r.i(2, 3);
        for (i32 k = 0; k < h; ++k) log(x, y + k, z, BLogMoss);
        const i32 ty = y + h;
        leaf(x, ty, z);
        for (i32 d = 0; d < 4; ++d) {
            if (r.f() < 0.2f) continue;
            const i32 dx = d == 0 ? 1 : d == 1 ? -1 : 0, dz = d == 2 ? 1 : d == 3 ? -1 : 0;
            leaf(x + dx, ty, z + dz);
            leaf(x + dx * 2, ty + (r.f() < 0.5f ? 1 : 0), z + dz * 2);
        }
        break;
    }
    case TAcacia: {
        const i32 h = r.i(4, 6);
        const f32 a = r.f() * 6.2832f;
        const i32 ox = (i32)std::lround(std::cos(a) * 2.f), oz = (i32)std::lround(std::sin(a) * 2.f);
        for (i32 k = 0; k < h; ++k) {
            const f32 u = (f32)k / (f32)h;
            log(x + (i32)std::lround(ox * u * u), y + k, z + (i32)std::lround(oz * u * u), BLogOak);
        }
        {   // Schirmkrone: breite untere Lage, darüber eine kleinere gewölbte (nicht nur eine Blockschicht)
            const f32 R = 3.2f + r.f();
            const f32 cx = (f32)(x + ox) + 0.5f, cz = (f32)(z + oz) + 0.5f;
            blobAt(cx, (f32)(y + h), cz, R, 0.9f, 0.3f);
            blobAt(cx + (r.f() - 0.5f), (f32)(y + h + 1), cz + (r.f() - 0.5f), R * 0.72f, 0.9f, 0.25f);
            if (R > 3.6f) blobAt(cx, (f32)(y + h + 2), cz, R * 0.38f, 0.9f, 0.2f);
        }
        break;
    }
    case TPalm: {
        // Kokospalme: schlanker, gebogener Stamm, Wedel in acht Richtungen, außen hängend
        const i32 h = r.i(6, 10);
        const f32 a = r.f() * 6.2832f;
        const f32 lx = std::cos(a), lz = std::sin(a);
        const f32 lean = 0.6f + 0.5f * r.f();
        i32 tx = x, tz = z;
        for (i32 k = 0; k < h; ++k) {
            tx = x + (i32)std::lround(lx * lean * (f32)k * k / (f32)(h * h));
            tz = z + (i32)std::lround(lz * lean * (f32)k * k / (f32)(h * h));
            log(tx, y + k, tz, BLogBirch);
        }
        const i32 ty = y + h;
        leaf(tx, ty, tz);
        leaf(tx, ty + 1, tz);
        static const i32 kDx[8] = { 1, -1, 0, 0, 1, 1, -1, -1 }, kDz[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };
        for (i32 d = 0; d < 8; ++d) {
            const bool diag = d >= 4;
            const i32 len = diag ? r.i(2, 3) : r.i(3, 4);
            static const i32 kDrop[5] = { 0, 0, 0, -1, -2 };
            for (i32 k = 1; k <= len; ++k) leaf(tx + kDx[d] * k, ty + (diag ? (k >= 3 ? -1 : 0) : kDrop[k]), tz + kDz[d] * k);
        }
        break;
    }
    case TBush:
        blobAt((f32)x + 0.5f, (f32)y, (f32)z + 0.5f, 1.2f + 0.6f * r.f(), 1.0f, 0.3f);
        break;
    case TDead: {
        const i32 h = r.i(3, 6);
        for (i32 k = 0; k < h; ++k) log(x, y + k, z, BLogSpruce);
        log(x + 1, y + h - 1, z, BLogSpruce);
        log(x - 1, y + h - 2, z + 1, BLogSpruce);
        break;
    }
    }
}

constexpr i32 kTreeCell = 5;    // ein möglicher Baum je 5 × 5 m
constexpr i32 kTreeReach = 5;   // Kronen ragen höchstens so weit über die Säule hinaus
constexpr i32 kTreeTall = 24;

void collectTrees(const Gen& g, i32 bx0, i32 bz0, std::vector<TreeSpec>& out, const std::vector<VoxelWorld::Village>& villages) {
    const i32 x0 = bx0 - 1 - kTreeReach, z0 = bz0 - 1 - kTreeReach;
    const i32 x1 = bx0 + C + kTreeReach, z1 = bz0 + C + kTreeReach;
    for (i32 gz = (i32)std::floor((f32)z0 / kTreeCell); gz <= (i32)std::floor((f32)z1 / kTreeCell); ++gz)
        for (i32 gx = (i32)std::floor((f32)x0 / kTreeCell); gx <= (i32)std::floor((f32)x1 / kTreeCell); ++gx) {
            const u32 h = hash3(gx, gz, 0x7ee5u);
            const i32 tx = gx * kTreeCell + (i32)(u01(h >> 4) * kTreeCell), tz = gz * kTreeCell + (i32)(u01(h >> 9) * kTreeCell);
            if (tx < x0 || tx > x1 || tz < z0 || tz > z1) continue;
            bool inVillage = false;
            for (const auto& vg : villages)
                if (tx >= vg.x0 && tx <= vg.x1 && tz >= vg.z0 && tz <= vg.z1) inVillage = true;
            if (inVillage) continue;   // im Dorf keine wilden Bäume
            const f32 r0 = u01(h);
            if (r0 > 0.92f) continue;   // schnell: die meisten Zellen fallen weg
            const Col c = g.column(tx, tz, 1, 0);
            if (c.wtop > c.top + 1) continue;
            if (c.surf != BGrass && c.surf != BForest && c.surf != BDirt && c.surf != BDryEarth && c.surf != BSand) continue;
            if (c.hm > c.treeLine + 120.f) continue;
            // Wald nach den echten Walddaten, Ränder laufen locker aus; auf offenem Land nur
            // wenige Bäume (ein paar je Hektar), und die stehen in kleinen Gruppen beisammen
            auto ss = [](f32 a, f32 b, f32 v) { const f32 t = std::clamp((v - a) / (b - a), 0.f, 1.f); return t * t * (3.f - 2.f * t); };
            const f32 clump = ss(0.58f, 0.78f, gradientNoise(tx / 90.0 + 31.0, tz / 90.0 - 17.0) * 0.5f + 0.5f);
            const f32 forest = ss(0.28f, 0.6f, c.fc);
            const f32 pTree = forest * (0.18f + 0.62f * c.fc) + (1.f - forest) * c.lone * (0.12f + 2.6f * clump);
            const f32 edge = ss(0.15f, 0.35f, c.fc) * (1.f - ss(0.45f, 0.7f, c.fc));   // Waldrand
            f32 pBush = c.bush * (0.3f + 2.4f * clump) * (1.f - forest) + 0.06f * edge;
            if (c.tropical) pBush += 0.30f * forest + 0.05f;   // dichtes Unterholz im Regenwald
            TreeSpec t{ tx, c.top + 1, tz, TOak, BLeafOak, hash3(tx, tz, 0x51u) };
            const u32 h2 = hash3(tx, tz, 0x9au);
            if (r0 < pTree) {
                if (c.surf == BSand && !c.desert && !(c.tropical && c.level != kNoWater)) continue;
                if (c.tropical) {
                    // Tropen: im Wald Urwaldriesen mit Palmen und Bananenstauden dazwischen;
                    // am Strand und auf offenem Land vor allem Kokospalmen
                    const f32 q = u01(h2 >> 5);
                    t.leaf = BLeafJungle;
                    if (c.surf == BSand) t.type = TPalm;
                    else if (forest > 0.5f) t.type = q < 0.72f ? TJungle : (q < 0.84f ? TPalm : TBanana);
                    else t.type = q < 0.45f ? TPalm : (q < 0.75f ? TJungle : TBanana);
                }
                else if (c.savanna) { t.type = TAcacia; t.leaf = BLeafOak; }
                else if (c.desert) {
                    if (c.level == kNoWater) continue;
                    t.type = TPalm; t.leaf = BLeafJungle;
                } else if (u01(h2) < c.needle) {
                    const f32 f = gradientNoise(tx / 210.0 + 4.0, tz / 210.0 - 9.0);
                    t.type = f > 0.18f ? TPine : (f < -0.2f ? TFir : TSpruce);
                    t.leaf = BLeafSpruce;
                } else {
                    t.type = u01(h2 >> 7) < 0.22f ? TBirch : TOak;
                    t.leaf = t.type == TBirch ? BLeafBirch : BLeafOak;
                    const f32 au = gradientNoise(tx / 300.0 - 71.0, tz / 300.0 + 13.0) * 0.5f + 0.5f;
                    if (au > 0.80f || u01(h2 >> 3) < 0.01f) t.leaf = BLeafAutumn;
                }
                if (!c.tropical && u01(h2 >> 12) < 0.015f) t.type = TDead;
            } else if (r0 < pTree + pBush) {
                if (c.surf == BSand) continue;
                t.type = TBush;
                t.leaf = c.tropical ? BLeafJungle : BLeafOak;
            } else continue;
            out.push_back(t);
        }
}

// ── Häuser ──────────────────────────────────────────────────
// set(x, y, z, b, mode): mode 0 = überschreiben, 1 = nur in Luft/Wasser (Fundament, Pflanzen)
// ground(x, z): oberster Boden der Säule (INT_MIN = außerhalb dieses Stücks)
template <class SetFn, class GroundFn>
void buildHouse(const VoxelWorld::House& h, SetFn&& set, GroundFn&& ground) {
    Rng r(h.seed);
    const i32 W = h.W, D = h.D, base = h.base;
    const u8 rot = h.flip ? 2 : (h.rot & 3);
    auto P = [&](i32 u, i32 v) {   // Hauskoordinaten (u entlang der Straße, v nach hinten; Vorderseite bei v = 0) → Welt
        switch (rot) {
        case 1:  return glm::ivec2(h.x0 + v, h.z0 + (W - 1 - u));             // Vorderseite nach −x
        case 2:  return glm::ivec2(h.x0 + (W - 1 - u), h.z0 + (D - 1 - v));   // nach +z
        case 3:  return glm::ivec2(h.x0 + (D - 1 - v), h.z0 + u);             // nach +x
        default: return glm::ivec2(h.x0 + u, h.z0 + v);                       // nach −z
        }
    };
    auto put = [&](i32 u, i32 y, i32 v, u8 b, int mode = 0) { const glm::ivec2 w = P(u, v); set(w.x, y, w.y, b, mode); };
    const i32 wallH = 1 + 3 * std::clamp<i32>(h.floors, 1, 16);   // 1 Stockwerk 4, 2 → 7, 3 → 10 …
    static const u8 kRoofs[6] = { BRoofRed, BRoofSlate, BRoofTileOrange, BShingleBlue, BShingleGreen, BCopperPatina };
    u8 roofB = kRoofs[std::min<u8>(h.roof, 5)];
    u8 wallB = BPlaster, cornerB = BLogOak, gableB = BPlaster, bandB = BLogOak, winB = BWindow;
    switch (h.style) {
        case 1: wallB = BStoneBrick; cornerB = BCobble; gableB = BPlanks; bandB = BStoneBrick; break;
        case 2: wallB = BLogOak; cornerB = BLogSpruce; gableB = BPlanks; bandB = BLogOak; break;
        case 3: wallB = BPlanks; cornerB = BLogOak; gableB = BPlanks; bandB = BPlanks; break;
        case 4: wallB = BCopper; cornerB = BSteelFrame; gableB = BSteelPlate; bandB = BCopperPipe; winB = BPorthole; break;   // Gnomen-Tüftler
        case 5: wallB = BBrickCracked; cornerB = BMossBrick; gableB = BBrickBroken; bandB = BStoneMoss; break;               // Ruine
        default: break;
    }
    const i32 pd = h.porch ? 2 : 0;                  // Tiefe der Veranda
    const i32 dw = W / 2;                            // Tür in der Mitte der Vorderseite
    i32 kTop = 0;
    while (-1 + kTop < D - kTop) ++kTop;
    const i32 roofTop = base + wallH + kTop;
    // Platz schaffen und Fundament (Grundfläche + 1 Rand, Veranda)
    for (i32 v = -1 - pd; v <= D; ++v)
        for (i32 u = -1; u <= W; ++u) {
            for (i32 y = base + 1; y <= roofTop + 3; ++y) put(u, y, v, BAir);
            for (i32 y = base - 1; y >= base - 8; --y) put(u, y, v, BStoneBrick, 1);
            const bool inside = u >= 0 && u < W && v >= 0 && v < D;
            put(u, base, v, inside || (v < 0 && v >= -pd) ? BPlanks : BCobble);
        }
    // Wände
    for (i32 v = 0; v < D; ++v)
        for (i32 u = 0; u < W; ++u) {
            const bool edgeU = u == 0 || u == W - 1, edgeV = v == 0 || v == D - 1;
            if (!edgeU && !edgeV) continue;
            for (i32 y = base + 1; y <= base + wallH; ++y) {
                u8 b = wallB;
                const bool corner = edgeU && edgeV;
                if (corner) b = cornerB;
                else if (h.style == 0) {   // Fachwerk: Balken oben, in der Mitte (2 Stockwerke) und senkrecht alle 3
                    const i32 along = edgeV ? u : v;
                    if (y == base + wallH || (h.floors >= 2 && (y - base) % 3 == 1 && y > base + 1) || along % 3 == 0) b = bandB;
                }
                put(u, y, v, b);
            }
        }
    // Fenster
    auto windowRows = [&](auto&& fn) { for (i32 f = 0; f < std::clamp<i32>(h.floors, 1, 16); ++f) fn(base + 2 + 3 * f); };
    windowRows([&](i32 y) {
        for (i32 u = 1; u < W - 1; ++u) {
            if (std::abs(u - dw) >= 2 && (u - dw) % 2 == 0) put(u, y, 0, winB);
            if (u % 3 == 1 || (W <= 6 && u == dw)) put(u, y, D - 1, winB);
        }
        if (D >= 5) { put(0, y, D / 2, winB); put(W - 1, y, D / 2, winB); }
    });
    // Tür
    put(dw, base + 1, 0, BDoorBottom);
    put(dw, base + 2, 0, BDoorTop);
    // Satteldach (First entlang u), Überstand 1, Giebel
    for (i32 k = 0; k <= kTop; ++k) {
        const i32 vA = -1 + k, vB = D - k, y = base + wallH + k;
        if (vA > vB) break;
        for (i32 u = -1; u <= W; ++u) { put(u, y, vA, roofB); put(u, y, vB, roofB); }
        if (k >= 1)
            for (i32 v = vA + 1; v <= vB - 1; ++v) {
                put(0, y, v, gableB);
                put(W - 1, y, v, gableB);
                if (h.style == 0 && (v == D / 2)) { put(0, y, v, bandB); put(W - 1, y, v, bandB); }
            }
    }
    // Kamin
    if (h.chimney)
        for (i32 y = base + 1; y <= roofTop + 2; ++y) put(W - 2, y, D - 2, h.style == 4 ? BCopperPipe2 : BStoneBrick);
    if (h.style == 4) {
        // Tüftlerhaus: Zahnräder an den Giebeln, Rohr an der Seite, Messanzeige neben der Tür, Schornstein aus Kupfer
        put(0, base + wallH + 1, D / 2, BGearBrass);
        put(W - 1, base + wallH + 1, D / 2, BGearRune);
        for (i32 y = base + 1; y <= base + wallH; ++y) put(-1, y, D - 1, BCopperPipe);
        put(dw + 1, base + 2, 0, BGauge);
        put(dw - 1, base + 1, -1, BCrate);
    }
    // Veranda: Pfosten, Geländer, Dach als verlängerte Traufe
    if (h.porch) {
        for (i32 y = base + 1; y < base + wallH; ++y) { put(0, y, -pd, BLogOak); put(W - 1, y, -pd, BLogOak); }
        for (i32 u = -1; u <= W; ++u) put(u, base + wallH - 1, -pd - 1 + 1, roofB);
        for (i32 u = 1; u < W - 1; ++u) if (u != dw) put(u, base + 1, -pd, BFence);
    }
    if (h.style == 5) {
        // Ruine: Mauern stellenweise eingestürzt, Dach eingefallen, Moos und Efeu, Schutt.
        // Es bleibt nur, was durchgehend auf dem Fundament steht (Mauern, Giebel) – nichts schwebt.
        for (i32 v = -1 - pd; v <= D; ++v)
            for (i32 u = -1; u <= W; ++u) {
                const u32 hv = (u32)(u * 73856093) ^ (u32)(v * 19349663) ^ h.seed;
                const f32 q = (f32)((hv >> 8) & 1023) / 1023.f;
                const bool wall = u >= 0 && u < W && v >= 0 && v < D && (u == 0 || u == W - 1 || v == 0 || v == D - 1);
                i32 keep = base + 1 + (i32)(q * q * (f32)(wallH + kTop));   // Mauerhöhe hier
                if (!wall) keep = base + 1;                                 // Innenraum, Dachüberstand, Veranda: eingestürzt
                for (i32 y = keep; y <= roofTop + 3; ++y) put(u, y, v, BAir);
                if (wall && q > 0.55f && keep > base + 1) put(u, keep - 1, v, q > 0.8f ? BIvyStone : BMossStone);
                if (!wall && u > 0 && u < W - 1 && v > 0 && v < D - 1 && q < 0.25f) put(u, base + 1, v, BRubble);
            }
    }
    // Vorgarten: Weg zur Straße, Zaun mit Tor, Büsche (folgen dem Gelände)
    if (!h.garden) return;
    const i32 yard = 4;
    for (i32 v = -1 - pd; v >= -pd - yard; --v) {
        const glm::ivec2 w = P(dw, v);
        const i32 g = ground(w.x, w.y);
        if (g != INT_MIN) set(w.x, g, w.y, BCobble, 0);
    }
    for (i32 u = -1; u <= W; ++u)
        for (i32 v = -pd - yard; v <= -1 - pd; ++v) {
            const bool fenceLine = v == -pd - yard || u == -1 || u == W;
            const glm::ivec2 w = P(u, v);
            const i32 g = ground(w.x, w.y);
            if (g == INT_MIN) continue;
            if (fenceLine && !(u == dw && v == -pd - yard)) set(w.x, g + 1, w.y, BFence, 1);
            else if (!fenceLine && u != dw && r.f() < 0.18f) set(w.x, g + 1, w.y, r.f() < 0.5f ? BLeafOak : BLeafAutumn, 1);
        }
}

// Laubfarben je Blockart (×2 im Shader)
glm::vec3 leafTint(u8 b) {
    switch (b) {
    case BLeafBirch:  return { 1.02f, 1.10f, 0.58f };
    case BLeafSpruce: return { 0.58f, 0.80f, 0.68f };
    case BLeafAutumn: return { 1.70f, 0.94f, 0.30f };
    case BLeafJungle: return { 0.66f, 0.96f, 0.50f };
    default:          return { 0.78f, 0.92f, 0.58f };
    }
}

} // namespace

// ─────────────────────────────────────────────────────────────
VoxelWorld::~VoxelWorld() { shutdown(); }

void VoxelWorld::start(WorldData* world, const WorldOrigin& origin) {
    shutdown();
    m_world = world;
    m_origin = origin;
    m_stop = false;
    m_lastFocus = glm::vec2(1e30f);
    m_lastFocusY = 1e30f;
    m_forceDesired = true;
    { std::lock_guard<std::mutex> lk(m_villMutex); m_villages = std::make_shared<std::vector<Village>>(); }   // neuer Ort: neu planen
    loadEdits();
    const u32 hw = std::max(2u, std::thread::hardware_concurrency());
    const u32 n = std::clamp(hw - 1u, 2u, 6u);
    for (u32 i = 0; i < n; ++i) m_threads.emplace_back([this] { worker(); });
}

// ── Dörfer und Städte an echten Orten ─────────────────────
// Lage, Art und Größe kommen aus den Siedlungsdaten; Ortsstraßen und Häuser erzeugt das Spiel:
// Weiler: eine Gasse; Dorf: Hauptstraße mit Seitenstraßen; Stadt: Raster um die Mitte.
// Die Hauptrichtung folgt einer echten Straße am Ort (falls eine da ist), Häuser stehen an beiden
// Seiten der Straßen mit Vorgarten, die Vorderseite zur Straße.

f32 VoxelWorld::smoothGround(f32 x, f32 z, f32 radius) const {
    f32 sum = 0.f; int n = 0;
    for (int k = 0; k <= 8; ++k) {
        const f32 an = (f32)k * 0.785398f;
        const f32 rr = k == 0 ? 0.f : radius;
        bool w = false;
        sum += detailedHeight(*m_world, m_origin, x + std::cos(an) * rr, z + std::sin(an) * rr, 1.f, &w);
        ++n;
    }
    return sum / (f32)n;
}

bool VoxelWorld::hasVillage(u64 id) const {
    const auto v = villages();
    for (const Village& vg : *v) if (vg.id == id) return true;
    return false;
}

void VoxelWorld::addVillages(std::vector<Village> add) {
    if (add.empty()) return;
    std::vector<glm::vec4> areas;
    {
        std::lock_guard<std::mutex> lk(m_villMutex);
        auto next = std::make_shared<std::vector<Village>>(*m_villages);
        for (Village& vg : add) {
            areas.push_back({ (f32)vg.x0 - 20.f, (f32)vg.z0 - 20.f, (f32)vg.x1 + 20.f, (f32)vg.z1 + 20.f });
            next->push_back(std::move(vg));
        }
        m_villages = next;
    }
    for (const glm::vec4& a : areas) invalidateArea(a);
}

// Ortsstraße an einer Hauptstraße: auf den letzten 12 m deren Höhe annehmen (keine Kante an der Einmündung)
static f32 blendToReal(glm::vec2 q, f32 h, const std::vector<RoadSeg>& real) {
    f32 bestD = 1e9f, bestH = h;
    for (const RoadSeg& sg : real) {
        if (isRail(sg.type) || (sg.type & (kRoadBridge | kRoadTunnel))) continue;
        const glm::vec2 ab = sg.b - sg.a;
        const f32 l2 = glm::dot(ab, ab);
        const f32 t = l2 > 1e-6f ? std::clamp(glm::dot(q - sg.a, ab) / l2, 0.f, 1.f) : 0.f;
        const f32 d = glm::length(q - (sg.a + ab * t)) - roadHalfWidth(sg.type);
        if (d < bestD) { bestD = d; bestH = sg.ha + (sg.hb - sg.ha) * t; }
    }
    if (bestD >= 12.f) return h;
    const f32 w = std::clamp(bestD / 12.f, 0.f, 1.f);
    return bestH + (h - bestH) * (w * w * (3.f - 2.f * w));
}

// von Straßen umschlossen (Kreisverkehr, kleine Verkehrsinsel)? 8 Strahlen bis maxR: fast alle treffen eine Fahrbahn
static bool enclosedByRoads(glm::vec2 p, const std::vector<const std::vector<RoadSeg>*>& lists, f32 maxR) {
    int hits = 0;
    for (int k = 0; k < 8; ++k) {
        const f32 a = (f32)k * 0.7853982f;
        const glm::vec2 dir(std::cos(a), std::sin(a));
        bool hit = false;
        for (f32 t = 1.5f; t <= maxR && !hit; t += 1.5f) {
            const glm::vec2 q = p + dir * t;
            for (const std::vector<RoadSeg>* v : lists) {
                for (const RoadSeg& sg : *v) {
                    if (isRail(sg.type)) continue;
                    const glm::vec2 ab = sg.b - sg.a;
                    const f32 l2 = glm::dot(ab, ab);
                    const f32 tt = l2 > 1e-6f ? std::clamp(glm::dot(q - sg.a, ab) / l2, 0.f, 1.f) : 0.f;
                    if (glm::length(q - (sg.a + ab * tt)) <= roadHalfWidth(sg.type) + 0.3f) { hit = true; break; }
                }
                if (hit) break;
            }
        }
        if (hit) ++hits;
        else return false;   // eine Richtung frei: nicht umschlossen
    }
    return hits >= 8;
}

VoxelWorld::Village VoxelWorld::planVillage(glm::vec2 center, u8 cls, u32 population, u64 id) const {
    Village vg;
    vg.id = id;
    Rng r((u32)(id ^ (id >> 32)) * 2654435761u + 17u);
    const Gen g{ m_world, m_origin };
    // Größe nach Art und Einwohnern (Städte nur um die Mitte, sonst würde es zu viel)
    f32 R = 45.f; i32 maxHouses = 9;
    switch (cls) {
        case 0: R = 45.f;  maxHouses = 8;   break;
        case 1: R = 115.f; maxHouses = 40;  break;
        case 2: R = 230.f; maxHouses = 200; break;
        default: R = 360.f; maxHouses = 300; break;
    }
    if (population > 0 && cls <= 1) {
        const f32 k = std::clamp(std::sqrt((f32)population / 400.f), 0.6f, 1.6f);
        R *= k; maxHouses = (i32)((f32)maxHouses * k);
    }
    // echte Straßen am Ort: Hauptrichtung und Häuser auch an ihnen entlang
    std::vector<RoadSeg> real;
    if (m_roads) {
        std::vector<RoadSeg> q;
        m_roads->query(center.x - R, center.y - R, center.x + R, center.y + R, q);
        for (const RoadSeg& sg : q) if (!isRail(sg.type) || true) real.push_back(sg);
    }
    glm::vec2 dir(std::cos(r.f() * 6.2832f), std::sin(r.f() * 6.2832f));
    {
        f32 bestL = 0.f;
        for (const RoadSeg& sg : real) {
            if (isRail(sg.type)) continue;
            const glm::vec2 ab = sg.b - sg.a;
            const f32 l2 = glm::dot(ab, ab);
            if (l2 < 1.f) continue;
            const f32 t = std::clamp(glm::dot(center - sg.a, ab) / l2, 0.f, 1.f);
            const f32 d = glm::length(center - (sg.a + ab * t));
            if (d < 80.f && std::sqrt(l2) / (1.f + d * 0.05f) > bestL) { bestL = std::sqrt(l2) / (1.f + d * 0.05f); dir = ab / std::sqrt(l2); }
        }
    }
    const glm::vec2 nrm(-dir.y, dir.x);
    // Ortsstraßen als Linien (Mitte, Richtung, halbe Länge)
    struct Line { glm::vec2 a, b; };
    std::vector<Line> lines;
    auto clipCircle = [&](glm::vec2 a, glm::vec2 b) {   // auf den Kreis R um die Mitte kürzen
        const glm::vec2 d = b - a; const f32 L = glm::length(d);
        if (L < 1.f) return;
        const glm::vec2 u = d / L, f = a - center;
        const f32 bq = glm::dot(f, u), cq = glm::dot(f, f) - R * R, disc = bq * bq - cq;
        if (disc <= 0.f) return;
        const f32 t0 = std::max(0.f, -bq - std::sqrt(disc)), t1 = std::min(L, -bq + std::sqrt(disc));
        if (t1 - t0 > 20.f) lines.push_back({ a + u * t0, a + u * t1 });
    };
    if (cls == 0) {
        clipCircle(center - dir * R, center + dir * R);
    } else if (cls == 1) {
        clipCircle(center - dir * R, center + dir * R);
        const i32 sides = 2 + r.i(0, 2);
        for (i32 k = 0; k < sides; ++k) {
            const f32 t = ((f32)k + 0.5f) / (f32)sides * 1.6f - 0.8f;
            const glm::vec2 c = center + dir * (t * R);
            const f32 len = R * (0.45f + 0.25f * r.f());
            if (r.f() < 0.5f) clipCircle(c, c + nrm * len); else clipCircle(c - nrm * len, c);
        }
    } else {
        const f32 sp = 46.f + 8.f * r.f();
        for (f32 o = -R; o <= R; o += sp) {
            clipCircle(center + nrm * o - dir * R, center + nrm * o + dir * R);
            clipCircle(center + dir * o - nrm * R, center + dir * o + nrm * R);
        }
    }
    // Ortsstraßen in Stücke von ~6 m mit sanfter Höhe
    for (const Line& ln : lines) {
        const f32 L = glm::length(ln.b - ln.a);
        const i32 n = std::max(1, (i32)std::ceil(L / 6.f));
        f32 hPrev = blendToReal(ln.a, smoothGround(ln.a.x, ln.a.y, 14.f), real);
        for (i32 i = 1; i <= n; ++i) {
            const glm::vec2 a = ln.a + (ln.b - ln.a) * ((f32)(i - 1) / (f32)n), b = ln.a + (ln.b - ln.a) * ((f32)i / (f32)n);
            const f32 h = blendToReal(b, smoothGround(b.x, b.y, 14.f), real);
            RoadSeg sg{ a, b, hPrev, h, (u8)RLocal };
            vg.streets.push_back(sg);
            hPrev = h;
        }
    }
    // Abstand zu allen Fahrbahnen (Ortsstraßen und echte Straßen/Gleise)
    auto clearOf = [&](glm::vec2 p, f32 extra) {
        for (const std::vector<RoadSeg>* v : { &vg.streets, &real })
            for (const RoadSeg& sg : *v) {
                const glm::vec2 ab = sg.b - sg.a;
                const f32 l2 = glm::dot(ab, ab);
                const f32 t = l2 > 1e-6f ? std::clamp(glm::dot(p - sg.a, ab) / l2, 0.f, 1.f) : 0.f;
                if (glm::length(p - (sg.a + ab * t)) < roadHalfWidth(sg.type) + extra) return false;
            }
        return true;
    };
    // Häuser an beiden Seiten jeder Straße (Ortsstraßen zuerst, dann echte Straßen am Ort)
    std::unordered_set<u64> occ;
    auto ck = [](i32 x, i32 z) { return ((u64)(u32)x << 32) | (u32)z; };
    std::vector<std::pair<glm::vec2, glm::vec2>> fronts;
    for (const Line& ln : lines) fronts.push_back({ ln.a, ln.b });
    for (const RoadSeg& sg : real)
        if (!isRail(sg.type) && roadClass(sg.type) >= RPrimary && glm::length((sg.a + sg.b) * 0.5f - center) < R) fronts.push_back({ sg.a, sg.b });
    const size_t nLines = lines.size();
    {   // Straßen nahe der Mitte zuerst (dort ist der Ort dicht), echte Straßen zuletzt
        std::vector<size_t> ord(nLines);
        for (size_t i = 0; i < nLines; ++i) ord[i] = i;
        std::sort(ord.begin(), ord.end(), [&](size_t x, size_t y) {
            auto dist = [&](size_t i) { const glm::vec2 a = fronts[i].first, b = fronts[i].second, ab = b - a;
                const f32 t = std::clamp(glm::dot(center - a, ab) / std::max(glm::dot(ab, ab), 1.f), 0.f, 1.f);
                return glm::length(center - (a + ab * t)); };
            return dist(x) < dist(y); });
        std::vector<std::pair<glm::vec2, glm::vec2>> f2;
        for (size_t i : ord) f2.push_back(fronts[i]);
        for (size_t i = nLines; i < fronts.size(); ++i) f2.push_back(fronts[i]);
        fronts.swap(f2);
    }
    i32 placed = 0;
    for (size_t fi = 0; fi < fronts.size() && placed < maxHouses; ++fi) {
        const glm::vec2 a = fronts[fi].first, b = fronts[fi].second;
        const f32 L = glm::length(b - a);
        if (L < 8.f) continue;
        const glm::vec2 d = (b - a) / L, n(-d.y, d.x);
        const bool realRoad = fi >= nLines;
        f32 hwS = roadHalfWidth(RLocal);
        if (realRoad) for (const RoadSeg& sg : real) if (sg.a == a && sg.b == b) hwS = roadHalfWidth(sg.type);
        for (const f32 side : { -1.f, 1.f }) {
            f32 t = 4.f + r.f() * 4.f;
            while (t < L - 4.f && placed < maxHouses) {
                House hs;
                const bool town = cls >= 2;
                const f32 cdist = glm::length(a + d * t - center);
                hs.W = r.i(6, town ? 11 : 9);
                hs.D = std::min(hs.W, r.i(5, 8));
                hs.floors = (u8)(town && cdist < R * 0.5f ? r.i(2, 3) : r.i(1, 2) == 2 && r.f() < 0.35f ? 2 : 1);
                const f32 st = r.f();
                hs.style = st < 0.10f ? 4 : st < 0.16f ? 5 : (u8)r.i(0, 3);
                hs.roof = hs.style == 4 ? (r.f() < 0.5f ? 5 : 2) : (u8)r.i(0, 4);
                hs.porch = hs.style != 5 && r.f() < 0.3f;
                hs.chimney = r.f() < 0.5f;
                hs.seed = r.next();
                const i32 pd = hs.porch ? 2 : 0;
                const f32 setback = hwS + 1.2f + 4.f + (f32)pd;   // Gehweg, Vorgarten, Veranda
                const glm::vec2 f = -n * side;                     // Vorderseite zeigt zur Straße
                hs.rot = std::abs(f.x) > std::abs(f.y) ? (f.x < 0.f ? 1 : 3) : (f.y < 0.f ? 0 : 2);
                const i32 dx = (hs.rot == 1 || hs.rot == 3) ? hs.D : hs.W, dz = (hs.rot == 1 || hs.rot == 3) ? hs.W : hs.D;
                const glm::vec2 c = a + d * (t + (f32)hs.W * 0.5f) + n * side * (setback + (f32)hs.D * 0.5f);
                hs.x0 = (i32)std::floor(c.x - (f32)dx * 0.5f);
                hs.z0 = (i32)std::floor(c.y - (f32)dz * 0.5f);
                t += (f32)hs.W + 2.f + r.f() * 4.f;
                // Platz: frei, nicht auf Straßen, nicht im Wasser, nicht zu steil
                bool ok = glm::length(c - center) < R + 10.f;
                for (i32 z = hs.z0 - 2; ok && z <= hs.z0 + dz + 1; ++z)
                    for (i32 x = hs.x0 - 2; ok && x <= hs.x0 + dx + 1; ++x)
                        if (occ.count(ck(x, z))) ok = false;
                if (!ok) continue;
                for (i32 z = hs.z0; ok && z < hs.z0 + dz; z += 2)
                    for (i32 x = hs.x0; ok && x < hs.x0 + dx; x += 2)
                        if (!clearOf({ (f32)x + 0.5f, (f32)z + 0.5f }, 1.0f)) ok = false;
                if (!ok) continue;
                const Col cc = g.column((i32)c.x, (i32)c.y, 1, 0);
                if (cc.wtop > cc.top + 1) continue;
                i32 lo = INT_MAX, hi = INT_MIN;
                for (const glm::ivec2 q : { glm::ivec2(hs.x0, hs.z0), glm::ivec2(hs.x0 + dx - 1, hs.z0), glm::ivec2(hs.x0, hs.z0 + dz - 1), glm::ivec2(hs.x0 + dx - 1, hs.z0 + dz - 1) }) {
                    const i32 gt = groundTop(q.x, q.y);
                    lo = std::min(lo, gt); hi = std::max(hi, gt);
                }
                if (hi - lo > 3) continue;
                if (enclosedByRoads(c, { &vg.streets, &real }, 18.f)) continue;   // nie mitten im Kreisverkehr
                hs.base = (lo + hi + 1) / 2;
                for (i32 z = hs.z0 - 1; z <= hs.z0 + dz; ++z)
                    for (i32 x = hs.x0 - 1; x <= hs.x0 + dx; ++x) occ.insert(ck(x, z));
                // Vorgarten freihalten
                const glm::vec2 yardC = c + f * ((f32)hs.D * 0.5f + 2.5f + (f32)pd);
                for (i32 z = (i32)yardC.y - 3; z <= (i32)yardC.y + 3; ++z)
                    for (i32 x = (i32)yardC.x - 3; x <= (i32)yardC.x + 3; ++x) occ.insert(ck(x, z));
                vg.houses.push_back(hs);
                ++placed;
            }
        }
    }
    // Umriss
    f32 x0 = center.x - 20.f, x1 = center.x + 20.f, z0 = center.y - 20.f, z1 = center.y + 20.f;
    for (const House& hs : vg.houses) {
        x0 = std::min(x0, (f32)hs.x0 - 8.f); x1 = std::max(x1, (f32)(hs.x0 + 14) + 8.f);
        z0 = std::min(z0, (f32)hs.z0 - 8.f); z1 = std::max(z1, (f32)(hs.z0 + 14) + 8.f);
    }
    for (const RoadSeg& sg : vg.streets) {
        x0 = std::min({ x0, sg.a.x, sg.b.x }); x1 = std::max({ x1, sg.a.x, sg.b.x });
        z0 = std::min({ z0, sg.a.y, sg.b.y }); z1 = std::max({ z1, sg.a.y, sg.b.y });
    }
    vg.x0 = (i32)x0; vg.x1 = (i32)x1; vg.z0 = (i32)z0; vg.z1 = (i32)z1;
    return vg;
}


// ── Großstädte: Viertel aus dem Stadtraster (echte Dichte, Höhe, Hausgröße) ─────────────
f32 VoxelWorld::cityAngle(glm::vec2 center) const {
    // Richtung der wichtigsten Straße nahe der Mitte (auf 0 … 90° gefaltet): danach richten sich die Ortsstraßen
    if (!m_roads) return 0.f;
    std::vector<RoadSeg> q;
    m_roads->query(center.x - 500.f, center.y - 500.f, center.x + 500.f, center.y + 500.f, q);
    f32 bins[18] = {};
    for (const RoadSeg& sg : q) {
        if (isRail(sg.type)) continue;
        const glm::vec2 ab = sg.b - sg.a;
        const f32 len = glm::length(ab);
        if (len < 1.f) continue;
        f32 a = std::atan2(ab.y, ab.x);
        a = std::fmod(a + 6.2831853f * 4.f, 1.5707963f);   // 0 … 90°
        const f32 d = glm::length((sg.a + sg.b) * 0.5f - center);
        const f32 w = len * (roadClass(sg.type) <= RPrimary ? 2.f : 1.f) / (1.f + d * 0.01f);
        bins[std::clamp((i32)(a / 1.5707963f * 18.f), 0, 17)] += w;
    }
    i32 best = 0;
    for (i32 i = 1; i < 18; ++i) if (bins[i] > bins[best]) best = i;
    return bins[best] > 0.f ? ((f32)best + 0.5f) / 18.f * 1.5707963f : 0.f;
}

VoxelWorld::Village VoxelWorld::planDistrict(glm::vec2 center, f32 angle, u64 cityId, i32 di, i32 dj, const CityGrid& grid) const {
    Village vg;
    vg.id = cityId ^ ((u64)(u32)(di * 73856093) << 20) ^ ((u64)(u32)(dj * 19349663) << 1) ^ 0x5bd1e995ull;
    Rng r((u32)(vg.id ^ (vg.id >> 32)) * 2654435761u + 7u);
    const Gen g{ m_world, m_origin };
    const glm::vec2 dir(std::cos(angle), std::sin(angle)), nrm(-dir.y, dir.x);
    auto toW = [&](f32 u, f32 v) { return center + dir * u + nrm * v; };
    auto toUV = [&](glm::vec2 w) { const glm::vec2 d = w - center; return glm::vec2(glm::dot(d, dir), glm::dot(d, nrm)); };
    const f32 D = kDistrict;
    const f32 u0 = (f32)di * D, v0 = (f32)dj * D;
    // Straßenabstand je Stadt (Blöcke von 56 … 72 m)
    const f32 sp = 56.f + (f32)((cityId >> 7) % 5) * 4.f;
    auto cellAt = [&](glm::vec2 w, CityCell& c) {
        f64 la, lo;
        m_origin.toLatLon(glm::vec3(w.x, 0.f, w.y), la, lo);
        return grid.sample(la, lo, c);
    };
    // echte Straßen im Viertel (Hauptstraßen ersetzen die Ortsstraßen daneben)
    std::vector<RoadSeg> real;
    {
        glm::vec2 mn(1e30f), mx(-1e30f);
        for (const glm::vec2 q : { toW(u0, v0), toW(u0 + D, v0), toW(u0, v0 + D), toW(u0 + D, v0 + D) }) { mn = glm::min(mn, q); mx = glm::max(mx, q); }
        if (m_roads) m_roads->query(mn.x - 40.f, mn.y - 40.f, mx.x + 40.f, mx.y + 40.f, real);
    }
    auto nearRealParallel = [&](glm::vec2 p, glm::vec2 d, f32 extra) {
        for (const RoadSeg& sg : real) {
            const glm::vec2 ab = sg.b - sg.a;
            const f32 l2 = glm::dot(ab, ab);
            if (l2 < 1e-6f) continue;
            const f32 t = std::clamp(glm::dot(p - sg.a, ab) / l2, 0.f, 1.f);
            if (glm::length(p - (sg.a + ab * t)) > roadHalfWidth(sg.type) + extra) continue;
            if (std::abs(glm::dot(ab / std::sqrt(l2), d)) > 0.7f || glm::length(p - (sg.a + ab * t)) < roadHalfWidth(sg.type) + 3.f) return true;
        }
        return false;
    };
    // Ortsstraßen: Rasterlinien der Stadt, nur wo bebaut ist; Stücke ~6 m mit sanfter Höhe
    struct Run { glm::vec2 a, b; };
    std::vector<Run> runs;
    for (int axis = 0; axis < 2; ++axis) {
        const f32 a0 = axis == 0 ? u0 : v0;           // Lage der Linien quer
        const f32 s0 = axis == 0 ? v0 : u0;           // Verlauf entlang
        for (f32 k = std::ceil(a0 / sp) * sp; k < a0 + D; k += sp) {
            const glm::vec2 ld = axis == 0 ? nrm : dir;
            constexpr f32 kStep = 6.f;
            const i32 n = (i32)std::ceil(D / kStep);
            bool open = false; glm::vec2 ra(0.f), rb(0.f);
            f32 hPrev = 0.f;
            for (i32 i = 0; i <= n; ++i) {
                bool ok = false;
                glm::vec2 a(0.f), b(0.f);
                if (i < n) {
                    const f32 t0 = s0 + (f32)i * kStep, t1 = std::min(s0 + D, t0 + kStep);
                    a = axis == 0 ? toW(k, t0) : toW(t0, k);
                    b = axis == 0 ? toW(k, t1) : toW(t1, k);
                    const glm::vec2 m = (a + b) * 0.5f;
                    CityCell cc;
                    ok = cellAt(m, cc) && cc.density >= 0.05f && !nearRealParallel(m, ld, 8.f);
                    if (ok) {
                        const Col col = g.column((i32)std::floor(m.x), (i32)std::floor(m.y), 1, 0);
                        if (col.wtop > col.top + 1) ok = false;   // kein Ort im Wasser
                    }
                }
                if (ok) {
                    const f32 ha = open ? hPrev : blendToReal(a, smoothGround(a.x, a.y, 14.f), real);
                    const f32 hb = blendToReal(b, smoothGround(b.x, b.y, 14.f), real);
                    vg.streets.push_back(RoadSeg{ a, b, ha, hb, (u8)RLocal });
                    hPrev = hb;
                    if (!open) { ra = a; open = true; }
                    rb = b;
                } else if (open) {
                    if (glm::length(rb - ra) > 10.f) runs.push_back({ ra, rb });
                    open = false;
                }
            }
        }
    }
    // Häuser: an beiden Seiten jeder Ortsstraße und an den echten Straßen im Viertel; Mitte des Hauses im Viertel
    auto clearOf = [&](glm::vec2 p, f32 extra) {
        {   // Rasterlinien der Stadt: dort kann im Nachbarviertel eine Ortsstraße liegen
            const glm::vec2 uv = toUV(p);
            const f32 du = std::abs(uv.x - std::round(uv.x / sp) * sp), dv = std::abs(uv.y - std::round(uv.y / sp) * sp);
            const bool nearBorder = uv.x - u0 < 24.f || u0 + D - uv.x < 24.f || uv.y - v0 < 24.f || v0 + D - uv.y < 24.f;
            if (nearBorder && std::min(du, dv) < roadHalfWidth(RLocal) + extra) return false;
        }
        for (const std::vector<RoadSeg>* v : { &vg.streets, &real })
            for (const RoadSeg& sg : *v) {
                const glm::vec2 ab = sg.b - sg.a;
                const f32 l2 = glm::dot(ab, ab);
                const f32 t = l2 > 1e-6f ? std::clamp(glm::dot(p - sg.a, ab) / l2, 0.f, 1.f) : 0.f;
                if (glm::length(p - (sg.a + ab * t)) < roadHalfWidth(sg.type) + extra) return false;
            }
        return true;
    };
    std::vector<std::pair<Run, f32>> fronts;   // Straße + halbe Breite
    for (const Run& rn : runs) fronts.push_back({ rn, roadHalfWidth(RLocal) });
    {   // Hauptstraßen: kurze Stücke (~6 m) zu geraden Fronten verbinden (dort ist die Stadt am dichtesten)
        std::vector<const RoadSeg*> rs2;
        for (const RoadSeg& sg : real)
            if (!isRail(sg.type) && roadClass(sg.type) != RMotorway && !(sg.type & (kRoadLink | kRoadBridge | kRoadTunnel)) &&
                glm::length(sg.b - sg.a) > 0.5f) rs2.push_back(&sg);
        std::vector<u8> used(rs2.size(), 0);
        for (size_t i = 0; i < rs2.size(); ++i) {
            if (used[i]) continue;
            used[i] = 1;
            glm::vec2 A = rs2[i]->a, B = rs2[i]->b;
            const glm::vec2 d0 = glm::normalize(B - A);
            bool grew = true;
            while (grew) {   // vorne und hinten anhängen, solange die Richtung fast gleich bleibt (≤ ~8°)
                grew = false;
                for (size_t j = 0; j < rs2.size(); ++j) {
                    if (used[j] || rs2[j]->type != rs2[i]->type) continue;
                    const glm::vec2 dj = glm::normalize(rs2[j]->b - rs2[j]->a);
                    if (glm::dot(dj, d0) < 0.99f) continue;
                    if (glm::length(rs2[j]->a - B) < 0.6f) { B = rs2[j]->b; used[j] = 1; grew = true; }
                    else if (glm::length(rs2[j]->b - A) < 0.6f) { A = rs2[j]->a; used[j] = 1; grew = true; }
                }
            }
            if (glm::length(B - A) >= 10.f) fronts.push_back({ Run{ A, B }, roadHalfWidth(rs2[i]->type) });
        }
    }
    std::unordered_set<u64> occ;
    int rjCell = 0, rjProb = 0, rjOut = 0, rjOcc = 0, rjClear = 0, rjWater = 0, rjSlope = 0;
    auto ck = [](i32 x, i32 z) { return ((u64)(u32)x << 32) | (u32)z; };
    // ein Haus an der Front setzen (W entlang der Straße, D in die Tiefe, Abstand back von der Straßenmitte); false = kein Platz
    auto place = [&](glm::vec2 a, glm::vec2 d, glm::vec2 n, f32 side, f32 t, f32 back, House hs, bool countRj) -> bool {
        const glm::vec2 f = -n * side;
        hs.rot = std::abs(f.x) > std::abs(f.y) ? (f.x < 0.f ? 1 : 3) : (f.y < 0.f ? 0 : 2);
        const i32 dx = (hs.rot == 1 || hs.rot == 3) ? hs.D : hs.W, dz = (hs.rot == 1 || hs.rot == 3) ? hs.W : hs.D;
        const glm::vec2 c = a + d * (t + (f32)hs.W * 0.5f) + n * side * (back + (f32)hs.D * 0.5f);
        hs.x0 = (i32)std::floor(c.x - (f32)dx * 0.5f);
        hs.z0 = (i32)std::floor(c.y - (f32)dz * 0.5f);
        const glm::vec2 uv = toUV(c);
        if (uv.x < u0 || uv.x >= u0 + D || uv.y < v0 || uv.y >= v0 + D) { if (countRj) ++rjOut; return false; }
        for (i32 z = hs.z0; z < hs.z0 + dz; ++z)
            for (i32 x = hs.x0; x < hs.x0 + dx; ++x)
                if (occ.count(ck(x, z))) { if (countRj) ++rjOcc; return false; }
        for (i32 z = hs.z0; z < hs.z0 + dz; z += 2)
            for (i32 x = hs.x0; x < hs.x0 + dx; x += 2)
                if (!clearOf({ (f32)x + 0.5f, (f32)z + 0.5f }, 0.8f)) { if (countRj) ++rjClear; return false; }
        if (!clearOf({ (f32)(hs.x0 + dx) - 0.5f, (f32)(hs.z0 + dz) - 0.5f }, 0.8f)) { if (countRj) ++rjClear; return false; }
        const Col col = g.column((i32)c.x, (i32)c.y, 1, 0);
        if (col.wtop > col.top + 1) { if (countRj) ++rjWater; return false; }
        i32 lo = INT_MAX, hi = INT_MIN;
        for (const glm::ivec2 q : { glm::ivec2(hs.x0, hs.z0), glm::ivec2(hs.x0 + dx - 1, hs.z0), glm::ivec2(hs.x0, hs.z0 + dz - 1), glm::ivec2(hs.x0 + dx - 1, hs.z0 + dz - 1) }) {
            const i32 gt = groundTop(q.x, q.y);
            lo = std::min(lo, gt); hi = std::max(hi, gt);
        }
        if (hi - lo > 5) { if (countRj) ++rjSlope; return false; }
        if (enclosedByRoads(c, { &vg.streets, &real }, 18.f)) return false;   // nie mitten im Kreisverkehr
        hs.base = (lo + hi + 1) / 2;
        for (i32 z = hs.z0; z < hs.z0 + dz; ++z)   // eng aneinander erlaubt (Reihenhäuser), nur nicht überlappend
            for (i32 x = hs.x0; x < hs.x0 + dx; ++x) occ.insert(ck(x, z));
        if (hs.garden) {
            const glm::vec2 yardC = c + f * ((f32)hs.D * 0.5f + 2.5f + (hs.porch ? 2.f : 0.f));
            for (i32 z = (i32)yardC.y - 3; z <= (i32)yardC.y + 3; ++z)
                for (i32 x = (i32)yardC.x - 3; x <= (i32)yardC.x + 3; ++x) occ.insert(ck(x, z));
        }
        vg.houses.push_back(hs);
        return true;
    };
    for (const auto& [rn, hwS] : fronts) {
        const glm::vec2 a = rn.a, b = rn.b;
        const f32 L = glm::length(b - a);
        if (L < 8.f) continue;
        const glm::vec2 d = (b - a) / L, n(-d.y, d.x);
        for (const f32 side : { -1.f, 1.f }) {
            f32 t = 1.f + r.f() * 3.f;
            while (t < L - 4.f) {
                const glm::vec2 probe = a + d * t + n * side * (hwS + 8.f);
                CityCell cc;
                if (!cellAt(probe, cc) || cc.density < 0.03f) { ++rjCell; t += 8.f; continue; }
                const bool dense = cc.density > 0.28f;
                // freie Plätze in lockerer Bebauung (Gärten, Höfe)
                if (r.f() > std::clamp(cc.density * 3.0f, 0.15f, 1.f)) { ++rjProb; t += 5.f + r.f() * 6.f; continue; }
                House hs;
                const bool hall = cc.industry > 0.5f && r.f() < cc.industry;
                f32 side2 = std::sqrt(std::max(cc.footprint, 30.f));
                if (hall) side2 *= 1.2f;
                hs.W = std::clamp((i32)std::lround(side2 * (0.9f + 0.35f * r.f())), 6, hall ? 30 : 22);
                hs.D = std::clamp((i32)std::lround(side2 * (0.65f + 0.3f * r.f())), 5, std::min(hs.W, hall ? 18 : 14));
                f32 fl = cc.floors > 0.f ? cc.floors * (0.8f + 0.4f * r.f()) : 1.f + cc.density * 5.f * (0.7f + 0.6f * r.f());
                if (hall) fl = std::min(fl, 2.f);
                hs.floors = (u8)std::clamp((i32)std::lround(fl), 1, 12);
                const f32 st = r.f();
                if (hall) hs.style = 1;
                else if (dense) hs.style = st < 0.06f ? 4 : st < 0.08f ? 5 : st < 0.62f ? 1 : 0;
                else hs.style = st < 0.07f ? 4 : st < 0.10f ? 5 : (u8)r.i(0, 3);
                hs.roof = hall ? 1 : hs.style == 4 ? (r.f() < 0.5f ? 5 : 2) : (u8)r.i(0, 4);
                hs.porch = !dense && hs.style != 5 && r.f() < 0.2f;
                hs.garden = !dense && !hall;
                hs.chimney = !hall && r.f() < 0.4f;
                hs.seed = r.next();
                const f32 back = hwS + 1.2f + (hs.garden ? 4.f : 0.6f) + (hs.porch ? 2.f : 0.f);
                // passt es nicht, kleiner versuchen (schmaler, flacher)
                bool ok = place(a, d, n, side, t, back, hs, true);
                for (int k = 0; !ok && k < 2; ++k) {
                    hs.W = std::max(6, hs.W * 2 / 3); hs.D = std::max(5, std::min(hs.W, hs.D * 3 / 4));
                    ok = place(a, d, n, side, t, back, hs, false);
                }
                if (ok && dense && r.f() < cc.density * 1.4f) {   // Hinterhaus im Hof (Blockrand)
                    House h2 = hs;
                    h2.seed = r.next(); h2.porch = false; h2.garden = false; h2.chimney = r.f() < 0.3f;
                    h2.floors = (u8)std::max(1, (i32)hs.floors - (r.f() < 0.5f ? 1 : 0));
                    place(a, d, n, side, t, back + (f32)hs.D + 3.f + r.f() * 4.f, h2, false);
                }
                t += (f32)(ok ? hs.W : 4) + (dense ? (r.f() < 0.75f ? 0.f : 1.f) : 2.f + r.f() * 4.f);
            }
        }
    }
    // Umriss
    f32 x0 = 1e30f, x1 = -1e30f, z0 = 1e30f, z1 = -1e30f;
    for (const House& hs : vg.houses) {
        x0 = std::min(x0, (f32)hs.x0 - 8.f); x1 = std::max(x1, (f32)(hs.x0 + 30) + 8.f);
        z0 = std::min(z0, (f32)hs.z0 - 8.f); z1 = std::max(z1, (f32)(hs.z0 + 30) + 8.f);
    }
    for (const RoadSeg& sg : vg.streets) {
        x0 = std::min({ x0, sg.a.x, sg.b.x }); x1 = std::max({ x1, sg.a.x, sg.b.x });
        z0 = std::min({ z0, sg.a.y, sg.b.y }); z1 = std::max({ z1, sg.a.y, sg.b.y });
    }
    if (x0 > x1) { const glm::vec2 c = toW(u0 + D * 0.5f, v0 + D * 0.5f); x0 = x1 = c.x; z0 = z1 = c.y; }
    if (std::getenv("WG_CITYDBG")) std::fprintf(stderr, "VIERTEL %d,%d: %zu Straßenstücke, %zu Häuser, %zu Fronten | Zelle %d Zufall %d außen %d belegt %d Straße %d Wasser %d Hang %d | Läufe %zu\n", di, dj, vg.streets.size(), vg.houses.size(), fronts.size(), rjCell, rjProb, rjOut, rjOcc, rjClear, rjWater, rjSlope, runs.size());
    vg.x0 = (i32)x0; vg.x1 = (i32)x1; vg.z0 = (i32)z0; vg.z1 = (i32)z1;
    return vg;
}

void VoxelWorld::shutdown() {
    m_stop = true;
    m_jobCv.notify_all();
    for (auto& t : m_threads) if (t.joinable()) t.join();
    m_threads.clear();
    {
        std::lock_guard<std::mutex> lk(m_jobMutex);
        m_jobs.clear();
    }
    {
        std::lock_guard<std::mutex> lk(m_resMutex);
        m_results.clear();
    }
    if (m_editsDirty) saveEdits();
    for (auto& [k, c] : m_chunks) destroyMesh(c.mesh);
    m_chunks.clear();
    m_vol.clear();
    m_desired.clear();
    m_drawList.clear();
    m_pendingJobs = 0;
}

void VoxelWorld::destroyMesh(Mesh& m) {
    if (bgfx::isValid(m.vb)) bgfx::destroy(m.vb);
    if (bgfx::isValid(m.ib)) bgfx::destroy(m.ib);
    if (bgfx::isValid(m.wvb)) bgfx::destroy(m.wvb);
    if (bgfx::isValid(m.wib)) bgfx::destroy(m.wib);
    m = Mesh{};
}

// ── Viertelbaum: nah fein, fern grob ───────────────────────
void VoxelWorld::refine(i32 L, i32 cx, i32 cz, const glm::vec3& f, f32 hMin, f32 hMax, std::vector<u64>& out) const {
    const f32 size = (f32)(C << L);
    const f32 x0 = (f32)cx * size, z0 = (f32)cz * size;
    // Höhe des Stücks: aus dem fertigen Netz (gröbere Stufe gibt die Schätzung an die feineren weiter)
    if (auto it = m_chunks.find(key(L, cx, cz)); it != m_chunks.end() && it->second.ready && it->second.mesh.tris > 0) {
        hMin = it->second.mesh.mn.y; hMax = it->second.mesh.mx.y;
    }
    const f32 dx = std::max({ x0 - f.x, 0.f, f.x - (x0 + size) });
    const f32 dz = std::max({ z0 - f.z, 0.f, f.z - (z0 + size) });
    // echte Entfernung, auch in der Höhe: das Tal tief unter einem Berg ist weit weg (grob, schnell gebaut)
    // Höhe vorerst nicht berücksichtigen (Test: WG_LOD3D=1) – mit Höhe fehlten Teile des Geländes
    static const bool lod3d = std::getenv("WG_LOD3D") != nullptr;
    // Flughöhe über dem Boden zählt für alle Stücke gleich (hoch oben: alles gröber, keine Lücken durch zu viele feine Stücke)
    const f32 dy = (hMin <= hMax && lod3d) ? std::max({ hMin - f.y, 0.f, f.y - hMax }) : m_alt;
    const f32 d = std::sqrt(dx * dx + dz * dz + dy * dy);
    if (d > m_maxDist) return;
    // Teilungsabstand je Stufe: Ring jeder Stufe mindestens 1,5 Chunks breit
    f32 D = m_lod0;
    for (i32 l = 2; l <= L; ++l) D = std::max(2.5f * (f32)(C << l), D + 1.5f * (f32)(C << l));
    if (L > 0 && d < D) {
        for (i32 k = 0; k < 4; ++k) refine(L - 1, cx * 2 + (k & 1), cz * 2 + (k >> 1), f, hMin, hMax, out);
        return;
    }
    out.push_back(key(L, cx, cz));
}

void VoxelWorld::computeDesired(const glm::vec3& focus) {
    const glm::vec2 f(focus.x, focus.z);
    {
        const i32 gt = groundTop((i32)std::floor(focus.x), (i32)std::floor(focus.z));
        m_alt = std::max(0.f, focus.y - (f32)(gt + 1) - 30.f);
    }
    std::vector<u64> want;
    const f32 top = (f32)(C << kMaxLevel);
    const i32 r = (i32)std::ceil(m_maxDist / top) + 1;
    const i32 fx = (i32)std::floor(f.x / top), fz = (i32)std::floor(f.y / top);
    for (i32 z = fz - r; z <= fz + r; ++z)
        for (i32 x = fx - r; x <= fx + r; ++x) refine(kMaxLevel, x, z, focus, 1.f, 0.f, want);   // ohne Höhe: hMin > hMax
    m_desired = want;

    // Grundschicht: die gröbsten Stücke immer bereithalten – solange feinere fehlen (schnelles Fliegen,
    // neue Gegend), steht dort sofort grobes Gelände statt eines Lochs
    std::vector<u64> base;
    {
        constexpr i32 kBase = kMaxLevel - 1;
        const f32 bs = (f32)(C << kBase);
        const i32 rb = (i32)std::ceil(m_maxDist / bs) + 1;
        const i32 bx = (i32)std::floor(f.x / bs), bz = (i32)std::floor(f.y / bs);
        for (i32 z = bz - rb; z <= bz + rb; ++z)
            for (i32 x = bx - rb; x <= bx + rb; ++x) {
                const f32 x0 = (f32)x * bs, z0 = (f32)z * bs;
                const f32 dx = std::max({ x0 - f.x, 0.f, f.x - (x0 + bs) }), dz = std::max({ z0 - f.y, 0.f, f.y - (z0 + bs) });
                if (std::sqrt(dx * dx + dz * dz) <= m_maxDist) base.push_back(key(kBase, x, z));
            }
    }

    // noch nicht begonnene Aufträge zurücknehmen – unten neu gestellt, falls weiter gewollt (sonst gingen sie verloren)
    {
        std::lock_guard<std::mutex> lk(m_jobMutex);
        for (Job& old : m_jobs) {
            auto it = m_chunks.find(key(old.L, old.cx, old.cz));
            if (it != m_chunks.end()) it->second.pending = false;
        }
        m_jobs.clear();
    }
    // Aufträge: was fehlt, nach Entfernung (nahe und feine zuerst)
    std::vector<Job> jobs;
    std::vector<u64> all = base;
    all.insert(all.end(), want.begin(), want.end());
    std::unordered_map<u64, bool> seen;
    for (u64 k : all) {
        if (seen[k]) continue;
        seen[k] = true;
        auto it = m_chunks.find(k);
        if (it == m_chunks.end()) {
            Chunk c;
            c.L = (i32)(k >> 58);
            c.cx = (i32)((k >> 29) & 0x1FFFFFFF) - (1 << 27);
            c.cz = (i32)(k & 0x1FFFFFFF) - (1 << 27);
            it = m_chunks.emplace(k, c).first;
        }
        Chunk& c = it->second;
        c.lastUsed = m_clock;
        if (c.pending || (c.ready && c.meshVersion == c.version)) continue;
        Job j{ c.L, c.cx, c.cz, c.version, 0.f, {} };
        const f32 size = (f32)(C << c.L);
        const f32 mx = ((f32)c.cx + 0.5f) * size, mz = ((f32)c.cz + 0.5f) * size;
        // grobe Stücke früh (decken sofort alles ab), feine in der Nähe danach
        j.prio = std::sqrt((mx - f.x) * (mx - f.x) + (mz - f.y) * (mz - f.y)) / (1.f + 0.8f * (f32)c.L);
        if (!c.ready && c.L >= 4) j.prio *= 0.25f;
        if (!c.ready && c.L == kMaxLevel - 1) j.prio = -1.f + j.prio * 1e-6f;   // Grundschicht zuerst
        if (c.L == 0) j.edits = editsAround(c.cx, c.cz);
        c.pending = true;
        jobs.push_back(std::move(j));
    }
    std::sort(jobs.begin(), jobs.end(), [](const Job& a, const Job& b) { return a.prio < b.prio; });
    if (!jobs.empty()) {
        std::lock_guard<std::mutex> lk(m_jobMutex);
        for (auto& j : jobs) { m_chunks[key(j.L, j.cx, j.cz)].pending = true; m_jobs.push_back(std::move(j)); }
        m_pendingJobs = (i32)m_jobs.size();
    } else {
        std::lock_guard<std::mutex> lk(m_jobMutex);
        m_pendingJobs = 0;
    }
    m_jobCv.notify_all();
    rebuildDrawList();
}

void VoxelWorld::rebuildDrawList() {
    m_drawList.clear();
    {   // Ladefortschritt: gewünschte Stücke bis ~1,5 km (was man klar sieht)
        u32 want = 0, have = 0;
        for (u64 k : m_desired) {
            const i32 L = (i32)(k >> 58);
            const i32 cx = (i32)((k >> 29) & 0x1FFFFFFF) - (1 << 27), cz = (i32)(k & 0x1FFFFFFF) - (1 << 27);
            const f32 size = (f32)(C << L);
            const glm::vec2 c(((f32)cx + 0.5f) * size, ((f32)cz + 0.5f) * size);
            if (glm::length(c - m_lastFocus) > 1500.f + size) continue;
            ++want;
            auto it = m_chunks.find(k);
            if (it != m_chunks.end() && it->second.ready) ++have;
        }
        m_viewReady = want ? (f32)have / (f32)want : 0.f;
    }
    std::unordered_map<u64, bool> used;
    u64 tris = 0;
    // Vorfahren fertiger Stücke: ein grobes Stück darf nur einspringen, wenn in seinem Gebiet noch nichts
    // Feineres steht (sonst ragen seine großen Blöcke als Wände durch das feine Gelände)
    std::unordered_map<u64, bool> covered;
    for (u64 k : m_desired) {
        auto it = m_chunks.find(k);
        if (it == m_chunks.end() || !it->second.ready) continue;
        i32 L = (i32)(k >> 58);
        i32 cx = (i32)((k >> 29) & 0x1FFFFFFF) - (1 << 27), cz = (i32)(k & 0x1FFFFFFF) - (1 << 27);
        while (L < kMaxLevel) { ++L; cx = fdiv(cx, 2); cz = fdiv(cz, 2); covered[key(L, cx, cz)] = true; }
    }
    for (u64 k : m_desired) {
        auto it = m_chunks.find(k);
        if (it != m_chunks.end() && it->second.ready) {
            if (!used[k]) { used[k] = true; m_drawList.push_back(k); tris += it->second.mesh.tris; }
            continue;
        }
        // noch nicht fertig: gröberen Vorfahren zeigen, falls vorhanden (kein Loch)
        i32 L = (i32)(k >> 58);
        i32 cx = (i32)((k >> 29) & 0x1FFFFFFF) - (1 << 27), cz = (i32)(k & 0x1FFFFFFF) - (1 << 27);
        bool found = false;
        while (L < kMaxLevel && !found) {
            ++L; cx = fdiv(cx, 2); cz = fdiv(cz, 2);
            const u64 pk = key(L, cx, cz);
            auto pit = m_chunks.find(pk);
            if (pit != m_chunks.end() && pit->second.ready && !covered[pk]) {
                pit->second.lastUsed = m_clock;
                if (!used[pk]) { used[pk] = true; m_drawList.push_back(pk); tris += pit->second.mesh.tris; }
                found = true;
            }
        }
        if (!found) {   // sonst feinere Kinder, die schon da sind
            const i32 L0 = (i32)(k >> 58);
            if (L0 > 0) {
                const i32 ccx = (i32)((k >> 29) & 0x1FFFFFFF) - (1 << 27), ccz = (i32)(k & 0x1FFFFFFF) - (1 << 27);
                for (i32 q = 0; q < 4; ++q) {
                    const u64 ck = key(L0 - 1, ccx * 2 + (q & 1), ccz * 2 + (q >> 1));
                    auto cit = m_chunks.find(ck);
                    if (cit != m_chunks.end() && cit->second.ready && !used[ck]) {
                        cit->second.lastUsed = m_clock;
                        used[ck] = true; m_drawList.push_back(ck); tris += cit->second.mesh.tris;
                    }
                }
            }
        }
    }
    m_tris = tris;
    if (std::getenv("WG_LODDBG")) {   // Test
        size_t ready = 0; for (u64 k : m_desired) { auto it = m_chunks.find(k); if (it != m_chunks.end() && it->second.ready) ++ready; }
        int lv[9] = {}; for (u64 k : m_desired) ++lv[std::min((int)(k >> 58), 8)];
        std::printf("LV %d %d %d %d %d %d %d %d %d\n", lv[0], lv[1], lv[2], lv[3], lv[4], lv[5], lv[6], lv[7], lv[8]);
        { size_t nres = 0; { std::lock_guard<std::mutex> lk(m_resMutex); nres = m_results.size(); } size_t pend = 0; for (auto& [kk, cc] : m_chunks) pend += cc.pending; std::printf("LOD desired %zu ready %zu draw %zu chunks %zu jobs %d results %zu pending %zu\n", m_desired.size(), ready, m_drawList.size(), m_chunks.size(), m_pendingJobs.load(), nres, pend); }
    }
}

void VoxelWorld::update(const glm::vec3& focus) {
    m_clock += 1.0 / 60.0;
    const glm::vec2 f(focus.x, focus.z);
    bool uploaded = false;
    {   // fertige Netze hochladen (begrenzt je Bild)
        std::vector<Built> res;
        {
            std::lock_guard<std::mutex> lk(m_resMutex);
            res.swap(m_results);
        }
        const u64 t0 = SDL_GetPerformanceCounter();
        const u64 budget = SDL_GetPerformanceFrequency() / 250;   // 4 ms
        size_t i = 0;
        for (; i < res.size(); ++i) {
            upload(res[i]);
            uploaded = true;
            if (SDL_GetPerformanceCounter() - t0 > budget) { ++i; break; }
        }
        if (i < res.size()) {   // Rest im nächsten Bild
            std::lock_guard<std::mutex> lk(m_resMutex);
            for (; i < res.size(); ++i) m_results.push_back(std::move(res[i]));
        }
    }
    if (uploaded && m_clock - m_lastDesiredT > 0.5) m_forceDesired = true;   // neue Höhen bekannt
    if (m_forceDesired || glm::length(f - m_lastFocus) > 4.f || std::abs(focus.y - m_lastFocusY) > 4.f) {
        m_forceDesired = false;
        m_lastFocus = f;
        m_lastFocusY = focus.y;
        m_lastDesiredT = m_clock;
        computeDesired(focus);
        // unbenutzte Stücke nach einer Weile freigeben
        for (auto it = m_chunks.begin(); it != m_chunks.end();) {
            Chunk& c = it->second;
            if (!c.pending && m_clock - c.lastUsed > 6.0) {
                destroyMesh(c.mesh);
                if (c.L == 0) m_vol.erase(it->first);
                it = m_chunks.erase(it);
            } else ++it;
        }
    } else if (uploaded) rebuildDrawList();
}

void VoxelWorld::invalidateArea(const glm::vec4& a) {
    for (auto& [k, c] : m_chunks) {
        const f32 size = (f32)(C << c.L);
        const f32 x0 = (f32)c.cx * size, z0 = (f32)c.cz * size;
        if (x0 + size < a.x || x0 > a.z || z0 + size < a.y || z0 > a.w) continue;
        if (c.L > 4) continue;   // Straßen nur in den feinen und mittleren Stufen
        ++c.version;
    }
    m_forceDesired = true;
}

void VoxelWorld::upload(Built& b) {
    const u64 k = key(b.L, b.cx, b.cz);
    auto it = m_chunks.find(k);
    if (it == m_chunks.end()) return;   // inzwischen verworfen
    Chunk& c = it->second;
    c.pending = false;   // Auftrag erledigt (bei älterer Version stellt computeDesired ihn neu)
    if (b.version != c.version) m_forceDesired = true;
    if (b.version < c.meshVersion) return;
    destroyMesh(c.mesh);
    if (!b.idx.empty()) {
        c.mesh.vb = bgfx::createVertexBuffer(bgfx::copy(b.v.data(), (u32)(b.v.size() * sizeof(BlockVertex))), BlockVertex::layout);
        c.mesh.ib = bgfx::createIndexBuffer(bgfx::copy(b.idx.data(), (u32)(b.idx.size() * sizeof(u32))), BGFX_BUFFER_INDEX32);
    }
    if (!b.widx.empty()) {
        c.mesh.wvb = bgfx::createVertexBuffer(bgfx::copy(b.wv.data(), (u32)(b.wv.size() * sizeof(WaterVertex))), WaterVertex::layout);
        c.mesh.wib = bgfx::createIndexBuffer(bgfx::copy(b.widx.data(), (u32)(b.widx.size() * sizeof(u32))), BGFX_BUFFER_INDEX32);
    }
    c.mesh.mn = b.mn; c.mesh.mx = b.mx;
    c.top = std::move(b.top);
    c.mesh.tris = (u32)(b.idx.size() / 3);
    c.ready = true;
    c.meshVersion = b.version;
    c.lastUsed = m_clock;
    if (b.L == 0 && b.vol) m_vol[k] = b.vol;
}

void VoxelWorld::worker() {
    while (true) {
        Job job;
        {
            std::unique_lock<std::mutex> lk(m_jobMutex);
            m_jobCv.wait(lk, [&] { return m_stop || !m_jobs.empty(); });
            if (m_stop) return;
            job = std::move(m_jobs.front());
            m_jobs.pop_front();
            m_pendingJobs = (i32)m_jobs.size();
        }
        const u64 tb0 = SDL_GetTicks64();
        Built b = build(job);
        if (std::getenv("WG_LODDBG") && SDL_GetTicks64() - tb0 > 200) std::printf("SLOW L%d %d,%d %llu ms\n", job.L, job.cx, job.cz, (unsigned long long)(SDL_GetTicks64() - tb0));
        std::lock_guard<std::mutex> lk(m_resMutex);
        m_results.push_back(std::move(b));
    }
}

// ── Bauen: Säulen → Blöcke → Bäume → Änderungen → Netz ─────
VoxelWorld::Built VoxelWorld::build(const Job& job) const {
    const auto villSnap = villages();
    const std::vector<Village>& vills = *villSnap;
    Built out;
    out.L = job.L; out.cx = job.cx; out.cz = job.cz; out.version = job.version;
    const i32 L = job.L, S = 1 << L;
    const Gen g{ m_world, m_origin };
    const i32 bx0 = job.cx * C, bz0 = job.cz * C;

    // Säulen mit Rand
    std::vector<Col> cols((size_t)CP * CP);
    i32 ymin = INT_MAX, ymax = INT_MIN;
    for (i32 lz = -1; lz <= C; ++lz)
        for (i32 lx = -1; lx <= C; ++lx) {
            Col& c = cols[(size_t)(lz + 1) * CP + (lx + 1)];
            c = g.column(bx0 + lx, bz0 + lz, S, L);
            ymin = std::min(ymin, c.top);
            ymax = std::max({ ymax, c.top, c.wtop > c.top ? c.wtop - 1 : c.top, c.top + (i32)c.canopyH });
        }
    // steile Stufen: Fels statt Gras (Schnee bleibt)
    for (i32 lz = 0; lz < C; ++lz)
        for (i32 lx = 0; lx < C; ++lx) {
            Col& c = cols[(size_t)(lz + 1) * CP + (lx + 1)];
            if (c.surf == BSnow || c.wtop > c.top + 1) continue;
            i32 dmax = 0;
            for (i32 k = 0; k < 4; ++k) {
                const i32 nx = lx + (k == 0) - (k == 1), nz = lz + (k == 2) - (k == 3);
                dmax = std::max(dmax, c.top - cols[(size_t)(nz + 1) * CP + (nx + 1)].top);
            }
            if (dmax >= 3) { c.surf = c.rock; c.sub = c.rock; c.canopyH = 0; }
            else if (dmax >= 2 && (c.surf == BGrass || c.surf == BForest) && L == 0) c.surf = BDirt;
        }
    // ── Straßen und Gleise (echtes Netz): Fahrbahn auf geglätteter Höhe, Bankett, Böschung, Brücken ──
    std::vector<RoadSeg> railSegs;   // Gleise: als durchgehende Schienen gezeichnet (nicht Block für Block)
    std::vector<RoadSeg> roadSegs;   // Straßen: Markierungen und Leitplanken entlang der echten Linie
    if (m_roads && L <= 4) {
        const f32 fS0 = (f32)S, pad = 40.f + fS0;
        std::vector<RoadSeg> rs;
        m_roads->query((f32)bx0 * fS0 - pad, (f32)bz0 * fS0 - pad, (f32)(bx0 + C) * fS0 + pad, (f32)(bz0 + C) * fS0 + pad, rs);
        if (L <= 2)   // Ortsstraßen der Dörfer und Städte
            for (const Village& vg : vills) {
                if ((f32)vg.x1 + 40.f < (f32)bx0 * fS0 - pad || (f32)vg.x0 - 40.f > (f32)(bx0 + C) * fS0 + pad ||
                    (f32)vg.z1 + 40.f < (f32)bz0 * fS0 - pad || (f32)vg.z0 - 40.f > (f32)(bz0 + C) * fS0 + pad) continue;
                for (const RoadSeg& st : vg.streets) {
                    if (std::max(st.a.x, st.b.x) + pad < (f32)bx0 * fS0 || std::min(st.a.x, st.b.x) - pad > (f32)(bx0 + C) * fS0 ||
                        std::max(st.a.y, st.b.y) + pad < (f32)bz0 * fS0 || std::min(st.a.y, st.b.y) - pad > (f32)(bz0 + C) * fS0) continue;
                    rs.push_back(st);
                }
            }
        if (L >= 3)   // fern: große Straßen (mit Auffahrten) und alle Eisenbahngleise
            rs.erase(std::remove_if(rs.begin(), rs.end(), [](const RoadSeg& r) {
                const u8 c = roadClass(r.type);
                if (isRail(r.type)) return c == RTram || c == RSubway;   // alle Eisenbahngleise (sonst enden sie fern an Stückgrenzen)
                return c > RPrimary; }), rs.end());
        if (L <= 4) for (const RoadSeg& r : rs) (isRail(r.type) ? railSegs : roadSegs).push_back(r);   // als Fläche gezeichnet (bis weit in die Ferne)
        if (!rs.empty()) {
            for (i32 lz = -1; lz <= C; ++lz)
                for (i32 lx = -1; lx <= C; ++lx) {
                    Col& c = cols[(size_t)(lz + 1) * CP + (lx + 1)];
                    const glm::vec2 p(((f32)(bx0 + lx) + 0.5f) * fS0, ((f32)(bz0 + lz) + 0.5f) * fS0);
                    // nächstgelegenes Stück, gemessen am Rand der Fahrbahn; Straße vor Gleis
                    f32 best = 1e9f, bd = 0.f, bh = 0.f, blat = 0.f; u8 bt = 0; glm::vec2 bdir(1.f, 0.f); f32 along = 0.f;
                    f32 bover = 0.f; glm::vec2 bend(0.f);   // wie weit hinter dem Ende des Stücks (0 = daneben)
                    for (const RoadSeg& r : rs) {
                        const glm::vec2 ab = r.b - r.a;
                        const f32 l2 = glm::dot(ab, ab);
                        const f32 tu = l2 > 1e-6f ? glm::dot(p - r.a, ab) / l2 : 0.f;
                        const f32 t = std::clamp(tu, 0.f, 1.f);
                        const f32 d = glm::length(p - (r.a + ab * t));
                        const f32 e = d - roadHalfWidth(r.type) + (isRail(r.type) ? 0.3f : 0.f);
                        if (e < best) {
                            best = e; bd = d; bh = r.ha + (r.hb - r.ha) * t; bt = r.type;
                            bover = l2 > 1e-6f ? std::max(-tu, tu - 1.f) * std::sqrt(l2) : 0.f;
                            bend = tu < 0.5f ? r.a : r.b;
                            bdir = l2 > 1e-6f ? ab / std::sqrt(l2) : glm::vec2(1.f, 0.f);
                            along = glm::dot(p, bdir);
                            const glm::vec2 off = p - (r.a + ab * t);
                            blat = bdir.x * off.y - bdir.y * off.x;   // seitlich, mit Vorzeichen (links/rechts der Mitte)
                        }
                    }
                    if (best > 30.f) continue;
                    // erhöhte Straße über einem Gleis: das Gleis bestimmt den Boden (nicht zuschütten), die Straße
                    // darüber bekommt eine Brückenplatte
                    i32 overDeck = INT_MIN;
                    if (!isRail(bt) && best <= 0.f) {
                        for (const RoadSeg& r : rs) {
                            if (!isRail(r.type) || roadClass(r.type) == RSubway) continue;
                            const glm::vec2 ab = r.b - r.a;
                            const f32 l2 = glm::dot(ab, ab);
                            if (l2 < 1e-6f) continue;
                            const f32 t = std::clamp(glm::dot(p - r.a, ab) / l2, 0.f, 1.f);
                            const f32 d = glm::length(p - (r.a + ab * t));
                            const f32 rh = r.ha + (r.hb - r.ha) * t;
                            if (d - roadHalfWidth(r.type) > 1.5f || bh - rh < 2.5f) continue;
                            overDeck = (i32)std::floor((bh - 0.35f) / fS0) - 1;
                            best = d - roadHalfWidth(r.type); bd = d; bh = rh; bt = r.type;
                            bdir = ab / std::sqrt(l2); along = glm::dot(p, bdir);
                            const glm::vec2 off = p - (r.a + ab * t);
                            blat = bdir.x * off.y - bdir.y * off.x;
                            break;
                        }
                    }
                    // hinter dem Ende einer Sackgasse: die Fläche endet dort – nichts abgraben (sonst eine Grube)
                    if (bover > 0.25f * fS0) {
                        bool joined = false;
                        for (const RoadSeg& r : rs) {   // geht ein anderes Stück von hier aus weiter (in Richtung dieser Säule)?
                            const bool atA = glm::length(r.a - bend) < 1.5f, atB = glm::length(r.b - bend) < 1.5f;
                            if (atA == atB) continue;
                            const glm::vec2 other = atA ? r.b : r.a;
                            if (glm::dot(other - bend, p - bend) > 0.f) { joined = true; break; }
                        }
                        if (!joined) continue;
                    }
                    // Kreuzung: ein anderes Stück mit deutlich anderer Richtung reicht auch hierher
                    bool crossing = false;
                    for (const RoadSeg& r : rs) {
                        const glm::vec2 ab = r.b - r.a;
                        const f32 l2 = glm::dot(ab, ab);
                        if (l2 < 1e-6f) continue;
                        const f32 t = std::clamp(glm::dot(p - r.a, ab) / l2, 0.f, 1.f);
                        if (glm::length(p - (r.a + ab * t)) > roadHalfWidth(r.type) + 2.f) continue;
                        if (std::abs(glm::dot(ab / std::sqrt(l2), bdir)) < 0.8f) { crossing = true; break; }
                    }
                    if (std::getenv("WG_ROADDBG") && L == 0 && best < 0.f && lx == 8 && lz == 8)   // Test
                        std::printf("ROAD chunk %d,%d p=%.1f,%.1f typ=%d d=%.1f bh=%.1f top=%d wtop=%d\n", bx0, bz0, p.x, p.y, bt, bd, bh, c.top, c.wtop);
                    const bool rail = isRail(bt);
                    const f32 hw = roadHalfWidth(bt);
                    // fein: auch Zellen, die die Fahrbahn nur anschneiden, liegen auf Fahrbahnhöhe – der Belag
                    // selbst wird als Fläche mit geraden Rändern darübergelegt (keine Treppenkanten)
                    const f32 inner = hw + (L > 0 ? fS0 * 0.5f : (rail ? 0.f : 0.75f));
                    // Oberkante der Fahrbahn ≈ bh; fein: Halbblöcke für den halben Meter (sanfte Steigung)
                    i32 roadTop = (i32)std::floor((bh - 0.35f) / fS0) - 1;   // Blöcke unter der Fläche
                    bool halfStep = false;
                    if (L == 0) {
                        const f32 fr = bh - std::floor(bh);
                        roadTop = (i32)std::floor(bh - 0.35f) - 1;   // Blöcke enden unter der Fläche (sie liegt auf bh, Rand in Kurven bis 0,3 m tiefer)
                        halfStep = false; (void)fr;
                    }
                    const bool water = c.wtop > c.top + 1;
                    // zwischen zwei parallelen Gleisen/Fahrbahnen (bis 5 m Abstand): Zwischenraum auffüllen,
                    // keine Schlucht zwischen zwei Brücken
                    bool between = false;
                    if (bd > inner && best < (isRail(bt) ? 25.f : 8.f)) {
                        const glm::vec2 q1 = p - glm::vec2(-bdir.y, bdir.x) * blat;   // Lotpunkt auf dem nächsten Stück (ungefähr)
                        for (const RoadSeg& r : rs) {
                            if (isRail(r.type) != isRail(bt)) continue;
                            const glm::vec2 ab = r.b - r.a;
                            const f32 l2 = glm::dot(ab, ab);
                            if (l2 < 1e-6f) continue;
                            if (std::abs(glm::dot(ab / std::sqrt(l2), bdir)) < 0.9f) continue;
                            const f32 t = std::clamp(glm::dot(p - r.a, ab) / l2, 0.f, 1.f);
                            const glm::vec2 q2 = r.a + ab * t;
                            const f32 e2 = glm::length(p - q2) - roadHalfWidth(r.type);
                            if (e2 <= 0.f || e2 > (isRail(bt) ? 25.f : 8.f)) continue;
                            if (glm::dot(q1 - p, q2 - p) < 0.f) { between = true; break; }
                        }
                    }
                    if (bd <= inner || between) {
                        c.noTree = true;
                        c.canopyH = 0;
                        // Belag: Schotter fürs Gleis, Asphalt; Kreisstraßen rissiger Asphalt; Markierungen als Blöcke
                        const u8 cls = roadClass(bt);
                        const bool nsDir = std::abs(bdir.y) >= std::abs(bdir.x);
                        const bool dashOn = std::fmod(std::abs(along), 6.f) < 3.f;
                        u8 mat = rail ? BGravelDirt : (cls == RTertiary ? BAsphaltCracked : BAsphalt);
                        if (L == 0 && !rail && bd > hw - 0.6f) mat = BGravelPath;   // Rand: Bankett, darüber liegt der Belag
                        (void)nsDir; (void)dashOn;   // Markierungen: als Linien entlang der Straße (unten)
                        const bool realTunnel = (bt & kRoadTunnel) != 0, realBridge = (bt & kRoadBridge) != 0;
                        if (!water && c.top - roadTop > (realTunnel ? 2 : 8)) {
                            // Berg: Tunnel statt Einschnitt – das Gelände bleibt, innen 6 m hohl
                            c.tunLo = roadTop + 1; c.tunHi = roadTop + 6;
                            c.surf = c.surf; 
                        } else if (water || roadTop - c.top > (realBridge ? 1 : 4)) {
                            // Brücke: Platte auf Fahrbahnhöhe, Pfeiler alle 16 m in der Mitte
                            c.deck = std::max(roadTop, c.wtop);
                            c.deckB = mat;
                            c.pillar = L == 0 && bd < 1.2f && std::fmod(std::abs(along), 16.f) < 1.f;
                            if (c.pillar)   // kein Pfeiler auf Gleisen oder der Autobahn darunter
                                for (const RoadSeg& o : rs) {
                                    const glm::vec2 ob = o.b - o.a;
                                    const f32 l2 = glm::dot(ob, ob);
                                    const f32 tt = l2 > 1e-6f ? std::clamp(glm::dot(p - o.a, ob) / l2, 0.f, 1.f) : 0.f;
                                    // kein Pfeiler auf einer tiefer liegenden Strecke (Gleis, Autobahn; unter einem Gleis-Viadukt jede Straße)
                                    if (o.ha + (o.hb - o.ha) * tt > bh - 3.f) continue;
                                    if (!(isRail(o.type) || roadClass(o.type) == RMotorway || isRail(bt))) continue;
                                    if (glm::length(p - (o.a + ob * tt)) < roadHalfWidth(o.type) + 2.f) { c.pillar = false; break; }
                                }
                        } else {
                            c.top = between ? std::min(c.top, roadTop - 1) : roadTop;   // zwischen Strecken eine Stufe tiefer: nichts ragt durch die Fläche
                            c.surf = mat;
                            c.sub = BGravel; c.subN = 2;
                            c.wtop = INT_MIN;
                            (void)halfStep;   // Stufen: Rampen statt Halbblöcke (unten)
                            c.paved = rail ? 2 : (mat == BAsphaltCracked ? 3 : 1);
                            c.pdir = bdir;
                            c.between = between;
                            if (overDeck != INT_MIN && overDeck > c.top + 3) { c.deck = overDeck; c.deckB = BAsphalt; c.pillar = false; }
                        }
                    } else if (!water) {
                        // neben der Fahrbahn bleibt das Gelände, wie es ist (blockig); die gezeichnete Schräge reicht
                        // von der Bankettkante bis zur Oberkante des nächsten Blocks. Nur keine Bäume direkt daneben.
                        const f32 e = (bd - inner) / fS0;
                        if (e < 2.f) { c.noTree = true; c.canopyH = 0; }
                    }
                }
            // Nichts darf auf einer Strecke stehen: jede Säule im Fahrraum irgendeiner Strecke (nicht nur der nächsten)
            // bleibt unter deren Fläche; kein Pfeiler und keine fremde Brückenplatte im Lichtraum (≈ 6 m darüber)
            for (i32 lz = -1; lz <= C; ++lz)
                for (i32 lx = -1; lx <= C; ++lx) {
                    Col& c = cols[(size_t)(lz + 1) * CP + (lx + 1)];
                    const glm::vec2 p(((f32)(bx0 + lx) + 0.5f) * fS0, ((f32)(bz0 + lz) + 0.5f) * fS0);
                    for (const RoadSeg& r : rs) {
                        if ((r.type & kRoadTunnel) && c.tunHi >= c.tunLo) continue;   // im Tunnel: schon hohl
                        const glm::vec2 ab = r.b - r.a;
                        const f32 l2 = glm::dot(ab, ab);
                        const f32 t = l2 > 1e-6f ? std::clamp(glm::dot(p - r.a, ab) / l2, 0.f, 1.f) : 0.f;
                        const f32 reach = roadHalfWidth(r.type) + (isRail(r.type) ? 0.6f : 0.3f) + (L > 0 ? fS0 * 0.5f : 0.f);
                        if (glm::length(p - (r.a + ab * t)) > reach) continue;
                        const f32 h = r.ha + (r.hb - r.ha) * t;
                        const i32 lim = (i32)std::floor((h - 0.35f) / fS0) - 1;   // Blöcke enden unter der Fläche
                        const i32 clear = (i32)std::ceil((h + 6.f) / fS0);         // Lichtraum darüber
                        if (c.top > lim && c.top <= clear && !(c.tunHi >= c.tunLo && c.tunLo <= lim + 1)) {
                            // Berg weit darüber: Tunnel statt Abtragen
                            if ((f32)(c.top - lim) * fS0 > 8.f) { c.tunLo = std::min(c.tunHi >= c.tunLo ? c.tunLo : INT_MAX, lim + 1); c.tunHi = std::max(c.tunHi, lim + (i32)std::ceil(6.f / fS0)); }
                            else { c.top = lim; c.canopyH = 0; c.noTree = true; }
                        }
                        if (c.deck != INT_MIN && c.deck > lim && c.deck <= clear) {
                            // fremde Brückenplatte im Lichtraum: höher legen geht nicht – dann über der Strecke weglassen
                            if (c.deck * fS0 < h - 0.5f) {} else c.deck = INT_MIN;
                        }
                        if (c.pillar && c.deck != INT_MIN && (f32)c.deck * fS0 > h) c.pillar = false;   // kein Pfeiler auf der Strecke
                    }
                }
            // Verkehrsinseln: einzelne Blöcke zwischen Fahrbahnen eben machen; von Straßen umschlossene Flächen
            // (Kreisverkehr) eben auf Fahrbahnhöhe mit Wiese und Blumen
            if (L == 0) {
                std::vector<RoadSeg> roadsOnly;
                for (const RoadSeg& r : rs) if (!isRail(r.type) && !(r.type & kRoadTunnel)) roadsOnly.push_back(r);
                const std::vector<const std::vector<RoadSeg>*> lists{ &roadsOnly };
                std::vector<i32> newTop((size_t)CP * CP, INT_MIN);
                for (i32 lz = -1; lz <= C; ++lz)
                    for (i32 lx = -1; lx <= C; ++lx) {
                        Col& c = cols[(size_t)(lz + 1) * CP + (lx + 1)];
                        if (c.paved || c.deck != INT_MIN || c.wtop > c.top + 1 || roadsOnly.empty()) continue;
                        const glm::vec2 p(((f32)(bx0 + lx) + 0.5f) * fS0, ((f32)(bz0 + lz) + 0.5f) * fS0);
                        // nächste Fahrbahn (Höhe, Abstand)
                        f32 bd = 1e9f, bh = 0.f;
                        for (const RoadSeg& r : roadsOnly) {
                            const glm::vec2 ab = r.b - r.a;
                            const f32 l2 = glm::dot(ab, ab);
                            const f32 t = l2 > 1e-6f ? std::clamp(glm::dot(p - r.a, ab) / l2, 0.f, 1.f) : 0.f;
                            const f32 d = glm::length(p - (r.a + ab * t)) - roadHalfWidth(r.type);
                            if (d < bd) { bd = d; bh = r.ha + (r.hb - r.ha) * t; }
                        }
                        if (bd > 25.f) continue;
                        int pavedN = 0, maxPavedTop = INT_MIN;
                        for (i32 dz = -1; dz <= 1; ++dz)
                            for (i32 dx = -1; dx <= 1; ++dx) {
                                if (!dx && !dz) continue;
                                const i32 nx = lx + dx, nz = lz + dz;
                                if (nx < -1 || nx > C || nz < -1 || nz > C) continue;
                                const Col& n = cols[(size_t)(nz + 1) * CP + (nx + 1)];
                                if (n.paved == 1 || n.paved == 3) { ++pavedN; maxPavedTop = std::max(maxPavedTop, n.top); }
                            }
                        const i32 flat = (i32)std::floor(bh) - 1;   // Oberkante knapp unter der Fahrbahn
                        if (pavedN >= 5) { newTop[(size_t)(lz + 1) * CP + (lx + 1)] = std::min(c.top, std::max(maxPavedTop, flat)); c.noTree = true; c.canopyH = 0; }
                        if (bd < 14.f && enclosedByRoads(p, lists, 16.f)) {
                            newTop[(size_t)(lz + 1) * CP + (lx + 1)] = flat;
                            c.flowers = true; c.surf = BGrass; c.noTree = true; c.canopyH = 0;
                        }
                    }
                for (size_t i = 0; i < newTop.size(); ++i) if (newTop[i] != INT_MIN) cols[i].top = newTop[i];
            }
            // Angleichung am Rand jeder Strecke: neben dem Bankett immer mindestens ein Block Streifen. Seine Blöcke
            // liegen unter einer schrägen Fläche, die von der Bankettkante bis zur Oberkante des nächsten
            // unveränderten Blocks reicht – egal ob hinauf oder hinunter, auch bei schräg verlaufender Strecke
            if (L <= 4) {
                constexpr f32 bkW = 0.45f;   // Bankett
                const f32 band = fS0;        // Streifen: ein Block
                std::vector<const RoadSeg*> edgeSegs;
                for (const RoadSeg& r : rs) if (!(r.type & kRoadTunnel) && glm::length(r.b - r.a) > 0.01f) edgeSegs.push_back(&r);
                auto latInfo = [&](glm::vec2 q, const RoadSeg& r, f32& lat, f32& t) {
                    const glm::vec2 ab = r.b - r.a;
                    const f32 l2 = glm::dot(ab, ab);
                    t = std::clamp(glm::dot(q - r.a, ab) / l2, 0.f, 1.f);
                    lat = glm::length(q - (r.a + ab * t));
                };
                auto natTopAt = [&](glm::vec2 q) {   // Oberkante der Blöcke an q (diese Stufe), Meter
                    const i32 lx = (i32)std::floor(q.x / fS0) - bx0, lz = (i32)std::floor(q.y / fS0) - bz0;
                    if (lx >= -1 && lx <= C && lz >= -1 && lz <= C) return (f32)(cols[(size_t)(lz + 1) * CP + (lx + 1)].top + 1) * fS0;
                    const Col cc = g.column((i32)std::floor(q.x / fS0), (i32)std::floor(q.y / fS0), S, L);
                    return (f32)(cc.top + 1) * fS0;
                };
                std::vector<i32> lowTo((size_t)CP * CP, INT_MAX);
                for (i32 lz = -1; lz <= C; ++lz)
                    for (i32 lx = -1; lx <= C; ++lx) {
                        Col& c = cols[(size_t)(lz + 1) * CP + (lx + 1)];
                        if (c.between || c.flowers || c.deck != INT_MIN || c.tunHi >= c.tunLo || c.wtop > c.top + 1) continue;
                        const f32 x0 = (f32)(bx0 + lx) * fS0, z0 = (f32)(bz0 + lz) * fS0;
                        const glm::vec2 cc(x0 + fS0 * 0.5f, z0 + fS0 * 0.5f);
                        const RoadSeg* nr = nullptr; f32 nd = 1e9f;
                        for (const RoadSeg* r : edgeSegs) {
                            f32 lat, t; latInfo(cc, *r, lat, t);
                            const f32 dd = lat - roadHalfWidth(r->type);
                            if (dd < nd) { nd = dd; nr = r; }
                        }
                        if (!nr || nd > bkW + band + fS0) continue;
                        const RoadSeg& r = *nr;
                        const f32 hw = roadHalfWidth(r.type), lim = hw + bkW;
                        // Ortsstraßen liegen eben im Ort: nur die Randzelle; echte Strecken: mindestens ein Block Streifen
                        const f32 bandR = roadClass(r.type) == RLocal ? 0.f : band;
                        const glm::vec2 ab = r.b - r.a;
                        const f32 len = glm::length(ab);
                        const glm::vec2 dd = ab / len, nn(-dd.y, dd.x);
                        const f32 side = glm::dot(cc - r.a, nn) >= 0.f ? 1.f : -1.f;
                        const glm::vec2 out = nn * side;
                        const f32 bmax = isRail(r.type) ? 0.f : std::min(0.05f, 0.3f / std::max(hw, 0.1f));
                        auto edgeH = [&](glm::vec2 q) {
                            const f32 t = std::clamp(glm::dot(q - r.a, ab) / (len * len), 0.f, 1.f);
                            const f32 bb = std::clamp(r.ba + (r.bb - r.ba) * t, -bmax, bmax);
                            return r.ha + (r.hb - r.ha) * t + 0.04f - bb * hw * side - 0.04f;
                        };
                        const glm::vec2 cor[4] = { { x0, z0 }, { x0 + fS0, z0 }, { x0 + fS0, z0 + fS0 }, { x0, z0 + fS0 } };
                        f32 lats[4]; bool anyOut = false, anyIn = false;
                        for (int k = 0; k < 4; ++k) {
                            lats[k] = glm::dot(cor[k] - r.a, nn) * side;
                            if (lats[k] > lim + 0.01f) anyOut = true;
                            if (lats[k] < lim + bandR + (bandR == 0.f ? 0.01f : 0.f)) anyIn = true;
                        }
                        if (!anyOut || !anyIn) continue;   // ganz unter Bankett/Fahrbahn bzw. ganz außerhalb des Streifens
                        // Zelle im Streifen? (ein Teil liegt näher als Bankett + ein Block)
                        f32 minLat = 1e9f;
                        for (int k = 0; k < 4; ++k) minLat = std::min(minLat, lats[k]);
                        if (minLat > lim + bandR) continue;
                        f32 minH = 1e9f;
                        const Col* look = nullptr;
                        for (int k = 0; k < 4; ++k) {
                            const f32 dq = lats[k] - lim;
                            const f32 E = edgeH(cor[k]);
                            if (dq <= 0.f) { c.skH[k] = E; minH = std::min(minH, E); continue; }
                            // nächster unveränderter Block: hinter dem Streifen, quer zur Strecke
                            const glm::vec2 probe = cor[k] + out * (std::max(0.f, bandR - dq) + fS0 * 0.5f);
                            const f32 G = natTopAt(probe) - 0.02f;
                            const f32 w = bandR > 0.f ? std::clamp(dq / bandR, 0.f, 1.f) : 1.f;
                            c.skH[k] = E + (G - E) * w;
                            minH = std::min(minH, c.skH[k]);
                            if (!look) {
                                const i32 plx = (i32)std::floor(probe.x / fS0) - bx0, plz = (i32)std::floor(probe.y / fS0) - bz0;
                                if (plx >= -1 && plx <= C && plz >= -1 && plz <= C) look = &cols[(size_t)(plz + 1) * CP + (plx + 1)];
                            }
                        }
                        c.skirt = true;
                        c.skSeg = r;
                        if (look && !look->paved) {
                            c.skLook = look->surf;
                            c.skTint = (look->surf == BGrass || look->surf == BForest) ? look->tint : glm::vec3(1.f);
                        } else { c.skLook = BGravelPath; c.skTint = glm::vec3(1.f); }
                        if (c.skLook == BGravelPath || c.skLook == BGravelDirt || c.skLook == BAsphalt || c.skLook == BAsphaltCracked) c.skLook = BGravelPath;
                        c.noTree = true; c.canopyH = 0;
                        // Blöcke im Streifen unter die Fläche
                        lowTo[(size_t)(lz + 1) * CP + (lx + 1)] = (i32)std::floor(minH / fS0 - 0.001f) - 1;
                    }
                for (size_t i = 0; i < lowTo.size(); ++i) if (lowTo[i] != INT_MAX) cols[i].top = std::min(cols[i].top, lowTo[i]);
            }
            // Rampen: wo die Fahrbahn eine Blockstufe hinaufgeht, ein abgeschrägter Block auf der unteren Stufe
            constexpr bool kRamps = false;   // Fahrbahn liegt jetzt als Fläche darüber
            if (kRamps && L == 0)
                for (i32 lz = -1; lz <= C; ++lz)
                    for (i32 lx = -1; lx <= C; ++lx) {
                        Col& c = cols[(size_t)(lz + 1) * CP + (lx + 1)];
                        if (!c.paved || c.deck != INT_MIN) continue;
                        static const i32 kN[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
                        f32 bestA = -1.f; i32 bestK = -1;
                        for (i32 k = 0; k < 4; ++k) {
                            const i32 nx = lx + kN[k][0], nz = lz + kN[k][1];
                            if (nx < -1 || nx > C || nz < -1 || nz > C) continue;
                            const Col& n = cols[(size_t)(nz + 1) * CP + (nx + 1)];
                            if (!n.paved || n.deck != INT_MIN || n.top != c.top + 1) continue;
                            const f32 a = std::abs(c.pdir.x * (f32)kN[k][0] + c.pdir.y * (f32)kN[k][1]);
                            if (a > bestA) { bestA = a; bestK = k; }
                        }
                        if (bestK < 0) continue;
                        const u8 base = c.paved == 2 ? BRampGravel : c.paved == 3 ? BRampCracked : BRampAsphalt;
                        c.ramp = (u8)(base + bestK);   // Reihenfolge der Blöcke: +x, −x, +z, −z
                    }
            for (const Col& c : cols) {
                ymin = std::min(ymin, c.top);
                if (c.tunHi >= c.tunLo) ymin = std::min(ymin, c.tunLo - 3);   // Tunnel: Boden darunter muss im Bereich liegen
                if (c.deck != INT_MIN) ymax = std::max(ymax, c.deck + 2);
                ymax = std::max(ymax, c.top + 2);
            }
        }
    }
    // ferne Stufen: Häuser als einfache Baukörper (Dach obenauf) – Städte sind auch aus der Ferne zu sehen
    if (L >= 1 && L <= 4) {
        static const u8 kRoofB[6] = { BRoofRed, BRoofSlate, BRoofTileOrange, BShingleBlue, BShingleGreen, BCopperPatina };
        const i32 wx0 = bx0 * S, wz0 = bz0 * S, wx1 = (bx0 + C) * S, wz1 = (bz0 + C) * S;
        for (const Village& vg : vills) {
            if (vg.x1 < wx0 - S || vg.x0 > wx1 + S || vg.z1 < wz0 - S || vg.z0 > wz1 + S) continue;
            for (const House& hs : vg.houses) {
                const i32 dx = (hs.rot == 1 || hs.rot == 3) ? hs.D : hs.W, dz = (hs.rot == 1 || hs.rot == 3) ? hs.W : hs.D;
                if (hs.x0 + dx < wx0 - S || hs.x0 > wx1 + S || hs.z0 + dz < wz0 - S || hs.z0 > wz1 + S) continue;
                const i32 topB = hs.base + 1 + 3 * std::max<i32>(hs.floors, 1) + hs.D / 4;   // Mitte der Dachschräge
                for (i32 lz = -1; lz <= C; ++lz)
                    for (i32 lx = -1; lx <= C; ++lx) {
                        const f32 cx = ((f32)(bx0 + lx) + 0.5f) * (f32)S, cz = ((f32)(bz0 + lz) + 0.5f) * (f32)S;
                        // Mitte der Säule im Haus (grob: bei großen Stufen auch, wenn das Haus die halbe Säule deckt)
                        const f32 m = std::max(0.f, (f32)S * 0.5f - std::min(dx, dz) * 0.5f);
                        if (cx < (f32)hs.x0 - m || cx > (f32)(hs.x0 + dx) + m || cz < (f32)hs.z0 - m || cz > (f32)(hs.z0 + dz) + m) continue;
                        Col& c = cols[(size_t)(lz + 1) * CP + (lx + 1)];
                        const i32 t = (i32)std::floor((f32)topB / (f32)S);
                        if (t <= c.top || c.wtop > c.top + 1 || c.paved) continue;
                        c.top = t;
                        c.surf = kRoofB[std::min<u8>(hs.roof, 5)];
                        c.sub = hs.style == 1 ? BStoneBrick : hs.style == 4 ? BCopper : hs.style == 5 ? BBrickCracked : hs.style == 2 ? BLogOak : BPlaster;
                        c.subN = 64;
                        c.canopyH = 0; c.noTree = true;
                        ymax = std::max(ymax, t + 2);
                    }
            }
        }
    }
    std::vector<TreeSpec> trees;
    if (L == 0) {
        collectTrees(g, bx0, bz0, trees, vills);
        // keine Bäume auf Straßen, Gleisen und Böschungen
        trees.erase(std::remove_if(trees.begin(), trees.end(), [&](const TreeSpec& t) {
            const i32 lx = t.x - bx0, lz = t.z - bz0;
            if (lx < -1 || lx > C || lz < -1 || lz > C) {
                // Stamm im Nachbarstück: dort entfernt, wenn er an einer Straße steht – hier dann auch die Krone
                const glm::vec2 tp((f32)t.x + 0.5f, (f32)t.z + 0.5f);
                for (const std::vector<RoadSeg>* v : { &roadSegs, &railSegs })
                    for (const RoadSeg& r : *v) {
                        const glm::vec2 ab = r.b - r.a;
                        const f32 l2 = glm::dot(ab, ab);
                        const f32 tt = l2 > 1e-6f ? std::clamp(glm::dot(tp - r.a, ab) / l2, 0.f, 1.f) : 0.f;
                        if (glm::length(tp - (r.a + ab * tt)) < roadHalfWidth(r.type) + 8.f) return true;
                    }
                return false;
            }
            return cols[(size_t)(lz + 1) * CP + (lx + 1)].noTree;
        }), trees.end());
        if (!trees.empty()) ymax += kTreeTall;
        for (const Village& vg : vills)
            for (const House& hs : vg.houses) {
                if (hs.x0 - 8 > bx0 + C || hs.x0 + hs.W + 8 < bx0 - 1 || hs.z0 - 10 > bz0 + C || hs.z0 + hs.D + 10 < bz0 - 1) continue;
                ymin = std::min(ymin, hs.base - 9);
                ymax = std::max(ymax, hs.base + 1 + 3 * std::max<i32>(hs.floors, 1) + hs.D / 2 + 8);
            }
        for (const EditPt& e : job.edits) { ymin = std::min(ymin, e.y); ymax = std::max(ymax, e.y); }
    }
    ymin -= 1 + (L == 0 ? 0 : 0);
    ymin -= 4;   // Platz für die Schürzen an den Rändern (Übergang der Stufen)
    ymax += 1;

    auto vol = std::make_shared<Volume>();
    vol->bx0 = bx0; vol->bz0 = bz0; vol->ymin = ymin; vol->ymax = ymax; vol->H = ymax - ymin + 1;
    vol->data.assign((size_t)CP * CP * vol->H, BAir);
    for (i32 lz = -1; lz <= C; ++lz)
        for (i32 lx = -1; lx <= C; ++lx) {
            const Col& c = cols[(size_t)(lz + 1) * CP + (lx + 1)];
            for (i32 y = ymin; y <= ymax; ++y) {
                u8 b = BAir;
                if (y >= c.tunLo && y <= c.tunHi) b = BAir;                                       // Tunnel
                else if (y <= c.top) b = y == c.top ? c.surf : (y > c.top - c.subN ? c.sub : c.rock);
                else if (c.deck != INT_MIN && y == c.deck) b = c.deckB;                         // Brückenplatte
                else if (c.deck != INT_MIN && y > c.deck) b = (c.rail && y == c.deck + 1) ? c.rail : BAir;
                else if (c.pillar && c.deck != INT_MIN && y < c.deck) b = BBridgeStone;          // Pfeiler
                else if (c.rail && c.deck == INT_MIN && y == c.top + 1) b = c.rail;              // Gleis auf dem Schotter
                else if (c.slab && y == c.top + 1) b = c.slab;                                   // Halbblock der Fahrbahn
                else if (c.ramp && y == c.top + 1) b = c.ramp;                                   // Rampe an der Stufe
                else if (c.flowers && y == c.top + 1 && L == 0) {                                // Blumen auf der Verkehrsinsel
                    u32 hh = (u32)(bx0 + lx) * 73856093u ^ (u32)(bz0 + lz) * 19349663u;
                    hh ^= hh >> 13; hh *= 0x5bd1e995u; hh ^= hh >> 15;
                    if (hh % 100u < 55u) b = (u8)(BFlowerA + (hh >> 8) % 4u);
                }
                else if (y < c.wtop) b = BWater;
                else if (c.canopyH > 0 && y <= c.top + c.canopyH) {
                    b = (L == 1 && y <= c.top + std::max(1, c.canopyH / 3)) ? BLogOak : c.canopyLeaf;
                }
                vol->at(lx, y, lz) = b;
            }
        }
    if (L == 0) {
        // Dörfer: Straße, dann Häuser
        auto groundAt = [&](i32 x, i32 z) -> i32 {
            const i32 lx = x - bx0, lz = z - bz0;
            if (lx < -1 || lx > C || lz < -1 || lz > C) return INT_MIN;
            return cols[(size_t)(lz + 1) * CP + (lx + 1)].top;
        };
        auto setV = [&](i32 x, i32 y, i32 z, u8 b, int mode) {
            const i32 lx = x - bx0, lz = z - bz0;
            if (lx < -1 || lx > C || lz < -1 || lz > C || y < ymin || y > ymax) return;
            u8& v = vol->at(lx, y, lz);
            if (mode == 1 && v != BAir && v != BWater) return;
            {   // nichts auf Fahrbahn oder Gleis (Zäune, Büsche, Hausteile)
                const Col& cc = cols[(size_t)(lz + 1) * CP + (lx + 1)];
                if (b != BAir && (cc.paved || cc.deck != INT_MIN) && y > cc.top) return;
            }
            v = b;
        };
        for (const Village& vg : vills) {
            if (vg.x1 < bx0 - 12 || vg.x0 > bx0 + C + 12 || vg.z1 < bz0 - 12 || vg.z0 > bz0 + C + 12) continue;
            for (const House& hs : vg.houses) {
                const i32 ext = std::max(hs.W, hs.D) + 10;
                if (hs.x0 - ext > bx0 + C || hs.x0 + ext < bx0 - 1 || hs.z0 - ext > bz0 + C || hs.z0 + ext < bz0 - 1) continue;
                buildHouse(hs, setV, groundAt);
            }
        }
        // Bahnübergänge (Straße und Gleis auf gleicher Höhe): Andreaskreuz auf einem Pfosten an beiden Seiten
        for (const RoadSeg& rd : roadSegs) {
            const glm::vec2 ab = rd.b - rd.a;
            const f32 la = glm::length(ab);
            if (la < 0.5f) continue;
            for (const RoadSeg& rl : railSegs) {
                if (roadClass(rl.type) == RTram) continue;
                const glm::vec2 sv = rl.b - rl.a;
                const f32 den = ab.x * sv.y - ab.y * sv.x;
                if (std::abs(den) < 1e-6f) continue;
                const glm::vec2 qp = rl.a - rd.a;
                const f32 t = (qp.x * sv.y - qp.y * sv.x) / den, u = (qp.x * ab.y - qp.y * ab.x) / den;
                if (t < 0.f || t > 1.f || u < 0.f || u > 1.f) continue;
                const f32 hr = rd.ha + (rd.hb - rd.ha) * t, hq = rl.ha + (rl.hb - rl.ha) * u;
                if (std::abs(hr - hq) > 1.0f) continue;   // Brücke/Unterführung: kein Übergang
                const glm::vec2 P = rd.a + ab * t, d = ab / la, nn(-d.y, d.x);
                const f32 hw = roadHalfWidth(rd.type), off = roadHalfWidth(rl.type) + 3.0f;
                const glm::vec2 sl = glm::normalize(sv);
                const f32 sinA = std::max(0.3f, std::abs(d.x * sl.y - d.y * sl.x));   // schräge Kreuzung: weiter weg
                for (const f32 sd : { -1.f, 1.f }) {
                    const glm::vec2 q = P - d * (sd * off / sinA) + nn * (sd * (hw + 1.1f));
                    const i32 qx = (i32)std::floor(q.x), qz = (i32)std::floor(q.y);
                    const i32 g0 = groundAt(qx, qz);
                    if (g0 == INT_MIN) continue;
                    const i32 gy = std::max(g0, (i32)std::floor(hr - 0.3f));
                    setV(qx, gy + 1, qz, BFence, 0);
                    setV(qx, gy + 2, qz, std::abs(d.x) > std::abs(d.y) ? BSignAndreasZ : BSignAndreasX, 0);
                }
            }
        }
        for (const TreeSpec& t : trees)
            placeTree(t, [&](i32 x, i32 y, i32 z, u8 b, bool force) {
                const i32 lx = x - bx0, lz = z - bz0;
                if (lx < -1 || lx > C || lz < -1 || lz > C || y < ymin || y > ymax) return;
                u8& v = vol->at(lx, y, lz);
                if (force ? (v == BAir || v == BWater || isLeaf(v)) : (v == BAir)) v = b;
            });
        for (const EditPt& e : job.edits) {
            const i32 lx = e.x - bx0, lz = e.z - bz0;
            if (lx < -1 || lx > C || lz < -1 || lz > C || e.y < ymin || e.y > ymax) continue;
            vol->at(lx, e.y, lz) = e.b;
        }
    }

    // ── Netz ──
    const Volume& V = *vol;
    auto solid = [&](i32 lx, i32 y, i32 lz) { return isOpaque(V.get(lx, y, lz)); };   // verdeckt Nachbarflächen
    static const glm::ivec3 kDir[6] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
    // Flächenachsen U, V passend zum Shader (oben/unten: x,z; ±x: z,y; ±z: x,y)
    static const glm::ivec3 kU[6] = { { 0, 0, 1 }, { 0, 0, 1 }, { 1, 0, 0 }, { 1, 0, 0 }, { 1, 0, 0 }, { 1, 0, 0 } };
    static const glm::ivec3 kV[6] = { { 0, 1, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { 0, 0, 1 }, { 0, 1, 0 }, { 0, 1, 0 } };
    const f32 fS = (f32)S;
    glm::vec3 mn(1e30f), mx(-1e30f);
    const u8 sizeBits = (u8)(std::min(L, 15) << 4);

    auto emit = [&](std::vector<BlockVertex>& vv, std::vector<u32>& ii, i32 lx, i32 y, i32 lz, i32 f, u8 b,
                    bool water, bool skirt, f32 yTopOff) {
        const glm::ivec3 d = kDir[f], U = kU[f], Vv = kV[f];
        const BlockInfo& bi = kBlocks[b];
        const bool top = f == 2, bottom = f == 3;
        const u8 layer = top ? bi.top : bottom ? bi.bottom : bi.side;
        u8 flags = top ? bi.flags : bottom ? (u8)(bi.flags & (FLeaf | FCutout | FLogTop | FBlockUV)) : bi.sideFlags;
        if (bottom && (b == BGrass || b == BForest)) flags = 0;
        const Col& col = cols[(size_t)(lz + 1) * CP + (lx + 1)];
        glm::vec3 tint = isLeaf(b) ? leafTint(b) * (0.6f + 0.4f * col.tint) : col.tint;
        if (!(flags & FTint) && !(flags & FGrassSide)) tint = glm::vec3(1.f);
        // Umgebungsverdeckung und Konturen
        const glm::ivec3 p(lx, y, lz), q = p + d;
        f32 ao[4] = { 1.f, 1.f, 1.f, 1.f };
        u8 edges = 0;
        if (!water && !skirt) {
            const i32 su[4] = { -1, 1, 1, -1 }, sv[4] = { -1, -1, 1, 1 };
            for (i32 k = 0; k < 4; ++k) {
                const glm::ivec3 a = q + U * su[k], c2 = q + Vv * sv[k], cc = q + U * su[k] + Vv * sv[k];
                const i32 s1 = solid(a.x, a.y, a.z), s2 = solid(c2.x, c2.y, c2.z), s3 = solid(cc.x, cc.y, cc.z);
                ao[k] = (s1 && s2) ? 0.f : (f32)(3 - (s1 + s2 + s3)) / 3.f;
            }
            const glm::ivec3 nb[4] = { p - U, p + U, p - Vv, p + Vv };
            for (i32 k = 0; k < 4; ++k) {
                const glm::ivec3 n = nb[k], nd = n + d;
                const bool same = solid(n.x, n.y, n.z) && !solid(nd.x, nd.y, nd.z);
                if (!same) edges |= (u8)(1 << k);
            }
        }
        // Ecken der Fläche
        const glm::vec3 base((f32)(bx0 + lx), (f32)y, (f32)(bz0 + lz));
        const glm::vec3 off = glm::vec3(std::max(d.x, 0), std::max(d.y, 0), std::max(d.z, 0));
        const glm::vec3 uf(U), vf(Vv);
        const f32 cu[4] = { 0.f, 1.f, 1.f, 0.f }, cv[4] = { 0.f, 0.f, 1.f, 1.f };
        const u32 i0 = (u32)vv.size();
        for (i32 k = 0; k < 4; ++k) {
            glm::vec3 pw = (base + off + uf * cu[k] + vf * cv[k]) * fS;
            if (yTopOff != 0.f && (top || cv[k] > 0.5f)) pw.y -= yTopOff * fS;
            BlockVertex v;
            v.x = pw.x; v.y = pw.y; v.z = pw.z;
            v.tint = packTint(tint, ao[k]);
            v.layer = layer; v.face = (u8)f; v.flags = flags; v.edgeSize = (u8)(edges | sizeBits);
            vv.push_back(v);
            mn = glm::min(mn, pw); mx = glm::max(mx, pw);
        }
        // Wicklung: von außen gegen den Uhrzeigersinn
        const bool ccw = glm::dot(glm::cross(uf, vf), glm::vec3(d)) > 0.f;
        const bool flip = ao[0] + ao[2] < ao[1] + ao[3];
        u32 t[6];
        if (!flip) { t[0] = 0; t[1] = 1; t[2] = 2; t[3] = 0; t[4] = 2; t[5] = 3; }
        else       { t[0] = 1; t[1] = 2; t[2] = 3; t[3] = 1; t[4] = 3; t[5] = 0; }
        if (!ccw) { std::swap(t[1], t[2]); std::swap(t[4], t[5]); }
        for (u32 k : t) ii.push_back(i0 + k);
    };

    // Sonderformen (Zaun, Tür): Quader innerhalb des Blocks, alle Seiten gezeichnet
    auto emitBox = [&](i32 lx, i32 y, i32 lz, glm::vec3 a, glm::vec3 b2, u8 blk) {
        const BlockInfo& bi = kBlocks[blk];
        const glm::vec3 o((f32)(bx0 + lx), (f32)y, (f32)(bz0 + lz));
        for (i32 f = 0; f < 6; ++f) {
            const glm::ivec3 d = kDir[f];
            const glm::vec3 U(kU[f]), Vv(kV[f]);
            const u8 layer = f == 2 ? bi.top : f == 3 ? bi.bottom : bi.side;
            const u8 flags = f == 2 || f == 3 ? (u8)(bi.flags & ~FBlockUV) : bi.sideFlags;
            // Flächenebene und Ausdehnung in U/V
            glm::vec3 base = a;
            if (d.x > 0) base.x = b2.x; if (d.y > 0) base.y = b2.y; if (d.z > 0) base.z = b2.z;
            const glm::vec3 ext = b2 - a;
            const glm::vec3 eu = U * glm::dot(U, ext), ev = Vv * glm::dot(Vv, ext);
            const glm::vec3 p0 = o + base * glm::vec3(std::abs(d.x), std::abs(d.y), std::abs(d.z))
                                   + a * (glm::vec3(1.f) - glm::vec3(std::abs(d.x), std::abs(d.y), std::abs(d.z)));
            const glm::vec3 cs[4] = { p0, p0 + eu, p0 + eu + ev, p0 + ev };
            const u32 i0 = (u32)out.v.size();
            for (const glm::vec3& c : cs) {
                const glm::vec3 pw = c * fS;
                BlockVertex v;
                v.x = pw.x; v.y = pw.y; v.z = pw.z;
                v.tint = packTint(glm::vec3(1.f), 1.f);
                v.layer = layer; v.face = (u8)f; v.flags = flags; v.edgeSize = sizeBits;
                out.v.push_back(v);
                mn = glm::min(mn, pw); mx = glm::max(mx, pw);
            }
            const bool ccw = glm::dot(glm::cross(U, Vv), glm::vec3(d)) > 0.f;
            u32 t[6] = { 0, 1, 2, 0, 2, 3 };
            if (!ccw) { std::swap(t[1], t[2]); std::swap(t[4], t[5]); }
            for (u32 k : t) out.idx.push_back(i0 + k);
        }
    };
    auto emitShape = [&](i32 lx, i32 y, i32 lz, u8 b) {
        const u8 shape = kBlocks[b].shape;
        auto joins = [&](i32 dx, i32 dz) { const u8 n = V.get(lx + dx, y, lz + dz); return n == BFence || isOpaque(n); };
        if (shape == SFence) {
            emitBox(lx, y, lz, { 0.38f, 0.f, 0.38f }, { 0.62f, 1.0f, 0.62f }, b);   // Pfosten
            for (const f32 ry : { 0.32f, 0.70f }) {                               // zwei Latten zu Nachbarn
                if (joins(-1, 0)) emitBox(lx, y, lz, { 0.f, ry, 0.44f }, { 0.38f, ry + 0.14f, 0.56f }, b);
                if (joins( 1, 0)) emitBox(lx, y, lz, { 0.62f, ry, 0.44f }, { 1.f, ry + 0.14f, 0.56f }, b);
                if (joins(0, -1)) emitBox(lx, y, lz, { 0.44f, ry, 0.f }, { 0.56f, ry + 0.14f, 0.38f }, b);
                if (joins(0,  1)) emitBox(lx, y, lz, { 0.44f, ry, 0.62f }, { 0.56f, ry + 0.14f, 1.f }, b);
            }
        } else if (shape == SRail) {
            // Gleis: flache Platte mit der Schienen-Kachel (Schwellen und Schienen im Bild, Rest durchsichtig)
            emitBox(lx, y, lz, { 0.f, 0.f, 0.f }, { 1.f, 0.05f, 1.f }, b);
        } else if (shape >= SRampPX && shape <= SRampNZ) {
            // Rampe: schräge Oberseite, volle Wand an der hohen Seite, Dreiecke an den Flanken
            const BlockInfo& bi = kBlocks[b];
            const glm::vec3 o((f32)(bx0 + lx), (f32)y, (f32)(bz0 + lz));
            auto h = [&](f32 fx, f32 fz) { return solidHeightAt(b, fx, fz); };
            auto poly = [&](std::initializer_list<glm::vec3> pts, u8 f, u8 layer, u8 flags) {
                std::vector<glm::vec3> q(pts);
                if (q.size() == 3) q.push_back(q[2]);
                const u32 i0 = (u32)out.v.size();
                for (const glm::vec3& c : q) {
                    const glm::vec3 pw = (o + c) * fS;
                    BlockVertex v;
                    v.x = pw.x; v.y = pw.y; v.z = pw.z;
                    v.tint = packTint(glm::vec3(1.f), 1.f);
                    v.layer = layer; v.face = f; v.flags = flags; v.edgeSize = sizeBits;
                    out.v.push_back(v);
                    mn = glm::min(mn, pw); mx = glm::max(mx, pw);
                }
                // Umlaufsinn nach der gewünschten Normalen
                const glm::vec3 nn = glm::cross(q[1] - q[0], q[2] - q[0]);
                const glm::vec3 want = glm::vec3(kDir[f]);
                u32 t[6] = { 0, 1, 2, 0, 2, 3 };
                if (glm::dot(nn, want) < 0.f) { std::swap(t[1], t[2]); std::swap(t[4], t[5]); }
                for (u32 k : t) out.idx.push_back(i0 + k);
            };
            const u8 sf = bi.sideFlags, tf = (u8)(bi.flags & ~FBlockUV);
            // Oberseite
            poly({ { 0.f, h(0.f, 0.f), 0.f }, { 1.f, h(1.f, 0.f), 0.f }, { 1.f, h(1.f, 1.f), 1.f }, { 0.f, h(0.f, 1.f), 1.f } }, 2, bi.top, bi.flags);
            poly({ { 0.f, 0.f, 0.f }, { 1.f, 0.f, 0.f }, { 1.f, 0.f, 1.f }, { 0.f, 0.f, 1.f } }, 3, bi.bottom, tf);
            // Seiten: je Seite Viereck bis zur Oberfläche (Höhe 0 an einer Kante → Dreieck)
            poly({ { 1.f, 0.f, 0.f }, { 1.f, 0.f, 1.f }, { 1.f, h(1.f, 1.f), 1.f }, { 1.f, h(1.f, 0.f), 0.f } }, 0, bi.side, sf);
            poly({ { 0.f, 0.f, 0.f }, { 0.f, 0.f, 1.f }, { 0.f, h(0.f, 1.f), 1.f }, { 0.f, h(0.f, 0.f), 0.f } }, 1, bi.side, sf);
            poly({ { 0.f, 0.f, 1.f }, { 1.f, 0.f, 1.f }, { 1.f, h(1.f, 1.f), 1.f }, { 0.f, h(0.f, 1.f), 1.f } }, 4, bi.side, sf);
            poly({ { 0.f, 0.f, 0.f }, { 1.f, 0.f, 0.f }, { 1.f, h(1.f, 0.f), 0.f }, { 0.f, h(0.f, 0.f), 0.f } }, 5, bi.side, sf);
        } else if (shape == SSlab) {
            emitBox(lx, y, lz, { 0.f, 0.f, 0.f }, { 1.f, 0.5f, 1.f }, b);   // Halbblock
        } else if (shape == SPanel) {
            // Zaunfeld: dünne Platte in Richtung der Nachbarn (Zaun oder Wand)
            auto fenceAt = [&](i32 dx, i32 dz) { const u8 n = V.get(lx + dx, y, lz + dz); return kBlocks[n].shape == SPanel || kBlocks[n].shape == SFence || isOpaque(n); };
            const bool alongZ = (fenceAt(0, -1) || fenceAt(0, 1)) && !(fenceAt(-1, 0) || fenceAt(1, 0));
            if (alongZ) emitBox(lx, y, lz, { 0.46f, 0.f, 0.f }, { 0.54f, 1.f, 1.f }, b);
            else        emitBox(lx, y, lz, { 0.f, 0.f, 0.46f }, { 1.f, 1.f, 0.54f }, b);
        } else if (shape == SPlant) {   // Blume: zwei gekreuzte dünne Tafeln
            emitBox(lx, y, lz, { 0.f, 0.f, 0.49f }, { 1.f, 0.9f, 0.51f }, b);
            emitBox(lx, y, lz, { 0.49f, 0.f, 0.f }, { 0.51f, 0.9f, 1.f }, b);
        } else if (shape == SSignX) {
            emitBox(lx, y, lz, { 0.f, 0.f, 0.48f }, { 1.f, 1.f, 0.52f }, b);
        } else if (shape == SSignZ) {
            emitBox(lx, y, lz, { 0.48f, 0.f, 0.f }, { 0.52f, 1.f, 1.f }, b);
        } else if (shape == SDoor) {
            // Platte in der Wandebene (Wand links/rechts entlang x → Tür quer in x)
            const bool alongX = isOpaque(V.get(lx - 1, y, lz)) || isOpaque(V.get(lx + 1, y, lz));
            if (alongX) emitBox(lx, y, lz, { 0.f, 0.f, 0.42f }, { 1.f, 1.f, 0.58f }, b);
            else        emitBox(lx, y, lz, { 0.42f, 0.f, 0.f }, { 0.58f, 1.f, 1.f }, b);
        }
    };

    for (i32 lz = 0; lz < C; ++lz)
        for (i32 lx = 0; lx < C; ++lx) {
            const Col& col = cols[(size_t)(lz + 1) * CP + (lx + 1)];
            for (i32 y = ymin; y <= ymax; ++y) {
                const u8 b = V.get(lx, y, lz);
                if (b == BAir) continue;
                if (b < BCount && kBlocks[b].shape != SCube) { emitShape(lx, y, lz, b); continue; }
                if (b == BWater) {
                    // Wasseroberfläche: je Ecke die Tiefe (Mittel der vier Säulen) → weiches Ufer mit Schaum
                    if (V.get(lx, y + 1, lz) == BAir) {
                        auto colDepth = [&](i32 x, i32 z) {
                            const Col& cc = cols[(size_t)(z + 1) * CP + (x + 1)];
                            return cc.wtop > cc.top + 1 ? std::max(cc.wlv - (f32)(cc.top + 1) * fS, 0.05f) : 0.f;
                        };
                        const u32 i0 = (u32)out.wv.size();
                        const f32 wy = col.wlv;   // Spiegel (fein: 10 % unter der Blockoberkante)
                        for (i32 k = 0; k < 4; ++k) {
                            const i32 cx = (k == 1 || k == 2) ? 1 : 0, cz = (k >= 2) ? 1 : 0;
                            // Tiefe an der Ecke: Mittel der Wassersäulen; grenzt Land an, schmaler Uferschaum
                            f32 dsum = 0.f; int nw = 0; bool land = false;
                            for (i32 q = 0; q < 4; ++q) {
                                const i32 sx = std::clamp(lx + cx - 1 + (q & 1), -1, C), sz = std::clamp(lz + cz - 1 + (q >> 1), -1, C);
                                const f32 dq = colDepth(sx, sz);
                                if (dq > 0.f) { dsum += dq; ++nw; } else land = true;
                            }
                            dsum = land ? 0.25f * 4.f : (nw ? dsum / (f32)nw * 4.f : 0.f);
                            WaterVertex wv{};
                            wv.x = (f32)(bx0 + lx + cx) * fS; wv.y = wy; wv.z = (f32)(bz0 + lz + cz) * fS;
                            wv.depth = dsum * 0.25f; wv.pad = 0.f; wv.fx = 0.f; wv.fz = 0.f;
                            out.wv.push_back(wv);
                            mn = glm::min(mn, glm::vec3(wv.x, wv.y, wv.z)); mx = glm::max(mx, glm::vec3(wv.x, wv.y, wv.z));
                        }
                        for (u32 k : { 0u, 1u, 2u, 0u, 2u, 3u }) out.widx.push_back(i0 + k);
                    }
                    continue;
                }
                for (i32 f = 0; f < 6; ++f) {
                    const glm::ivec3 n = glm::ivec3(lx, y, lz) + kDir[f];
                    // Laub ist an den Rändern durchbrochen: Flächen dahinter (Boden, Nachbarblöcke) zeichnen,
                    // nur Laub an Laub verdeckt sich gegenseitig
                    const u8 nb = V.get(n.x, n.y, n.z);
                    const bool behindLeaf = L <= 1 && isLeaf(nb) && !isLeaf(b);
                    if (solid(n.x, n.y, n.z) && !behindLeaf) {
                        // Schürze am Rand: verdeckt Lücken zu gröberen/feineren Nachbarstücken
                        const bool border = (f == 0 && lx == C - 1) || (f == 1 && lx == 0) || (f == 4 && lz == C - 1) || (f == 5 && lz == 0);
                        if (border) {
                            // Tiefe nach der Steilheit: am Hang klaffen die Stufen weiter auseinander
                            const i32 nx = std::clamp(n.x, -1, C), nz = std::clamp(n.z, -1, C);
                            const i32 dh = std::abs(col.top - cols[(size_t)(nz + 1) * CP + (nx + 1)].top);
                            const i32 depth = 4 + dh * 2;
                            if (y <= col.top && y > col.top - depth && y >= ymin) emit(out.v, out.idx, lx, y, lz, f, b, false, true, 0.f);
                        }
                        continue;
                    }
                    if (f == 3 && y == ymin) continue;
                    emit(out.v, out.idx, lx, y, lz, f, b, false, false, 0.f);
                }
            }
        }
    // ── Straßen und Gleise als freie 3D-Fläche über den Blöcken (keine Treppenkanten) ──
    // Fahrbahn/Schotterbett folgt dem geglätteten Höhenprofil der Linie; links und rechts eine schräge
    // Böschung bis zum Gelände. Die Blöcke darunter liegen höchstens auf Fahrbahnhöhe (siehe oben).
    if (L <= 4 && (!railSegs.empty() || !roadSegs.empty())) {
        const f32 fSz = (f32)S;   // Blockgröße dieser Stufe (Meter)
        glm::vec3 tintNow(1.f);   // Biomfarbe für die nächste Fläche (Gras an der Böschung)
        u8 flagsNow = 0;          // Zusatz (Schlagloch: ganzes Bild je Block, Alpha ausgeschnitten)
        auto vtx = [&](const glm::vec3& pw, u8 layer, u8 f) {
            BlockVertex v;
            v.x = pw.x; v.y = pw.y; v.z = pw.z;
            v.tint = packTint(tintNow, 1.f);
            v.layer = layer; v.face = f; v.flags = flagsNow; v.edgeSize = sizeBits;
            out.v.push_back(v);
            mn = glm::min(mn, pw); mx = glm::max(mx, pw);
        };
        // Viereck a-b-c-e (beliebig im Raum), Fläche nach der Normalen eingeordnet
        auto quad = [&](glm::vec3 qa, glm::vec3 qb, glm::vec3 qc, glm::vec3 qe, u8 layer, bool up) {
            glm::vec3 nn = glm::cross(qb - qa, qe - qa);
            if (glm::length(nn) < 1e-6f) return;
            nn = glm::normalize(nn);
            if (up && nn.y < 0.f) { std::swap(qb, qe); nn = -nn; }
            u8 f;
            if (up || std::abs(nn.y) > 0.5f) f = nn.y > 0.f ? 2 : 3;
            else if (std::abs(nn.x) >= std::abs(nn.z)) f = nn.x > 0.f ? 0 : 1;
            else f = nn.z > 0.f ? 4 : 5;
            const u32 i0 = (u32)out.v.size();
            vtx(qa, layer, f); vtx(qb, layer, f); vtx(qc, layer, f); vtx(qe, layer, f);
            // Umlaufsinn passend zur Normalen (wie die Blockflächen)
            const glm::vec3 want = glm::vec3(kDir[f]);
            const bool ccw = glm::dot(glm::cross(qb - qa, qe - qa), want) > 0.f;
            u32 t[6] = { 0, 1, 2, 0, 2, 3 };
            if (!ccw) { std::swap(t[1], t[2]); std::swap(t[4], t[5]); }
            for (u32 k : t) out.idx.push_back(i0 + k);
        };
        // gedrehter Quader (Schwellen, Schienen, Leitplanken), Unterseite ausgelassen; Neigung entlang d
        auto box = [&](glm::vec2 c, glm::vec2 d, f32 hl, f32 hw, f32 yA, f32 yB, f32 h0, f32 h1, u8 layer) {
            const glm::vec2 n(-d.y, d.x);
            const glm::vec2 q[4] = { c - d * hl - n * hw, c + d * hl - n * hw, c + d * hl + n * hw, c - d * hl + n * hw };
            const f32 yb[4] = { yA, yB, yB, yA };
            glm::vec3 lo[4], hi[4];
            for (int i = 0; i < 4; ++i) { lo[i] = { q[i].x, yb[i] + h0, q[i].y }; hi[i] = { q[i].x, yb[i] + h1, q[i].y }; }
            quad(hi[0], hi[1], hi[2], hi[3], layer, true);
            for (int i = 0; i < 4; ++i) { const int j = (i + 1) % 4; quad(lo[i], lo[j], hi[j], hi[i], layer, false); }
        };
        // Oberkante der Blöcke an einer Stelle (Gelände neben der Fahrbahn)
        auto groundAt = [&](glm::vec2 p) {
            const i32 lx = std::clamp((i32)std::floor(p.x / fSz) - bx0, -1, C), lz = std::clamp((i32)std::floor(p.y / fSz) - bz0, -1, C);
            const Col& c = cols[(size_t)(lz + 1) * CP + (lx + 1)];
            return (f32)(c.top + 1) * fSz;
        };
        auto owns = [&](glm::vec2 p) {
            const i32 lx = (i32)std::floor(p.x / fSz) - bx0, lz = (i32)std::floor(p.y / fSz) - bz0;
            return lx >= 0 && lx < C && lz >= 0 && lz < C;
        };
        auto deckAt = [&](glm::vec2 p) {
            const i32 lx = std::clamp((i32)std::floor(p.x / fSz) - bx0, -1, C), lz = std::clamp((i32)std::floor(p.y / fSz) - bz0, -1, C);
            return cols[(size_t)(lz + 1) * CP + (lx + 1)].deck != INT_MIN;
        };
        // Raster (1 m) um das Stück: welche Straßen/Gleise wo liegen (schnelle Abfragen statt Schleifen über alle Linien)
        constexpr i32 kM = 16;
        const i32 GN = C * S + 2 * kM;
        const i32 gx0 = bx0 * S - kM, gz0 = bz0 * S - kM;   // Raster in Metern
        struct Cell { glm::vec2 dir[2]; u8 nDir = 0, nearN = 0; glm::vec2 near[2]; bool rail = false; };
        std::vector<Cell> grid((size_t)GN * GN);
        auto cellAt = [&](glm::vec2 q) -> const Cell* {
            const i32 gx = (i32)std::floor(q.x) - gx0, gz = (i32)std::floor(q.y) - gz0;
            if (gx < 0 || gz < 0 || gx >= GN || gz >= GN) return nullptr;
            return &grid[(size_t)gz * GN + gx];
        };
        auto stamp = [&](const RoadSeg& o, bool rail) {
            const glm::vec2 ob = o.b - o.a;
            const f32 l2 = glm::dot(ob, ob);
            if (l2 < 1e-6f) return;
            const glm::vec2 od = ob / std::sqrt(l2);
            const f32 ohw = roadHalfWidth(o.type);
            const f32 R = ohw + 1.5f;
            const i32 x0 = std::max(0, (i32)std::floor(std::min(o.a.x, o.b.x) - R) - gx0);
            const i32 x1 = std::min(GN - 1, (i32)std::floor(std::max(o.a.x, o.b.x) + R) - gx0);
            const i32 z0 = std::max(0, (i32)std::floor(std::min(o.a.y, o.b.y) - R) - gz0);
            const i32 z1 = std::min(GN - 1, (i32)std::floor(std::max(o.a.y, o.b.y) + R) - gz0);
            for (i32 gz = z0; gz <= z1; ++gz)
                for (i32 gx = x0; gx <= x1; ++gx) {
                    const glm::vec2 q((f32)(gx + gx0) + 0.5f, (f32)(gz + gz0) + 0.5f);
                    const f32 t = std::clamp(glm::dot(q - o.a, ob) / l2, 0.f, 1.f);
                    const f32 dist = glm::length(q - (o.a + ob * t));
                    Cell& c = grid[(size_t)gz * GN + gx];
                    if (rail) { if (dist < ohw + 0.2f) c.rail = true; continue; }
                    auto add = [](glm::vec2* arr, u8& n, glm::vec2 v) {
                        for (u8 i = 0; i < n; ++i) if (std::abs(glm::dot(arr[i], v)) > 0.97f) return;
                        if (n < 2) arr[n++] = v;
                    };
                    if (dist < ohw + 0.3f) add(c.dir, c.nDir, od);
                    if (dist < ohw + 1.5f) add(c.near, c.nearN, od);
                }
        };
        for (const RoadSeg& o : roadSegs) stamp(o, false);
        for (const RoadSeg& o : railSegs) stamp(o, true);
        auto crossingAt = [&](glm::vec2 p, glm::vec2 d) {
            const Cell* c = cellAt(p);
            if (!c) return false;
            for (u8 i = 0; i < c->nearN; ++i) if (std::abs(glm::dot(c->near[i], d)) < 0.85f) return true;
            return false;
        };
        constexpr f32 kLift = 0.04f;   // Fläche knapp über der Profilhöhe (Blöcke darunter höchstens auf floor(h))
        // Fahrbahn bzw. Schotterbett eines Stücks: Oberfläche + Böschungen, Stücke von ~1 m
        f32 dBA = 0.f, dBB = 0.f;   // Querneigung des aktuellen Stücks (für Markierungen, Schienen …)
        auto surface = [&](const RoadSeg& r, f32 hw, u8 topLayer, u8 sideLayer, f32 extra,
                           const std::function<void(glm::vec2 m, glm::vec2 d, f32 ta, f32 tb, f32 ha, f32 hb)>& detail) {
            const glm::vec2 ab = r.b - r.a;
            const f32 len = glm::length(ab);
            if (len < 0.01f) return;
            const glm::vec2 d = ab / len, nrm(-d.y, d.x);
            const f32 bmax = isRail(r.type) ? 0.f : std::min(0.05f, 0.3f / std::max(hw, 0.1f));   // Rand höchstens 0,3 m tiefer/höher; Gleise eben (Weichen, Gleisfelder)
            const i32 n = std::max(1, (i32)std::ceil(len / std::max(1.f, fSz * 0.5f)));   // fern: längere Stücke
            for (i32 k = 0; k < n; ++k) {
                const f32 ta = len * (f32)k / (f32)n, tb = len * (f32)(k + 1) / (f32)n;
                const glm::vec2 m = r.a + d * ((ta + tb) * 0.5f);
                if (!owns(m)) continue;
                const f32 ha = r.ha + (r.hb - r.ha) * (ta / len) + kLift, hb = r.ha + (r.hb - r.ha) * (tb / len) + kLift;
                const f32 bA = std::clamp(r.ba + (r.bb - r.ba) * (ta / len), -bmax, bmax);
                const f32 bB = std::clamp(r.ba + (r.bb - r.ba) * (tb / len), -bmax, bmax);
                dBA = bA; dBB = bB;
                // etwas länger, damit sich die Stücke in Kurven überlappen (keine Spalte außen)
                const f32 ov = 0.1f + hw * 0.03f;   // Überlappung: deckt den Keil außen in Kurven
                const glm::vec2 pa = r.a + d * (ta - (k == 0 ? ov : 0.f)), pb = r.a + d * (tb + (k == n - 1 ? ov : 0.f));
                // Gleis über eine Straße auf gleicher Höhe (Bahnübergang): Gummiplatten statt Schotter, keine Böschung
                bool levelX = false;
                if (isRail(r.type)) {
                    const Cell* cc = cellAt(m);
                    if (cc && cc->nDir > 0)
                        for (const RoadSeg& o : roadSegs) {
                            const glm::vec2 ob = o.b - o.a;
                            const f32 l2 = glm::dot(ob, ob);
                            if (l2 < 1e-6f) continue;
                            const f32 tt = std::clamp(glm::dot(m - o.a, ob) / l2, 0.f, 1.f);
                            if (glm::length(m - (o.a + ob * tt)) > roadHalfWidth(o.type) + 0.2f) continue;
                            if (std::abs(o.ha + (o.hb - o.ha) * tt + kLift - (ha + hb) * 0.5f) < 1.0f) { levelX = true; break; }
                        }
                }
                {
                    const f32 lift = levelX ? 0.012f : 0.f;
                    quad({ pa.x - nrm.x * hw, ha + bA * hw + lift, pa.y - nrm.y * hw }, { pb.x - nrm.x * hw, hb + bB * hw + lift, pb.y - nrm.y * hw },
                         { pb.x + nrm.x * hw, hb - bB * hw + lift, pb.y + nrm.y * hw }, { pa.x + nrm.x * hw, ha - bA * hw + lift, pa.y + nrm.y * hw },
                         levelX ? (u8)TCrossingRubber : topLayer, true);
                }
                if (levelX) { if (detail) detail(m, d, ta, tb, ha - kLift, hb - kLift); continue; }
                // Böschung links/rechts: schmales Bankett (Belag der Seite), dann schräg zum Gelände
                // (Gras in der Farbe der Gegend) – so verschwimmt der Rand; auf Brücken eine kurze Kante
                const bool bridge = deckAt(m);
                auto tunAt = [&](glm::vec2 q) {
                    const i32 lx = std::clamp((i32)std::floor(q.x / fSz) - bx0, -1, C), lz = std::clamp((i32)std::floor(q.y / fSz) - bz0, -1, C);
                    const Col& c = cols[(size_t)(lz + 1) * CP + (lx + 1)];
                    return c.tunHi >= c.tunLo;
                };
                const bool tunnel = tunAt(m);
                if (tunnel != tunAt(m - d * 1.0f)) {
                    // Tunnelportal: gemauerter Rahmen quer zur Strecke (zwei Pfeiler, Sturz, Stirnwand darüber)
                    const glm::vec2 pc = tunnel ? pa : pb;
                    const f32 yb = tunnel ? ha : hb;
                    const f32 w = hw + 0.6f;
                    for (const f32 sd : { -1.f, 1.f })
                        box(pc + nrm * (sd * (w + 0.5f)), d, 0.5f, 0.6f, yb - 1.f, yb - 1.f, 0.f, 7.2f, TStonebrickGrey);
                    box(pc, d, 0.5f, w + 1.1f, yb, yb, 6.0f, 7.8f, TStonebrickGrey);
                }
                // liegt die Stelle auf einer anderen (querenden) Fahrbahn? Dann dort keine Böschung/kein Bankett
                auto onOther = [&](glm::vec2 q) {   // liegt q auf einer anderen (querenden) Fahrbahn?
                    const Cell* c = cellAt(q);
                    if (!c) return false;
                    for (u8 i = 0; i < c->nDir; ++i) if (std::abs(glm::dot(c->dir[i], d)) <= 0.9f) return true;
                    return false;
                };
                auto onRail = [&](glm::vec2 q) {   // Gleisfeld: Bett eines anderen Gleises
                    if (!isRail(r.type)) return false;
                    const Cell* c = cellAt(q);
                    return c && c->rail;
                };
                for (const f32 side : { -1.f, 1.f }) {
                    if (tunnel) break;   // im Berg: keine Böschung
                    if (!bridge && onOther(m + nrm * ((hw + 0.3f) * side))) continue;
                    if (!bridge && isRail(r.type)) {
                        // Gleisfeld: liegt in bis zu 25 m ein Nachbargleis, eben bis zur Mitte dazwischen (keine Rinne,
                        // keine Böschung hinunter und wieder hinauf); nah: Schotter, weiter: Gras
                        f32 gap = -1.f;
                        for (f32 t = hw + 1.2f; t <= 25.f; t += 0.75f)
                            if (onRail(m + nrm * (t * side))) { gap = t; break; }
                        if (gap > 0.f) {
                            {   // genauer Abstand zur Mitte des Nachbargleises (gleichmäßig, keine Sägezähne)
                                f32 best2 = 1e9f;
                                for (const RoadSeg& o : railSegs) {
                                    const glm::vec2 ob = o.b - o.a;
                                    const f32 l2 = glm::dot(ob, ob);
                                    if (l2 < 1e-6f) continue;
                                    const f32 tt = std::clamp(glm::dot(m - o.a, ob) / l2, 0.f, 1.f);
                                    const glm::vec2 qq = o.a + ob * tt;
                                    const f32 dd = glm::dot(qq - m, nrm * side);
                                    if (dd < 1.0f || glm::length(qq - m) > 26.f) continue;   // eigenes Gleis / andere Seite
                                    best2 = std::min(best2, dd);
                                }
                                if (best2 < 1e8f) gap = best2 - roadHalfWidth(r.type);
                            }
                            const f32 half = hw + (gap - hw) * 0.5f + 0.05f;
                            const glm::vec2 ea = pa + nrm * (hw * side), eb = pb + nrm * (hw * side);
                            const glm::vec2 fa = pa + nrm * (half * side), fb = pb + nrm * (half * side);
                            const f32 eha = ha - bA * hw * side - 0.01f, ehb = hb - bB * hw * side - 0.01f;
                            // Höhe des Nachbargleises: in der Mitte treffen sich beide Flächen auf halber Höhe (keine Kante)
                            auto railH = [&](glm::vec2 q, f32 fallback) {
                                f32 bd2 = 1e9f, hh = fallback;
                                for (const RoadSeg& o : railSegs) {
                                    const glm::vec2 ob = o.b - o.a;
                                    const f32 l2 = glm::dot(ob, ob);
                                    if (l2 < 1e-6f) continue;
                                    const f32 tt = std::clamp(glm::dot(q - o.a, ob) / l2, 0.f, 1.f);
                                    const f32 dd = glm::length(q - (o.a + ob * tt));
                                    if (dd < bd2) { bd2 = dd; hh = o.ha + (o.hb - o.ha) * tt + kLift - 0.01f; }
                                }
                                return hh;
                            };
                            const f32 nA = railH(pa + nrm * ((gap + 0.5f) * side), eha), nB = railH(pb + nrm * ((gap + 0.5f) * side), ehb);
                            const f32 mA = (eha + nA) * 0.5f, mB = (ehb + nB) * 0.5f;
                            (void)ea; (void)eb;   // der Boden zwischen den Gleisen kommt als durchgehende Fläche je Block (unten)
                            // Bahnsteig zwischen zwei Gleisen (Bahnhof): Kante aus Stein, oben Pflaster – je Gleis die eigene Hälfte
                            const f32 room = gap - hw;   // Platz zwischen den Schotterbetten
                            if (room >= 4.5f && room <= 12.f) {
                                const f32 e0 = hw + 0.7f;               // Bahnsteigkante (0,7 m neben dem Bett)
                                const f32 ph = 0.76f;                    // Höhe über Schienenoberkante (wie in echt)
                                const glm::vec2 sa = pa + nrm * (e0 * side), sb = pb + nrm * (e0 * side);
                                const f32 ya = mA + ph, yb = mB + ph;
                                quad({ sa.x, ya, sa.y }, { sb.x, yb, sb.y }, { fb.x, yb, fb.y }, { fa.x, ya, fa.y }, TFlagstone, true);
                                quad({ sa.x, eha - 0.05f, sa.y }, { sb.x, ehb - 0.05f, sb.y }, { sb.x, yb, sb.y }, { sa.x, ya, sa.y }, TStonebrickGrey, false);
                            }
                            continue;
                        }
                    }
                    const f32 eha = ha - bA * hw * side, ehb = hb - bB * hw * side;
                    const glm::vec2 ea = pa + nrm * (hw * side), eb = pb + nrm * (hw * side);
                    if (bridge) {   // Brückenkante: Stein aus dem Brückenbau-Tileset
                        quad({ ea.x, eha, ea.y }, { eb.x, ehb, eb.y }, { eb.x, ehb - 0.6f, eb.y }, { ea.x, eha - 0.6f, ea.y }, (u8)TBridgeStone, false);
                        continue;
                    }
                    {   // dort liegt schon eine andere Fahrbahn (zweite Richtungsfahrbahn, Nachbarstraße): kein Bankett darauf
                        const Cell* oc = cellAt(m + nrm * ((hw + 0.45f) * side));
                        if (oc && oc->nDir > 0) continue;
                    }
                    const f32 bk = 0.45f;   // Bankett
                    const glm::vec2 ka = pa + nrm * ((hw + bk) * side), kb = pb + nrm * ((hw + bk) * side);
                    quad({ ea.x, eha, ea.y }, { eb.x, ehb, eb.y }, { kb.x, ehb - 0.04f, kb.y }, { ka.x, eha - 0.04f, ka.y }, sideLayer, true);
                    // die Schräge zum Gelände legt der Durchgang je Block an (unten)
                }
                if (detail) detail(m, d, ta, tb, ha - kLift, hb - kLift);
            }
        };
        // ── Gleisfeld: zwischen parallelen Gleisen ein lückenloser Boden je Block, Höhe wie in der Physik
        // (zwischen den beiden nächsten Gleisen linear) – keine Löcher, keine Stufen ──
        std::vector<u8> yardCell((size_t)C * C, 0);   // Zellen mit Gleisboden (dort keine Schräge)
        if (!railSegs.empty()) {
            auto yardH = [&](glm::vec2 q, f32& h, f32& gapW) {
                f32 dl = 1e9f, dr = 1e9f, hl = 0.f, hr = 0.f; glm::vec2 dirL(0.f);
                for (const RoadSeg& r : railSegs) {
                    const glm::vec2 ab = r.b - r.a;
                    const f32 l2 = glm::dot(ab, ab);
                    if (l2 < 1e-6f) continue;
                    const f32 t = std::clamp(glm::dot(q - r.a, ab) / l2, 0.f, 1.f);
                    const glm::vec2 qq = r.a + ab * t;
                    const f32 dd = glm::length(q - qq) - roadHalfWidth(r.type);
                    const f32 hh = r.ha + (r.hb - r.ha) * t + 0.03f;
                    if (dd < dl) { if (glm::dot(qq - q, dirL) < 0.f) { dr = dl; hr = hl; } dl = dd; hl = hh; dirL = qq - q; }
                    else if (dd < dr && glm::dot(qq - q, dirL) < 0.f) { dr = dd; hr = hh; }
                }
                if (dl > 1e8f) return false;
                gapW = dl + dr;
                if (dl <= 0.f || dr > 1e8f || dl + dr > 25.f || std::abs(hl - hr) > 0.6f) { h = hl - 0.01f; return true; }
                h = hl + (hr - hl) * (dl / std::max(dl + dr, 0.01f)) - 0.01f;
                return true;
            };
            for (i32 lz = 0; lz < C; ++lz)
                for (i32 lx = 0; lx < C; ++lx) {
                    const Col& c = cols[(size_t)(lz + 1) * CP + (lx + 1)];
                    if (c.paved != 2 || c.deck != INT_MIN || c.tunHi >= c.tunLo) continue;
                    const f32 x0 = (f32)(bx0 + lx) * fSz, z0 = (f32)(bz0 + lz) * fSz;
                    if (!c.between) {   // Zelle am Gleisbett: nur, wenn auf der anderen Seite ein Nachbargleis liegt
                        f32 hc, gc;
                        if (!yardH({ x0 + fSz * 0.5f, z0 + fSz * 0.5f }, hc, gc) || gc > 25.f) continue;
                        bool two = false;
                        { f32 dl = 1e9f; int cnt = 0;
                          for (const RoadSeg& r : railSegs) {
                              const glm::vec2 ab = r.b - r.a; const f32 l2 = glm::dot(ab, ab); if (l2 < 1e-6f) continue;
                              const glm::vec2 q(x0 + fSz * 0.5f, z0 + fSz * 0.5f);
                              const f32 t = std::clamp(glm::dot(q - r.a, ab) / l2, 0.f, 1.f);
                              const f32 dd = glm::length(q - (r.a + ab * t)) - roadHalfWidth(r.type);
                              if (dd < 12.f) ++cnt; dl = std::min(dl, dd); }
                          two = cnt >= 2; (void)dl; }
                        if (!two) continue;
                    }
                    yardCell[(size_t)lz * C + lx] = 1;
                    const glm::vec2 cor[4] = { { x0, z0 }, { x0 + fSz, z0 }, { x0 + fSz, z0 + fSz }, { x0, z0 + fSz } };
                    glm::vec3 v[4]; f32 gw = 0.f; bool ok = true;
                    for (int k = 0; k < 4 && ok; ++k) { f32 h, g; ok = yardH(cor[k], h, g); v[k] = { cor[k].x, h + kLift - 0.035f, cor[k].y }; gw = std::max(gw, g); }
                    if (!ok) continue;
                    // eng (Gleisfeld): Schotter; weit auseinander: Gras in der Farbe der Gegend
                    const bool wide = gw > 9.f;
                    tintNow = wide ? (c.tint) : glm::vec3(1.f);
                    quad(v[0], v[1], v[2], v[3], wide ? kBlocks[BGrass].top : (u8)TGravelDirt, true);
                    tintNow = glm::vec3(1.f);
                }
        }
        // ── Angleichungsstreifen neben Fahrbahn und Gleis (Eckhöhen aus der Säulenberechnung, siehe oben) ──
        // Teil der Zelle außerhalb des Banketts als schräge Fläche; Textur: Oberseite des angrenzenden Blocks, sonst Schotter
        {
            constexpr f32 bkW = 0.45f;
            for (i32 lz = 0; lz < C; ++lz)
                for (i32 lx = 0; lx < C; ++lx) {
                    const Col& c = cols[(size_t)(lz + 1) * CP + (lx + 1)];
                    if (!c.skirt || yardCell[(size_t)lz * C + lx]) continue;
                    const RoadSeg& r = c.skSeg;
                    const f32 x0 = (f32)(bx0 + lx) * fSz, z0 = (f32)(bz0 + lz) * fSz;
                    const glm::vec2 cc(x0 + fSz * 0.5f, z0 + fSz * 0.5f);
                    const glm::vec2 ab = r.b - r.a;
                    const f32 len = glm::length(ab);
                    if (len < 0.01f) continue;
                    const glm::vec2 dd = ab / len, nn(-dd.y, dd.x);
                    const f32 hw = roadHalfWidth(r.type);
                    const f32 bmax = isRail(r.type) ? 0.f : std::min(0.05f, 0.3f / std::max(hw, 0.1f));
                    const f32 side = glm::dot(cc - r.a, nn) >= 0.f ? 1.f : -1.f;
                    auto edgeH = [&](glm::vec2 q) {
                        const f32 t = std::clamp(glm::dot(q - r.a, ab) / (len * len), 0.f, 1.f);
                        const f32 bb = std::clamp(r.ba + (r.bb - r.ba) * t, -bmax, bmax);
                        return r.ha + (r.hb - r.ha) * t + kLift - bb * hw * side - 0.04f;
                    };
                    const f32 lim = hw + bkW;
                    const glm::vec2 cor[4] = { { x0, z0 }, { x0 + fSz, z0 }, { x0 + fSz, z0 + fSz }, { x0, z0 + fSz } };
                    glm::vec3 poly[8]; int np = 0;
                    for (int k = 0; k < 4; ++k) {
                        const glm::vec2 a = cor[k], b = cor[(k + 1) & 3];
                        const f32 fa = glm::dot(a - r.a, nn) * side - lim, fb = glm::dot(b - r.a, nn) * side - lim;
                        if (fa >= 0.f) poly[np++] = { a.x, c.skH[k] + (kLift - 0.04f) * (fa < 0.02f ? 1.f : 0.f), a.y };
                        if ((fa >= 0.f) != (fb >= 0.f)) {
                            const glm::vec2 q = a + (b - a) * (fa / (fa - fb));
                            poly[np++] = { q.x, edgeH(q), q.y };
                        }
                    }
                    if (np < 3) continue;
                    tintNow = c.skTint;
                    const u8 gl = kBlocks[c.skLook < BCount ? c.skLook : BGravelPath].top;
                    for (int k = 1; k + 1 < np; ++k) quad(poly[0], poly[k], poly[k + 1], poly[k + 1], gl, true);
                    tintNow = glm::vec3(1.f);
                }
        }
        // ── Straßen ──
        for (const RoadSeg& r : roadSegs) {
            const glm::vec2 ab = r.b - r.a;
            const f32 len = glm::length(ab);
            if (len < 0.01f) continue;
            const bool link = (r.type & kRoadLink) != 0;
            const glm::vec2 d0 = ab / len, nrm(-d0.y, d0.x);
            const u8 cls = roadClass(r.type);
            const f32 hw = roadHalfWidth(r.type);
            struct Mark { f32 off; bool dashed; f32 w; };
            std::vector<Mark> marks;
            if (cls == RMotorway) {
                // eine Richtungsfahrbahn: Randlinien, zwei Spurlinien (3 Spuren à 3,75 m), Seitenstreifen
                marks = { { -(hw - 1.25f), false, 0.25f }, { hw - 1.25f, false, 0.25f },
                          { -1.875f, true, 0.15f }, { 1.875f, true, 0.15f } };
            } else if (cls == RTrunk) {
                marks = { { -(hw - 0.6f), false, 0.15f }, { hw - 0.6f, false, 0.15f }, { 0.f, true, 0.15f } };
            } else if (cls == RPrimary || cls == RSecondary) {
                marks = { { 0.f, true, 0.12f }, { -(hw - 0.35f), false, 0.10f }, { hw - 0.35f, false, 0.10f } };
            } else if (cls == RLocal) {
                // Ortsstraße: ohne Markierungen
            } else marks = { { 0.f, true, 0.10f } };
            const f32 s0 = glm::dot(r.a, d0);
            const u8 lay = TAsphaltSmooth;
            surface(r, hw, lay, TGravelPath, 2.2f, [&](glm::vec2 m, glm::vec2 d, f32 ta, f32 tb, f32 ha, f32 hb) {
                const f32 hl = (tb - ta) * 0.5f + 0.01f;
                if (L == 0) {   // ab und zu ein Schlagloch (Kreisstraßen öfter): ganzes Bild auf genau einem Block-Feld
                    const i32 gx = (i32)std::floor(m.x), gz = (i32)std::floor(m.y);
                    u32 hsh = (u32)(gx / 3) * 73856093u ^ (u32)(gz / 3) * 19349663u;
                    hsh ^= hsh >> 13; hsh *= 0x5bd1e995u; hsh ^= hsh >> 15;
                    const u32 every = cls == RTertiary ? 25u : cls <= RTrunk ? 150u : 70u;
                    const glm::vec2 cc((f32)gx + 0.5f, (f32)gz + 0.5f);
                    const f32 lat = glm::dot(cc - m, nrm);
                    if (hsh % every == 0 && gx % 3 == 0 && gz % 3 == 0 && std::abs(lat) < hw - 1.2f) {
                        auto hAt = [&](glm::vec2 q) {   // Höhe der Fahrbahn an q (entlang des Stücks und quer geneigt)
                            const f32 tq = std::clamp(glm::dot(q - r.a, d0) / len, 0.f, 1.f);
                            const f32 l = glm::dot(q - r.a, nrm);
                            return r.ha + (r.hb - r.ha) * tq - (dBA + (dBB - dBA) * 0.5f) * l + kLift + 0.004f;
                        };
                        const glm::vec2 c0((f32)gx, (f32)gz), c1((f32)gx + 1.f, (f32)gz), c2((f32)gx + 1.f, (f32)gz + 1.f), c3((f32)gx, (f32)gz + 1.f);
                        flagsNow = FBlockUV | FCutout;
                        quad({ c0.x, hAt(c0), c0.y }, { c1.x, hAt(c1), c1.y }, { c2.x, hAt(c2), c2.y }, { c3.x, hAt(c3), c3.y }, LPothole, true);
                        flagsNow = 0;
                    }
                }
                if (!link && !crossingAt(m, d)) {
                    const bool dashOn = std::fmod(std::abs(s0 + (ta + tb) * 0.5f), 6.f) < 3.f;
                    for (const Mark& mk : marks) {
                        if (mk.dashed && !dashOn) continue;
                        if (!mk.dashed) {   // durchgezogene Linie: nur ganz selten ein verwittertes Stück (zufällig, kein Rhythmus)
                            const f32 at = s0 + (ta + tb) * 0.5f;
                            u32 hh = (u32)(i32)std::floor(at / 2.5f) * 2654435761u ^ (u32)(i32)std::floor(mk.off * 4.f) * 40503u ^ (u32)r.a.x * 97u;
                            hh ^= hh >> 15; hh *= 0x2c1b3c6du; hh ^= hh >> 12;
                            if (hh % 100u < 3u) continue;
                        }
                        // etwas über der Fahrbahn und an den Stößen überlappend (sonst verdecken Nachbarstücke in Kurven die Linie)
                        box(m + nrm * mk.off, d, hl + 0.06f, mk.w * 0.5f, ha - dBA * mk.off, hb - dBB * mk.off, kLift + 0.015f, kLift + 0.025f, LSnow);
                    }
                    if (cls == RMotorway) {   // Leitplanken an beiden Rändern der Fahrbahn
                        for (const f32 off : { -(hw - 0.15f), hw - 0.15f }) {
                            box(m + nrm * off, d, hl, 0.05f, ha - dBA * off, hb - dBB * off, 0.45f, 0.75f, LSteel);
                            if (std::fmod(std::abs(s0 + ta), 2.f) < 1.f)
                                box(m + d * (-hl + 0.1f) + nrm * off, d, 0.05f, 0.05f, ha - dBA * off, ha - dBA * off, 0.f, 0.72f, LSteel);
                        }
                    }
                }
                if (cls == RLocal && L == 0 && !crossingAt(m, d))   // Bordstein an beiden Seiten der Ortsstraße
                    for (const f32 sd : { -1.f, 1.f })
                        box(m + nrm * (sd * (hw - 0.12f)), d, hl, 0.12f, ha - dBA * sd * hw, hb - dBB * sd * hw, kLift - 0.02f, kLift + 0.12f, TStonebrickLight);
                // Brückengeländer: Handlauf, Mittelstab, Pfosten – durchgehend (auch wo einzelne Säulen keine Platte haben)
                const bool onBridge = deckAt(m) || (deckAt(m - d * 2.f) && deckAt(m + d * 2.f)) ||
                                      ((deckAt(m - d * 2.f) || deckAt(m + d * 2.f) || deckAt(m - d * 4.f) || deckAt(m + d * 4.f)) &&
                                       (ha + hb) * 0.5f - groundAt(m) > 2.5f);
                if (onBridge)
                    for (const f32 side : { -1.f, 1.f }) {
                        const glm::vec2 e = m + nrm * ((hw - 0.1f) * side);
                        const f32 eo = (hw - 0.1f) * side;
                        box(e, d, hl, 0.05f, ha - dBA * eo, hb - dBB * eo, 0.95f, 1.05f, LSteel);
                        box(e, d, hl, 0.03f, ha - dBA * eo, hb - dBB * eo, 0.45f, 0.52f, LSteel);
                        if (std::fmod(std::abs(s0 + ta), 2.f) < 1.f) box(e, d, 0.05f, 0.05f, ha - dBA * eo, ha - dBA * eo, 0.f, 1.0f, LSteel);
                    }
            });
        }
        // ── Gleise: Schotterbett, Schwellen, zwei Schienen ──
        for (const RoadSeg& r : railSegs) {
            const glm::vec2 ab = r.b - r.a;
            const f32 len = glm::length(ab);
            if (len < 0.01f) continue;
            const glm::vec2 d0 = ab / len, nrm(-d0.y, d0.x);
            const bool isTram = roadClass(r.type) == RTram;
            const f32 hw = roadHalfWidth(r.type);
            const f32 s0 = glm::dot(r.a, d0);
            surface(r, hw, TGravelDirt, TGravelDirt, 1.4f, [&](glm::vec2 m, glm::vec2 d, f32 ta, f32 tb, f32 ha, f32 hb) {
                const f32 hl = (tb - ta) * 0.5f + 0.02f;
                // Schwellen alle 0,6 m (fest in der Welt, Stücke passen aneinander)
                if (!isTram && L == 0) {
                    const f32 f0 = std::ceil((s0 + ta) / 0.6f) * 0.6f - s0;
                    for (f32 t = f0; t < tb; t += 0.6f) {
                        const f32 h = r.ha + (r.hb - r.ha) * (t / len);
                        box(r.a + d * t, d, 0.12f, 1.25f, h, h, kLift + 0.03f, kLift + 0.13f, TPlanksH);
                    }
                }
                for (const f32 side : { -0.72f, 0.72f })
                    box(m + nrm * side, d, hl, 0.05f, ha - dBA * side, hb - dBB * side, kLift + 0.11f, kLift + 0.23f, LSteel);
                // Gleisende ohne Anschluss: Prellbock (Balken auf zwei Stützen)
                if (!isTram && L == 0)
                    for (const int end : { 0, 1 }) {
                        if ((end == 0 && ta > 0.01f) || (end == 1 && tb < len - 0.01f)) continue;
                        const glm::vec2 ep = end == 0 ? r.a : r.b;
                        bool joined = false;   // führt ein anderes Gleisstück hier weiter (auch seitlich: Weiche)?
                        for (const RoadSeg& o : railSegs) {
                            if (&o == &r) continue;
                            const glm::vec2 ob = o.b - o.a;
                            const f32 l2 = glm::dot(ob, ob);
                            const f32 tt = l2 > 1e-6f ? std::clamp(glm::dot(ep - o.a, ob) / l2, 0.f, 1.f) : 0.f;
                            if (glm::length(ep - (o.a + ob * tt)) < 1.5f) { joined = true; break; }
                        }
                        if (joined) continue;
                        const glm::vec2 dd = end == 0 ? -d : d;
                        const f32 h = end == 0 ? ha : hb;
                        const glm::vec2 c = ep - dd * 0.4f;
                        box(c, d, 0.15f, 1.0f, h, h, 0.55f, 0.85f, TPlanksH);                       // Balken
                        for (const f32 sd : { -0.72f, 0.72f })
                            box(c - dd * 0.6f + nrm * sd, glm::normalize(dd + glm::vec2(0.f)), 0.65f, 0.06f, h, h, 0.f, 0.75f, LSteel);   // Stützen
                    }
                if (deckAt(m))
                    for (const f32 sd : { -1.f, 1.f }) {
                        const glm::vec2 e = m + nrm * ((hw + 0.6f) * sd);
                        if (deckAt(m + nrm * ((hw + 2.0f) * sd))) continue;   // Nachbargleis auf derselben Brücke
                        box(e, d, hl, 0.05f, ha, hb, 0.95f, 1.05f, LSteel);
                        if (std::fmod(std::abs(s0 + ta), 2.f) < 1.f) box(e, d, 0.05f, 0.05f, ha, ha, 0.f, 1.0f, LSteel);
                    }
            });
        }
    }
    // Farbe von oben je Säule (für Karte und Minikarte): oberster Block, Gras/Laub in der Farbe der Gegend,
    // Wasser nach Tiefe, Straßen/Gleise, leichte Schattierung nach dem Hang (Licht von Nordwesten)
    if (!m_layerCol.empty()) {
        out.top.resize((size_t)C * C);
        auto colOf = [&](u8 b, const Col& c) {
            if (b >= BCount) return glm::vec3(0.4f);
            glm::vec3 col = m_layerCol[std::min<size_t>(kBlocks[b].top, m_layerCol.size() - 1)];
            if (b == BGrass || b == BForest || isLeaf(b)) col *= c.tint;
            return col;
        };
        for (i32 lz = 0; lz < C; ++lz)
            for (i32 lx = 0; lx < C; ++lx) {
                const Col& c = cols[(size_t)(lz + 1) * CP + (lx + 1)];
                glm::vec3 col;
                i32 topY = c.top;
                if (L == 0) {
                    u8 b = BAir; i32 y = vol->ymax;
                    for (; y >= vol->ymin; --y) { b = vol->at(lx, y, lz); if (b != BAir) break; }
                    topY = y;
                    if (b == BWater) {
                        const f32 depth = (f32)(y - c.top);
                        col = glm::mix(glm::vec3(0.30f, 0.55f, 0.75f), glm::vec3(0.08f, 0.22f, 0.45f), std::clamp(depth / 12.f, 0.f, 1.f));
                    } else col = colOf(b, c);
                } else if (c.wtop > c.top + 1) {
                    const f32 depth = (f32)((c.wtop - c.top) * S);
                    col = glm::mix(glm::vec3(0.30f, 0.55f, 0.75f), glm::vec3(0.08f, 0.22f, 0.45f), std::clamp(depth / 12.f, 0.f, 1.f));
                } else if (c.canopyH > 0 && c.canopyLeaf) {
                    col = colOf(c.canopyLeaf, c) * 0.85f;
                } else col = colOf(c.surf, c);
                if (c.paved == 2) col = glm::vec3(0.42f, 0.38f, 0.35f);              // Schotterbett
                else if (c.paved) col = glm::vec3(0.30f, 0.30f, 0.32f);              // Fahrbahn
                const Col& nw = cols[(size_t)(lz) * CP + (lx)];                       // Nachbar nordwestlich
                (void)topY;
                const f32 dh = (f32)(c.top - nw.top);   // Stufe zum Nachbarn (gleiche Steigung bei jeder Blockgröße)
                col *= std::clamp(1.f + dh * 0.08f, 0.72f, 1.25f);
                const glm::uvec3 u = glm::uvec3(glm::clamp(col, 0.f, 1.f) * 255.f + 0.5f);
                out.top[(size_t)lz * C + lx] = u.x | (u.y << 8) | (u.z << 16) | 0xFF000000u;
            }
    }
    out.mn = mn; out.mx = mx;
    if (std::getenv("WG_ROADDBG") && (mx.x - mn.x > (f32)(C << L) * 3.f || mx.y - mn.y > 400.f))
        std::printf("BIG L%d %d,%d mn %.0f %.0f %.0f mx %.0f %.0f %.0f\n", L, bx0, bz0, mn.x, mn.y, mn.z, mx.x, mx.y, mx.z);
    if (L == 0) out.vol = vol;
    return out;
}

// ── Zeichnen ───────────────────────────────────────────────
namespace {
bool inRange(const glm::vec3& mn, const glm::vec3& mx, const glm::vec3& cam, f32 dMin, f32 dMax) {
    const glm::vec3 c = glm::clamp(cam, mn, mx);
    const f32 dn = glm::length(c - cam);
    const glm::vec3 far(cam.x < (mn.x + mx.x) * 0.5f ? mx.x : mn.x, cam.y < (mn.y + mx.y) * 0.5f ? mx.y : mn.y,
                        cam.z < (mn.z + mx.z) * 0.5f ? mx.z : mn.z);
    const f32 df = glm::length(far - cam);
    return dn < dMax && df > dMin;
}
} // namespace

void VoxelWorld::draw(bgfx::ViewId view, bgfx::ProgramHandle prog, const Frustum& fr, const glm::vec3& cam, f32 dMin, f32 dMax) const {
    for (u64 k : m_drawList) {
        auto it = m_chunks.find(k);
        if (it == m_chunks.end()) continue;
        const Mesh& m = it->second.mesh;
        if (!bgfx::isValid(m.vb)) continue;
        if (!inRange(m.mn, m.mx, cam, dMin, dMax) || !fr.visible(m.mn, m.mx, 2.f)) continue;
        if (bind) bind();
        bgfx::setVertexBuffer(0, m.vb);
        bgfx::setIndexBuffer(m.ib);
        bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS
                       | BGFX_STATE_CULL_CW | BGFX_STATE_MSAA);
        bgfx::submit(view, prog);
    }
}

void VoxelWorld::drawWater(bgfx::ViewId view, bgfx::ProgramHandle prog, const Frustum& fr, const glm::vec3& cam, f32 dMin, f32 dMax) const {
    for (u64 k : m_drawList) {
        auto it = m_chunks.find(k);
        if (it == m_chunks.end()) continue;
        const Mesh& m = it->second.mesh;
        if (!bgfx::isValid(m.wvb)) continue;
        if (!inRange(m.mn, m.mx, cam, dMin, dMax) || !fr.visible(m.mn, m.mx, 2.f)) continue;
        if (bindWater) bindWater();
        bgfx::setVertexBuffer(0, m.wvb);
        bgfx::setIndexBuffer(m.wib);
        bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_DEPTH_TEST_LESS | BGFX_STATE_BLEND_ALPHA | BGFX_STATE_MSAA);
        bgfx::submit(view, prog);
    }
}

void VoxelWorld::drawShadow(bgfx::ViewId view, bgfx::ProgramHandle prog, const glm::vec3& c, f32 r) const {
    for (u64 k : m_drawList) {
        auto it = m_chunks.find(k);
        if (it == m_chunks.end() || it->second.L > 1) continue;
        const Mesh& m = it->second.mesh;
        if (!bgfx::isValid(m.vb)) continue;
        if (m.mx.x < c.x - r || m.mn.x > c.x + r || m.mx.z < c.z - r || m.mn.z > c.z + r) continue;
        bgfx::setVertexBuffer(0, m.vb);
        bgfx::setIndexBuffer(m.ib);
        bgfx::setState(BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS);
        bgfx::submit(view, prog);
    }
}

// ── Abfragen ───────────────────────────────────────────────
i32 VoxelWorld::groundTop(i32 x, i32 z) const {
    if (!m_world) return 0;
    const Gen g{ m_world, m_origin };
    const Col c = g.column(x, z, 1, 0);
    return c.top;
}

void VoxelWorld::debugColumn(i32 x, i32 z) const {
    const Gen g{ m_world, m_origin };
    const f32 fx = (f32)x + 0.5f, fz = (f32)z + 0.5f;
    bool wf = false;
    const f32 h = detailedHeight(*m_world, m_origin, fx, fz, 1.f, &wf);
    f64 lat, lon; m_origin.toLatLon({ fx, 0.f, fz }, lat, lon);
    const f32 lv = waterLevelAt(*m_world, lat, lon);
    const Col c = g.column(x, z, 1, 0);
    SDL_Log("Säule %d,%d: h %.2f wasser %d spiegel %.2f (×hs %.2f) top %d wtop %d surf %d", x, z, h, (int)wf, lv,
            lv == kNoWater ? 0.f : lv * m_origin.heightScale, c.top, c.wtop, (int)c.surf);
}

u8 VoxelWorld::blockAt(i32 x, i32 y, i32 z) const {
    const i32 cx = fdiv(x, C), cz = fdiv(z, C);
    const u64 ck = key(0, cx, cz);
    if (auto ei = m_edits.find(ck); ei != m_edits.end()) {
        if (auto b = ei->second.find(bkey(x, y, z)); b != ei->second.end()) return b->second;
    }
    auto it = m_vol.find(ck);
    if (it != m_vol.end()) return it->second->get(x - cx * C, y, z - cz * C);
    if (!m_world) return BAir;
    const Gen g{ m_world, m_origin };
    const Col c = g.column(x, z, 1, 0);
    if (y <= c.top) return BStone;
    if (y < c.wtop) return BWater;
    return BAir;
}

bool VoxelWorld::sampleTop(f32 x, f32 z, u32& rgba) const {
    for (i32 L = 0; L <= kMaxLevel; ++L) {
        const f32 S = (f32)(1 << L), size = (f32)(C << L);
        const i32 cx = (i32)std::floor(x / size), cz = (i32)std::floor(z / size);
        auto it = m_chunks.find(key(L, cx, cz));
        if (it == m_chunks.end() || !it->second.ready || it->second.top.empty()) continue;
        const i32 lx = std::clamp((i32)std::floor((x - (f32)cx * size) / S), 0, C - 1);
        const i32 lz = std::clamp((i32)std::floor((z - (f32)cz * size) / S), 0, C - 1);
        rgba = it->second.top[(size_t)lz * C + lx];
        return true;
    }
    return false;
}

bool VoxelWorld::roadSurfaceAt(f32 x, f32 z, f32& h, f32 yRef) const {
    if (!m_roads) return false;
    thread_local std::vector<RoadSeg> rs;
    rs.clear();
    m_roads->query(x - 13.f, z - 13.f, x + 13.f, z + 13.f, rs);
    {   // Ortsstraßen der Dörfer und Städte (werden genauso als Fläche gezeichnet)
        const auto vills = villages();
        for (const Village& vg : *vills) {
            if (x < (f32)vg.x0 - 40.f || x > (f32)vg.x1 + 40.f || z < (f32)vg.z0 - 40.f || z > (f32)vg.z1 + 40.f) continue;
            for (const RoadSeg& st : vg.streets)
                if (std::max(st.a.x, st.b.x) + 13.f >= x && std::min(st.a.x, st.b.x) - 13.f <= x &&
                    std::max(st.a.y, st.b.y) + 13.f >= z && std::min(st.a.y, st.b.y) - 13.f <= z) rs.push_back(st);
        }
    }
    const glm::vec2 p(x, z);
    {   // zwischen zwei Gleisen (bis 25 m): eben auf Gleishöhe, wie gezeichnet
        f32 dl = 1e9f, dr = 1e9f, hl = 0.f, hr = 0.f;
        glm::vec2 dirL(0.f);
        for (const RoadSeg& r : rs) {
            if (!isRail(r.type)) continue;
            const glm::vec2 ab = r.b - r.a;
            const f32 l2 = glm::dot(ab, ab);
            if (l2 < 1e-6f) continue;
            const f32 t = std::clamp(glm::dot(p - r.a, ab) / l2, 0.f, 1.f);
            const glm::vec2 q = r.a + ab * t;
            const f32 dd = glm::length(p - q) - roadHalfWidth(r.type);
            const f32 hh = r.ha + (r.hb - r.ha) * t + 0.03f;
            if (dd < dl) { dr = dl; hr = hl; dl = dd; hl = hh; dirL = q - p; }
            else if (dd < dr && glm::dot(q - p, dirL) < 0.f) { dr = dd; hr = hh; }
        }
        if (dl > 0.f && dr < 1e8f && dl + dr < 25.f && std::abs(hl - hr) < 0.6f) {
            h = hl + (hr - hl) * (dl / std::max(dl + dr, 0.01f)) - 0.01f;
            const f32 room = dl + dr;   // Bahnsteig dazwischen (wie gezeichnet)
            if (room >= 4.5f && room <= 12.f && dl > 0.7f && dr > 0.7f) h = (hl + hr) * 0.5f + 0.75f;
            if (h > yRef + 0.8f) h = hl + (hr - hl) * (dl / std::max(dl + dr, 0.01f)) - 0.01f;
            return true;
        }
    }
    f32 best = 1e9f;
    bool found = false;
    for (const RoadSeg& r : rs) {
        const glm::vec2 ab = r.b - r.a;
        const f32 l2 = glm::dot(ab, ab);
        const f32 t = l2 > 1e-6f ? std::clamp(glm::dot(p - r.a, ab) / l2, 0.f, 1.f) : 0.f;
        // Gleise: das Schotterbett reicht sichtbar bis zum Nachbargleis (Gleisfeld) – dort auch tragen
        const f32 d = glm::length(p - (r.a + ab * t)) - roadHalfWidth(r.type) - (isRail(r.type) ? 1.0f : 0.f);
        if (d > 0.f) continue;
        // mehrere übereinander (Brücke über Gleis): die höchste Fläche, die nicht über dem Kopf liegt
        const f32 hc = r.ha + (r.hb - r.ha) * t;
        if (hc > yRef + 0.8f) continue;
        const f32 score = -hc;
        if (score >= best) continue;
        best = score;
        const glm::vec2 off = p - (r.a + ab * t);
        const f32 lat = l2 > 1e-6f ? (ab.x * off.y - ab.y * off.x) / std::sqrt(l2) : 0.f;   // seitlich (+: links/nrm)
        const f32 bm = isRail(r.type) ? 0.f : std::min(0.05f, 0.3f / std::max(roadHalfWidth(r.type), 0.1f));
        h = r.ha + (r.hb - r.ha) * t + 0.04f - std::clamp(r.ba + (r.bb - r.ba) * t, -bm, bm) * lat;
        found = true;
    }
    if (found) return true;
    // Böschung neben der Fahrbahn (wie gezeichnet): weich vom Rand zur Oberkante der Blöcke – darauf stehen
    f32 bestD = 1e9f;
    const RoadSeg* near = nullptr; f32 nt = 0.f;
    for (const RoadSeg& r : rs) {
        const glm::vec2 ab = r.b - r.a;
        const f32 l2 = glm::dot(ab, ab);
        if (l2 < 1e-6f) continue;
        const f32 t = std::clamp(glm::dot(p - r.a, ab) / l2, 0.f, 1.f);
        const f32 d = glm::length(p - (r.a + ab * t)) - roadHalfWidth(r.type);
        if (d < bestD) { bestD = d; near = &r; nt = t; }
    }
    if (!near || bestD <= 0.f || bestD > 12.5f) return false;
    const glm::vec2 ab = near->b - near->a;
    const glm::vec2 q = near->a + ab * nt;
    const glm::vec2 out = glm::normalize(p - q);
    const f32 hw = roadHalfWidth(near->type);
    const f32 E = near->ha + (near->hb - near->ha) * nt + 0.04f;
    if (E > yRef + 0.8f) return false;
    if (groundTop((i32)std::floor(q.x), (i32)std::floor(q.y)) + 1 > (i32)E + 6) return false;   // Brücke: keine Böschung
    constexpr f32 bk = 0.45f;
    if (bestD <= bk) { h = E - 0.04f * bestD / bk; return h <= yRef + 0.8f; }
    // wie gezeichnet: Angleichungsstreifen (ein Block) von der Bankettkante bis zur Oberkante des nächsten Blocks
    const f32 dq = bestD - bk;
    if (dq > 2.5f || roadClass(near->type) == RLocal) return false;   // Ortsstraße: daneben tragen die Blöcke
    const glm::vec2 P(x, z);
    const glm::vec2 probe = P + out * (std::max(0.f, 1.f - dq) + 0.5f);
    const f32 G = standY(probe.x, probe.y, E + 14.f) - 0.02f;
    const f32 Eb = E - 0.04f;
    h = Eb + (G - Eb) * std::clamp(dq, 0.f, 1.f) - 0.02f;
    (void)hw;
    return h <= yRef + 0.8f;
}

f32 VoxelWorld::standY(f32 x, f32 z, f32 yFrom) const {
    const i32 ix = (i32)std::floor(x), iz = (i32)std::floor(z);
    for (i32 y = (i32)std::floor(yFrom); y > (i32)std::floor(yFrom) - 64; --y)
        if (solidAt(ix, y, iz)) return (f32)y + solidHeightAt(blockAt(ix, y, iz), x - (f32)ix, z - (f32)iz);
    return (f32)(groundTop(ix, iz) + 1);
}

bool VoxelWorld::nearReady(const glm::vec3& p) const {
    return m_vol.count(key(0, fdiv((i32)std::floor(p.x), C), fdiv((i32)std::floor(p.z), C))) > 0;
}

bool VoxelWorld::raycast(const glm::vec3& o, const glm::vec3& dir, f32 maxD, RayHit& hit) const {
    glm::ivec3 b((i32)std::floor(o.x), (i32)std::floor(o.y), (i32)std::floor(o.z));
    const glm::vec3 d = glm::normalize(dir);
    const glm::ivec3 st(d.x > 0 ? 1 : -1, d.y > 0 ? 1 : -1, d.z > 0 ? 1 : -1);
    glm::vec3 tMax, tDelta;
    for (int i = 0; i < 3; ++i) {
        const f32 di = d[i];
        if (std::abs(di) < 1e-6f) { tMax[i] = 1e30f; tDelta[i] = 1e30f; continue; }
        const f32 next = di > 0 ? (f32)(b[i] + 1) : (f32)b[i];
        tMax[i] = (next - o[i]) / di;
        tDelta[i] = std::abs(1.f / di);
    }
    glm::ivec3 n(0);
    f32 t = 0.f;
    const int steps = (int)(maxD * 3.f) + 8;   // je Block bis zu drei Schritte (x, y, z)
    for (int k = 0; k < steps && t <= maxD; ++k) {
        const u8 id = blockAt(b.x, b.y, b.z);
        if (isSolid(id)) { hit.block = b; hit.normal = n; hit.dist = t; hit.id = id; return true; }
        int ax = tMax.x < tMax.y ? (tMax.x < tMax.z ? 0 : 2) : (tMax.y < tMax.z ? 1 : 2);
        t = tMax[ax];
        tMax[ax] += tDelta[ax];
        b[ax] += st[ax];
        n = glm::ivec3(0); n[ax] = -st[ax];
    }
    return false;
}

// ── Änderungen der Spieler ─────────────────────────────────
std::vector<VoxelWorld::EditPt> VoxelWorld::editsAround(i32 cx, i32 cz) const {
    std::vector<EditPt> out;
    for (i32 dz = -1; dz <= 1; ++dz)
        for (i32 dx = -1; dx <= 1; ++dx) {
            auto it = m_edits.find(key(0, cx + dx, cz + dz));
            if (it == m_edits.end()) continue;
            for (const auto& [bk, b] : it->second) {
                const i32 x = (i32)((bk >> 40) & 0xFFFFFF) - (1 << 23);
                const i32 z = (i32)((bk >> 16) & 0xFFFFFF) - (1 << 23);
                const i32 y = (i32)(bk & 0xFFFF) - 32768;
                out.push_back({ x, y, z, b });
            }
        }
    return out;
}

void VoxelWorld::markDirty(i32 bx, i32 bz) {
    const i32 cx = fdiv(bx, C), cz = fdiv(bz, C);
    const i32 lx = bx - cx * C, lz = bz - cz * C;
    auto dirty = [&](i32 x, i32 z) {
        auto it = m_chunks.find(key(0, x, z));
        if (it != m_chunks.end()) { ++it->second.version; it->second.pending = false; }
    };
    dirty(cx, cz);
    if (lx == 0) dirty(cx - 1, cz);
    if (lx == C - 1) dirty(cx + 1, cz);
    if (lz == 0) dirty(cx, cz - 1);
    if (lz == C - 1) dirty(cx, cz + 1);
    if (lx == 0 && lz == 0) dirty(cx - 1, cz - 1);
    if (lx == C - 1 && lz == 0) dirty(cx + 1, cz - 1);
    if (lx == 0 && lz == C - 1) dirty(cx - 1, cz + 1);
    if (lx == C - 1 && lz == C - 1) dirty(cx + 1, cz + 1);
    m_forceDesired = true;
}

bool VoxelWorld::setBlock(i32 x, i32 y, i32 z, u8 b) {
    if (y < -32000 || y > 32000) return false;
    const i32 cx = fdiv(x, C), cz = fdiv(z, C);
    const u64 bk = bkey(x, y, z);
    m_edits[key(0, cx, cz)][bk] = b;
    // sofort im geladenen Stück (Kollision), Netz folgt im Hintergrund
    if (auto it = m_vol.find(key(0, cx, cz)); it != m_vol.end()) {
        Volume& v = *it->second;
        if (y >= v.ymin && y <= v.ymax) v.at(x - cx * C, y, z - cz * C) = b;
    }
    // weltfest speichern (Länge/Breite der Blockmitte)
    f64 lat, lon;
    m_origin.toLatLon({ (f32)x + 0.5f, 0.f, (f32)z + 0.5f }, lat, lon);
    if (auto it = m_editIndex.find(bk); it != m_editIndex.end()) m_editList[it->second].b = b;
    else { m_editIndex[bk] = m_editList.size(); m_editList.push_back({ lat, lon, y, b }); }
    m_editsDirty = true;
    markDirty(x, z);
    return true;
}

namespace {
std::string editFile() {
    char* base = SDL_GetPrefPath("WorldGame", "WorldGame");
    std::string p = base ? std::string(base) + "bloecke.bin" : std::string("bloecke.bin");
    if (base) SDL_free(base);
    return p;
}
} // namespace

void VoxelWorld::loadEdits() {
    m_edits.clear();
    m_editIndex.clear();
    if (m_editList.empty()) {
        if (FILE* f = std::fopen(editFile().c_str(), "rb")) {
            char magic[4] = {};
            u32 n = 0;
            if (std::fread(magic, 1, 4, f) == 4 && std::memcmp(magic, "WGB1", 4) == 0 && std::fread(&n, 4, 1, f) == 1) {
                m_editList.resize(n);
                for (u32 i = 0; i < n; ++i) {
                    EditRec& e = m_editList[i];
                    if (std::fread(&e.lat, 8, 1, f) != 1 || std::fread(&e.lon, 8, 1, f) != 1
                        || std::fread(&e.y, 4, 1, f) != 1 || std::fread(&e.b, 1, 1, f) != 1) { m_editList.resize(i); break; }
                }
            }
            std::fclose(f);
            WG_LOG_INFO("Blockwelt: %zu Änderungen geladen", m_editList.size());
        }
    }
    // in die Blockkoordinaten dieses Ursprungs übertragen (nur in der Nähe)
    for (size_t i = 0; i < m_editList.size(); ++i) {
        const EditRec& e = m_editList[i];
        const glm::vec3 p = m_origin.toLocal(e.lat, e.lon, 0.0);
        if (std::abs(p.x) > 60000.f || std::abs(p.z) > 60000.f) continue;
        const i32 x = (i32)std::floor(p.x), z = (i32)std::floor(p.z);
        const u64 bk = bkey(x, e.y, z);
        m_edits[key(0, fdiv(x, C), fdiv(z, C))][bk] = e.b;
        m_editIndex[bk] = i;
    }
}

void VoxelWorld::saveEdits() const {
    const std::string p = editFile(), tmp = p + ".neu";
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) return;
    const u32 n = (u32)m_editList.size();
    std::fwrite("WGB1", 1, 4, f);
    std::fwrite(&n, 4, 1, f);
    for (const EditRec& e : m_editList) {
        std::fwrite(&e.lat, 8, 1, f); std::fwrite(&e.lon, 8, 1, f);
        std::fwrite(&e.y, 4, 1, f); std::fwrite(&e.b, 1, 1, f);
    }
    std::fclose(f);
    std::remove(p.c_str());
    std::rename(tmp.c_str(), p.c_str());
    m_editsDirty = false;
}

} // namespace wg
