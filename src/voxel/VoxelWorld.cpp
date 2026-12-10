#include "voxel/VoxelWorld.h"
#include "core/Log.h"
#include "renderer/Frustum.h"
#include "terrain/DetailPatch.h"
#include "vegetation/Trees.h"
#include "world/WorldData.h"
#include "world/CoastMask.h"
#include "world/RiverNet.h"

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

// a: Umgebungsverdeckung in 4 Stufen (Bit 0–1) und Himmelslicht in 64 Stufen (Bit 2–7, Höhlen dunkel)
inline u32 packTintSky(const glm::vec3& c, f32 ao, u8 sky) {
    auto b = [](f32 v) { return (u32)std::clamp((int)std::lround(v * 255.f), 0, 255); };
    const u32 a = (u32)std::clamp((int)std::lround(ao * 3.f), 0, 3) | ((u32)std::min<u8>(sky, 63) << 2);
    return b(c.r * 0.5f) | (b(c.g * 0.5f) << 8) | (b(c.b * 0.5f) << 16) | (a << 24);
}

// ── Säulen: Höhe, Wasser, Material, Biomfarbe ──────────────
struct Col {
    i32 top = 0;            // oberster fester Block
    i32 wtop = INT_MIN;     // Wasser füllt top+1 … wtop-1
    f32 wlv = 0.f;          // echter Wasserspiegel (m) – grobe Stufen zeichnen die Fläche dort
    u8  surf = BGrass, sub = BDirt, subN = 3;
    u8  rock = BStone;      // Fels darunter und an Steilwänden (trocken: Sandstein, passt zum Sand)
    bool noTree = false;    // Straße/Gleis/Böschung: hier wächst nichts
    u8  canopyLeaf = 0;     // ferne Stufen: Laub als Waldmasse
    i16 canopyH = 0;        // Blöcke Laub über dem Boden (ferne Stufen)
    glm::vec3 tint{ 1.f };
    f32 fc = 0.f, needle = 0.f, hm = 0.f, treeLine = 0.f;
    bool desert = false, savanna = false, tropical = false;
    f32 lone = 0.f, bush = 0.f, level = kNoWater;
    f32 fx = 0.f, fz = 0.f;     // Strömung im Fluss (m/s, Welt x/z), 0 bei Seen und Meer
    bool riverBank = false;     // Flussufer (Kies und Sand)
};

// ── Höhlen ──────────────────────────────────────────────────
// Gänge: dort, wo zwei weiche 3D-Rauschfelder gleichzeitig nahe ihrer Mitte liegen (lange, gewundene
// Röhren), dazu ab und zu größere Kammern. Nicht überall: nur in Höhlengegenden, nie unter Wasser.
// Eingänge: in manchen Flecken dürfen die Gänge bis an die Oberfläche (Mulden, Löcher im Hang).
inline f32 cvHash(i32 x, i32 y, i32 z, u32 s) {
    u32 h = (u32)x * 374761393u + (u32)y * 668265263u + (u32)z * 2147483647u + s * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (f32)((h ^ (h >> 16)) & 0xFFFF) / 65535.f;
}
inline f32 cvSmooth(f32 t) { return t * t * (3.f - 2.f * t); }
inline f32 cvNoise3(f32 x, f32 y, f32 z, u32 s) {
    const i32 xi = (i32)std::floor(x), yi = (i32)std::floor(y), zi = (i32)std::floor(z);
    const f32 fx = cvSmooth(x - (f32)xi), fy = cvSmooth(y - (f32)yi), fz = cvSmooth(z - (f32)zi);
    f32 r = 0.f;
    for (int k = 0; k < 8; ++k) {
        const int dx = k & 1, dy = (k >> 1) & 1, dz = k >> 2;
        r += cvHash(xi + dx, yi + dy, zi + dz, s) * (dx ? fx : 1.f - fx) * (dy ? fy : 1.f - fy) * (dz ? fz : 1.f - fz);
    }
    return r;
}
inline f32 cvNoise2(f32 x, f32 z, u32 s) { return cvNoise3(x, 0.5f, z, s); }

// Höhlen ohne Stollen und ohne Höhenbegrenzung (Rauschen, Kammern, Eingangsrampen)
bool caveRaw(i32 x, i32 y, i32 z, i32 top) {
    if (y > top) return false;
    const i32 depth = top - y;
    if (depth > 52) return false;
    const f32 reg = cvNoise2((f32)x / 240.f, (f32)z / 240.f, 71);   // Höhlengegend?
    if (reg < 0.40f) return false;
    const f32 fx = (f32)x, fy = (f32)y, fz = (f32)z;
    // Eingänge: schräge Rampen von der Oberfläche hinab (eine je 80-m-Zelle mit Glück), in Mulden und Hänge
    {
        constexpr i32 kE = 80;
        const i32 ecx = (i32)std::floor(fx / (f32)kE), ecz = (i32)std::floor(fz / (f32)kE);
        for (i32 dz = -1; dz <= 1; ++dz)
            for (i32 dx = -1; dx <= 1; ++dx) {
                const i32 cx = ecx + dx, cz = ecz + dz;
                if (cvHash(cx, 0, cz, 91) > 0.55f) continue;
                const f32 ex = ((f32)cx + 0.2f + 0.6f * cvHash(cx, 1, cz, 93)) * (f32)kE;
                const f32 ez = ((f32)cz + 0.2f + 0.6f * cvHash(cx, 2, cz, 95)) * (f32)kE;
                const f32 a = cvHash(cx, 3, cz, 97) * 6.2831853f;
                const f32 ux = std::sin(a), uz = std::cos(a);
                const f32 rx = fx + 0.5f - ex, rz = fz + 0.5f - ez;
                const f32 along = rx * ux + rz * uz, perp = std::abs(rx * uz - rz * ux);
                if (along < -1.f || along > 30.f) continue;
                const f32 w = 1.6f + 0.5f * std::sin(along * 0.4f + (f32)cx);   // Breite schwankt
                if (perp > w) continue;
                // Rampe: der Boden fällt gleichmäßig (unter einem Block je Schritt), vorn offen, dann mit Decke
                const f32 floorD = along * 0.8f + 0.6f;
                const f32 lo = along < 2.5f ? -1.f : floorD - 2.9f;   // ab dem dritten Block mit Decke: ein Höhlenmaul
                if ((f32)depth >= lo && (f32)depth <= floorD) return true;
            }
    }
    if (depth < 3) return false;
    const f32 dens = std::clamp((reg - 0.40f) / 0.12f, 0.f, 1.f);       // Gegend: dichter zur Mitte hin
    const f32 deep = std::clamp((f32)(depth - 3) / 30.f, 0.f, 1.f);      // tiefer unten etwas weiter
    // Spaghetti: lange, gewundene Hauptgänge, wo zwei Rauschfelder zugleich nahe der Mitte liegen.
    // In der Höhe gestaucht – die Gänge laufen meist waagerecht und treffen sich von selbst (Netz)
    {
        const f32 a = cvNoise3(fx / 30.f, fy / 17.f, fz / 30.f, 75) - 0.5f;
        const f32 b = cvNoise3(fx / 30.f + 40.f, fy / 17.f, fz / 30.f - 40.f, 77) - 0.5f;
        const f32 t = (0.045f + 0.012f * deep) * (0.55f + 0.45f * dens);
        if (std::abs(a) < t && std::abs(b) < t) return true;
    }
    // zweites, quer laufendes Netz: Gabelungen und Abzweige
    if (depth >= 4) {
        const f32 a2 = cvNoise3(fx / 18.f, fy / 11.f, fz / 34.f, 83) - 0.5f;
        const f32 b2 = cvNoise3(fx / 34.f, fy / 11.f, fz / 18.f, 85) - 0.5f;
        if (a2 * a2 + b2 * b2 < 0.0034f * dens) return true;
    }
    // Nudeln: feines Netz enger Gänge in der Tiefe
    if (depth >= 12 && depth <= 46) {
        const f32 n1 = cvNoise3(fx / 13.f, fy / 9.f, fz / 13.f, 301) - 0.5f;
        const f32 n2 = cvNoise3(fx / 13.f - 70.f, fy / 9.f, fz / 13.f + 70.f, 303) - 0.5f;
        if (std::abs(n1) < 0.030f * dens && std::abs(n2) < 0.030f * dens) return true;
    }
    // Käse: unregelmäßige Kammern in der Tiefe, darin bleiben Steinsäulen stehen
    if (depth >= 10 && cvNoise2(fx / 64.f, fz / 64.f, 81) > 0.55f) {
        const f32 c = cvNoise3(fx / 22.f, fy / 12.f, fz / 22.f, 79);
        if (c > 0.74f && cvNoise3(fx / 5.f, fy / 14.f, fz / 5.f, 307) < 0.80f) return true;
    }
    return false;
}


// Schluchten: lange, schmale Risse von der Oberfläche in die Tiefe. Sie laufen an beiden Enden sanft
// aus (der Boden steigt höchstens 0,7 Blöcke je Schritt) – wer hineinfällt, geht einfach zum Ende hinaus.
// Gibt die Tiefe des Schluchtbodens unter der Oberfläche zurück (0: keine Schlucht).
f32 ravineDepth(i32 x, i32 z) {
    constexpr f32 kR = 260.f;
    const f32 fx = (f32)x + 0.5f, fz = (f32)z + 0.5f;
    const i32 rcx = (i32)std::floor(fx / kR), rcz = (i32)std::floor(fz / kR);
    f32 best = 0.f;
    for (i32 dz = -1; dz <= 1; ++dz)
        for (i32 dx = -1; dx <= 1; ++dx) {
            const i32 cx = rcx + dx, cz = rcz + dz;
            if (cvHash(cx, 7, cz, 401) > 0.45f) continue;
            const f32 ex = ((f32)cx + 0.25f + 0.5f * cvHash(cx, 8, cz, 403)) * kR;
            const f32 ez = ((f32)cz + 0.25f + 0.5f * cvHash(cx, 9, cz, 405)) * kR;
            const f32 a = cvHash(cx, 10, cz, 407) * 3.1415927f;
            const f32 len = 70.f + 70.f * cvHash(cx, 11, cz, 409);
            const f32 ux = std::sin(a), uz = std::cos(a);
            const f32 rx = fx - ex, rz = fz - ez;
            const f32 along = rx * ux + rz * uz;
            if (along < 0.f || along > len) continue;
            const f32 bend = 6.f * std::sin(along * 0.045f + (f32)cx) + 2.f * std::sin(along * 0.13f + (f32)cz);   // gewunden
            const f32 perp = std::abs(rx * uz - rz * ux - bend);
            const f32 t = along / len;
            const f32 w = (1.2f + 2.6f * std::sin(3.1415927f * t)) * (0.8f + 0.4f * cvNoise2(along / 9.f, (f32)cx, 411));
            if (perp > w) continue;
            const f32 floorD = std::min({ 16.f, along * 0.7f, (len - along) * 0.7f });   // an den Enden flach
            const f32 q = perp / w;
            const f32 d = floorD * (1.f - q * q * q * q);                                   // steile Wände, breiter Boden
            best = std::max(best, d);
        }
    return best;
}


struct Gen {
    WorldData* W;
    WorldOrigin o;
    const CoastMask* coast = nullptr;   // feine Land-/Wasser-Karte (Küsten, Seen); darf fehlen
    const RiverNet* rivers = nullptr;   // echte Flüsse; dürfen fehlen

    Col column(i32 bx, i32 bz, i32 S, i32 L) const {
        const f32 x = ((f32)bx + 0.5f) * (f32)S, z = ((f32)bz + 0.5f) * (f32)S;
        bool wf = false;
        f32 h = detailedHeight(*W, o, x, z, 1.f, &wf);
        f64 lat, lon;
        o.toLatLon({ x, 0.f, z }, lat, lon);
        Col c;
        f32 lv = waterLevelAt(*W, lat, lon);
        // feine Küste: Land liegt immer über dem Wasser (sanft ansteigender Strand), Wasser darunter
        f32 land = 0.f; u8 wkind = 0;
        if (coast && coast->sample(lat, lon, land, wkind)) {
            if (lv == kNoWater && wkind == CoastMask::Sea) lv = 0.f;                 // Meer ohne Spiegel in den groben Daten
            if (lv != kNoWater) {
                const f32 lvM = lv * o.heightScale;
                if (land >= 0.5f) h = std::max(h, lvM + 1.1f + (land - 0.5f) * 6.4f);   // Land: schmaler Strand, dahinter über der Strandhöhe
                else h = std::min(h, lvM - 0.6f - (0.5f - land) * 6.f);              // Wasser: wird zur Mitte tiefer
            }
        }
        // Flüsse: Bett graben, Ufer und Talflanken zum Wasser hin absenken; der Spiegel kommt aus den
        // Flussdaten (fällt flussabwärts nie) – die Strömung zeigt immer talwärts
        f32 riverWl = kNoWater;
        if (rivers) {
            RiverNet::Hit rh;
            if (rivers->sample(lat, lon, RiverNet::kMaxReach, rh) && (S == 1 || rh.halfW * 2.f >= (f32)S * 0.75f)) {
                const f32 lvR = WorldData::exaggerate(std::max(rh.level, 0.f)) * o.heightScale;
                const f32 hw = rh.halfW;
                const f32 bankW = std::clamp((h - lvR) * 2.6f, 6.f, RiverNet::kMaxReach);   // Talflanke ~1:2,6
                if (rh.dist < hw) {
                    const f32 q = rh.dist / hw;
                    const f32 dep = std::max(1.3f, rh.depth * (1.f - 0.65f * q * q));   // in der Mitte am tiefsten
                    h = std::min(h, lvR - dep);
                    riverWl = lvR;
                    const f32 sp = rh.speed * (1.f - 0.5f * q * q);                       // am Rand langsamer
                    c.fx = rh.dirE * sp;
                    c.fz = -rh.dirN * sp;                                                  // Welt-z zeigt nach Süden
                } else if (rh.dist < hw + bankW) {
                    const f32 sIn = (rh.dist - hw) / bankW, sm = sIn * sIn * (3.f - 2.f * sIn);
                    // Uferkante wie am Meer: der Uferblock endet 10 % über dem Wasserspiegel (man steigt bequem heraus)
                    const f32 bank = std::floor(lvR + 0.5f) + 0.5f;
                    if (h > bank) h = bank + (h - bank) * sm;
                    else if (rh.dist < hw + 3.f) h = bank;   // Uferkante, damit das Wasser im Bett bleibt
                    c.riverBank = rh.dist < hw + 2.5f + 1.5f * gradientNoise(x / 9.0, z / 9.0);
                }
            }
        }
        c.top = (i32)std::floor(h / (f32)S);
        c.level = lv == kNoWater ? kNoWater : lv * o.heightScale;
        // Wasser überall, wo der Boden unter dem Wasserspiegel der Umgebung liegt (wie die alte
        // Landschaft: das Ufer entsteht, wo das Gelände die Wasserfläche schneidet)
        f32 wl = c.level;
        (void)wf;
        Pond pd;
        if (S <= 2 && pondAt(*W, o, x, z, &pd)) wl = std::max(wl, pd.waterY);
        if (riverWl != kNoWater) wl = wl == kNoWater ? riverWl : std::max(wl, riverWl);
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
        } else if (c.riverBank) {
            c.surf = n2 > 0.1f ? BGravel : BSand; c.sub = c.surf; c.subN = 2;   // Flussufer: Kies und Sand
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

void collectTrees(const Gen& g, i32 bx0, i32 bz0, std::vector<TreeSpec>& out) {
    const i32 x0 = bx0 - 1 - kTreeReach, z0 = bz0 - 1 - kTreeReach;
    const i32 x1 = bx0 + C + kTreeReach, z1 = bz0 + C + kTreeReach;
    for (i32 gz = (i32)std::floor((f32)z0 / kTreeCell); gz <= (i32)std::floor((f32)z1 / kTreeCell); ++gz)
        for (i32 gx = (i32)std::floor((f32)x0 / kTreeCell); gx <= (i32)std::floor((f32)x1 / kTreeCell); ++gx) {
            const u32 h = hash3(gx, gz, 0x7ee5u);
            const i32 tx = gx * kTreeCell + (i32)(u01(h >> 4) * kTreeCell), tz = gz * kTreeCell + (i32)(u01(h >> 9) * kTreeCell);
            if (tx < x0 || tx > x1 || tz < z0 || tz > z1) continue;
            const f32 r0 = u01(h);
            if (r0 > 0.92f) continue;   // schnell: die meisten Zellen fallen weg
            const Col c = g.column(tx, tz, 1, 0);
            if (c.wtop > c.top + 1) continue;
            if (ravineDepth(tx, tz) > 0.f || ravineDepth(tx + 3, tz) > 0.f || ravineDepth(tx - 3, tz) > 0.f || ravineDepth(tx, tz + 3) > 0.f || ravineDepth(tx, tz - 3) > 0.f) continue;   // nicht am Schluchtrand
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

bool VoxelWorld::rampMouth(i32 cx, i32 cz, glm::vec2& mouth, glm::vec2& dir) {
    constexpr i32 kE = 80;
    if (cvHash(cx, 0, cz, 91) > 0.55f) return false;
    mouth = { ((f32)cx + 0.2f + 0.6f * cvHash(cx, 1, cz, 93)) * (f32)kE, ((f32)cz + 0.2f + 0.6f * cvHash(cx, 2, cz, 95)) * (f32)kE };
    const f32 a = cvHash(cx, 3, cz, 97) * 6.2831853f;
    dir = { std::sin(a), std::cos(a) };
    return cvNoise2(mouth.x / 240.f, mouth.y / 240.f, 71) >= 0.42f;   // nur in Höhlengegenden
}

// ── Stollen: waagerecht in steile Hänge und Berge (je 96-m-Zelle höchstens einer) ──
VoxelWorld::Adit VoxelWorld::aditOf(i32 cx, i32 cz) const {
    struct Cache { f64 lat = 1e9, lon = 1e9; std::unordered_map<i64, Adit> map; };
    thread_local Cache cache;
    if (cache.lat != m_origin.lat0 || cache.lon != m_origin.lon0) { cache.map.clear(); cache.lat = m_origin.lat0; cache.lon = m_origin.lon0; }
    const i64 k = ((i64)cx << 32) ^ (i64)(u32)cz;
    if (auto it = cache.map.find(k); it != cache.map.end()) return it->second;
    Adit a;
    if (m_world && cvHash(cx, 7, cz, 101) < 0.45f) {
        constexpr f32 kA = (f32)kAditCell;
        const Gen g{ m_world, m_origin, m_coast, m_rivers };
        const f32 ex = ((f32)cx + 0.3f + 0.4f * cvHash(cx, 8, cz, 103)) * kA, ez = ((f32)cz + 0.3f + 0.4f * cvHash(cx, 9, cz, 105)) * kA;
        const i32 mx = (i32)std::floor(ex), mz = (i32)std::floor(ez);
        const Col c0 = g.column(mx, mz, 1, 0);
        if (c0.wtop <= c0.top + 1) {
            // bergauf: die Richtung (von acht), in der das Gelände auf 8 m am stärksten steigt
            int best = -1; i32 rise = 0;
            for (int d = 0; d < 8; ++d) {
                const f32 an = (f32)d * 0.785398f;
                const i32 t = g.column(mx + (i32)std::lround(std::sin(an) * 8.f), mz + (i32)std::lround(std::cos(an) * 8.f), 1, 0).top;
                if (t - c0.top > rise) { rise = t - c0.top; best = d; }
            }
            if (best >= 0 && rise >= 5) {
                const f32 an = (f32)best * 0.785398f;
                a.ux = std::sin(an); a.uz = std::cos(an);
                // vor dem Mund frei (man kommt von unten heran)
                const i32 tb = g.column(mx - (i32)std::lround(a.ux * 2.f), mz - (i32)std::lround(a.uz * 2.f), 1, 0).top;
                if (tb <= c0.top + 1) {
                    a.has = true; a.ex = (f32)mx + 0.5f; a.ez = (f32)mz + 0.5f; a.floorY = c0.top + 1;
                    // Länge: in der eigenen Zelle bleiben (bis 34 m)
                    f32 len = 34.f;
                    const f32 x0 = (f32)cx * kA + 2.f, x1 = (f32)(cx + 1) * kA - 2.f, z0 = (f32)cz * kA + 2.f, z1 = (f32)(cz + 1) * kA - 2.f;
                    for (f32 l = 0.f; l <= 34.f; l += 1.f) {
                        const f32 px = a.ex + a.ux * l, pz = a.ez + a.uz * l;
                        if (px < x0 + 3.f || px > x1 - 3.f || pz < z0 + 3.f || pz > z1 - 3.f) { len = l - 1.f; break; }
                    }
                    a.len = std::max(len, 8.f);
                }
            }
        }
    }
    cache.map.emplace(k, a);
    return a;
}

// ── Große Höhlen (Hallen): Kuppel mit Tropfsteinen, begehbarer Boden, Eingangstunnel bergab ──
VoxelWorld::Cavern VoxelWorld::cavernOf(i32 cx, i32 cz, int layer) const {
    struct Cache { f64 lat = 1e9, lon = 1e9; std::unordered_map<i64, Cavern> map; };
    thread_local Cache cache;
    if (cache.lat != m_origin.lat0 || cache.lon != m_origin.lon0) { cache.map.clear(); cache.lat = m_origin.lat0; cache.lon = m_origin.lon0; }
    const i64 k = (((i64)cx << 32) ^ (i64)(u32)cz) * 2 + layer;
    if (auto it = cache.map.find(k); it != cache.map.end()) return it->second;
    Cavern v;
    const u32 ls = layer ? 400u : 0u;   // kleine Höhlen: eigene Zufallszahlen
    if (m_world && cvHash(cx, 11, cz, 201 + ls) < (layer ? 0.45f : 0.55f)) {
        const f32 kC = (f32)(layer ? kCavernCellSmall : kCavernCell);
        const Gen g{ m_world, m_origin, m_coast, m_rivers };
        v.x = ((f32)cx + 0.4f + 0.2f * cvHash(cx, 12, cz, 203 + ls)) * kC;
        v.z = ((f32)cz + 0.4f + 0.2f * cvHash(cx, 13, cz, 205 + ls)) * kC;
        const Col c0 = g.column((i32)std::floor(v.x), (i32)std::floor(v.z), 1, 0);
        if (c0.wtop <= c0.top + 1) {   // nicht unter Meer und Seen
            if (layer == 0) {   // große Halle
                v.R = 20.f + 12.f * cvHash(cx, 14, cz, 207);
                v.H = 8.f + 12.f * cvHash(cx, 15, cz, 209);
                v.floorY = c0.top - (i32)(26.f + 8.f * cvHash(cx, 16, cz, 211));
            } else {            // kleine Höhle tief unten, mit langem Gang hinauf
                v.R = 7.f + 5.f * cvHash(cx, 14, cz, 207 + ls);
                v.H = 3.f + 4.f * cvHash(cx, 15, cz, 209 + ls);
                v.floorY = c0.top - (i32)(34.f + 12.f * cvHash(cx, 16, cz, 211 + ls));
            }
            // Eingang: dorthin, wo das Gelände am tiefsten liegt (am Hang kommt der Tunnel seitlich heraus)
            i32 low = INT_MAX; int best = 0;
            for (int d = 0; d < 8; ++d) {
                const f32 an = (f32)d * 0.785398f;
                const i32 t = g.column((i32)std::floor(v.x + std::sin(an) * 45.f), (i32)std::floor(v.z + std::cos(an) * 45.f), 1, 0).top;
                if (t < low) { low = t; best = d; }
            }
            v.ea = (f32)best * 0.785398f + (cvHash(cx, 17, cz, 213 + ls) - 0.5f) * 0.5f;
            v.has = true;
        }
    }
    cache.map.emplace(k, v);
    return v;
}

// 0: Fels, 1: Luft der Halle, 2: Luft des Eingangstunnels
int VoxelWorld::cavernAt(i32 x, i32 y, i32 z, i32 top) const {
    if (const int a = cavernAtL(x, y, z, top, 0)) return a;
    return cavernAtL(x, y, z, top, 1);
}

int VoxelWorld::cavernAtL(i32 x, i32 y, i32 z, i32 top, int layer) const {
    const f32 cs = (f32)(layer ? kCavernCellSmall : kCavernCell);
    const Cavern v = cavernOf((i32)std::floor((f32)x / cs), (i32)std::floor((f32)z / cs), layer);
    if (!v.has) return 0;
    const f32 fx = (f32)x + 0.5f, fz = (f32)z + 0.5f;
    const f32 dx = fx - v.x, dz = fz - v.z;
    const f32 d = std::sqrt(dx * dx + dz * dz);
    // Boden: sanft gewellt (höchstens ein Block Unterschied zum Nachbarn)
    const i32 floorH = v.floorY + (i32)std::lround(3.f * (cvNoise2(fx / 17.f, fz / 17.f, 221) - 0.5f) * 2.f);
    // Halle: unregelmäßiger Rand, Kuppeldecke mit Tropfsteinen, Säulen und Stalagmiten
    const f32 ang = std::atan2(dx, dz);
    const f32 R = v.R * (0.78f + 0.44f * cvNoise2(std::cos(ang) * 2.2f + 9.f, std::sin(ang) * 2.2f + 9.f, 223));
    if (d < R) {
        // Lavabecken (nur in großen Hallen): Boden einen Block tiefer, darin glühende Lava
        if (v.R > 15.f && d < R * 0.8f && cvNoise2(fx / 9.f, fz / 9.f, 241) > 0.70f) {
            if (y == floorH - 1) return 3;
            if (y < floorH - 1) return 0;
        }
        if (y < floorH) return 0;
        const f32 dome = std::sqrt(std::max(0.f, 1.f - (d / R) * (d / R)));
        i32 ceil = v.floorY + 4 + (i32)(v.H * dome * (0.75f + 0.5f * cvNoise2(fx / 11.f, fz / 11.f, 225)));
        ceil = std::min(ceil, top - 4);   // mindestens vier Blöcke Fels darüber
        // Säulen: dicke Tropfsteinsäulen vom Boden bis zur Decke
        if (cvNoise2(fx / 7.f, fz / 7.f, 227) > 0.84f && d < R * 0.85f) return 0;
        const f32 h = cvHash(x, 21, z, 229);
        // Tropfsteine an der Decke (in Gruppen), Stalagmiten am Boden
        const f32 grp = cvNoise2(fx / 9.f, fz / 9.f, 231);
        if (h < 0.22f * grp) { const i32 len = 1 + (i32)(h / std::max(0.22f * grp, 0.001f) * 6.f); if (y >= ceil - len) return 0; }
        else if (h > 1.f - 0.06f * grp) { const i32 len = 1 + (i32)((1.f - h) / std::max(0.06f * grp, 0.001f) * 3.f); if (y < floorH + len) return 0; }
        return y < ceil ? 1 : 0;
    }
    // Eingangstunnel: vom Rand der Halle schräg hinauf, bis er an der Oberfläche herauskommt
    const f32 ux = std::sin(v.ea), uz = std::cos(v.ea);
    const f32 along = dx * ux + dz * uz - v.R * 0.7f, perp = std::abs(dx * uz - dz * ux);
    if (along < 0.f || along > 90.f) return 0;
    const f32 w = 1.7f + 0.4f * std::sin(along * 0.3f);
    if (perp > w) return 0;
    const i32 tf = v.floorY + (i32)std::floor(along * 0.6f);   // Boden steigt um 0,6 je Block
    return (y >= tf && y <= tf + 2 && y <= top) ? 2 : 0;
}

bool VoxelWorld::caveAirRaw(i32 x, i32 y, i32 z, i32 top) const {
    if (y > top) return false;
    if (caveRaw(x, y, z, top)) return true;
    // Stollen (nur die eigene Zelle: er bleibt darin)
    const Adit a = aditOf((i32)std::floor((f32)x / (f32)kAditCell), (i32)std::floor((f32)z / (f32)kAditCell));
    if (!a.has || y < a.floorY || y > a.floorY + 3) return false;
    const f32 rx = (f32)x + 0.5f - a.ex, rz = (f32)z + 0.5f - a.ez;
    const f32 along = rx * a.ux + rz * a.uz, perp = std::abs(rx * a.uz - rz * a.ux);
    if (along < -2.f || along > a.len) return false;
    const bool hall = along > a.len - 6.f;   // am Ende eine kleine Halle
    if (perp > (hall ? 3.2f : 1.4f)) return false;
    return y <= a.floorY + (hall ? 3 : 2);
}

// Höhlenluft mit Sicherheit: in jeder Säule höchstens 3 Blöcke Luft übereinander (der Rest ist Boden).
// Wer seitlich in einen Nachbarraum tritt, fällt so höchstens einen Block und kommt immer wieder hinauf.
bool VoxelWorld::caveAir(i32 x, i32 y, i32 z, i32 top) const {
    if (y > top) return false;
    if (top - y < 18) { const f32 rd = ravineDepth(x, z); if (rd >= 1.f && (f32)(top - y) < std::floor(rd)) return true; }   // Schlucht
    if (const int cv = cavernAt(x, y, z, top)) return cv != 3;   // Hallen: begehbarer Boden, hohe Decke (ohne Begrenzung); Lava ist keine Luft
    if (!caveAirRaw(x, y, z, top)) return false;
    for (i32 k = 1; k <= 3; ++k) if (!caveAirRaw(x, y + k, z, top)) return true;
    return false;
}

f32 VoxelWorld::ravineAt(i32 x, i32 z) { return ravineDepth(x, z); }

i32 VoxelWorld::caveFloor(i32 x, i32 z, i32 top) const {
    for (i32 y = top - 2; y > top - 54; --y)
        if (caveAir(x, y, z, top) && caveAir(x, y + 1, z, top) && !caveAir(x, y - 1, z, top)) return y;   // Boden: y-1
    return INT_MIN;
}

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
    loadEdits();
    const u32 hw = std::max(2u, std::thread::hardware_concurrency());
    const u32 n = std::clamp(hw - 1u, 2u, 6u);
    for (u32 i = 0; i < n; ++i) m_threads.emplace_back([this] { worker(); });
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
void VoxelWorld::refine(i32 L, i32 cx, i32 cz, const glm::vec3& f, f32 hMin, f32 hMax, std::vector<u64>& out) {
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
    // Flughöhe zählt erst hoch oben (sonst wechselt beim Fliegen ständig die Detailstufe und die Terrassen springen)
    const f32 dy = (hMin <= hMax && lod3d) ? std::max({ hMin - f.y, 0.f, f.y - hMax }) : std::max(0.f, m_alt - 250.f) * 0.6f;
    const f32 d = std::sqrt(dx * dx + dz * dz + dy * dy);
    if (d > m_maxDist) return;
    // Teilungsabstand je Stufe: Ring jeder Stufe mindestens 1,5 Chunks breit
    f32 D = m_lod0;
    for (i32 l = 2; l <= L; ++l) D = std::max(2.5f * (f32)(C << l), D + 1.5f * (f32)(C << l));
    // Hysterese: ein schon verfeinertes Stück bleibt fein, bis es deutlich weiter weg ist
    const u64 k0 = key(L, cx, cz);
    const f32 thr = m_refined.count(k0) ? D * 1.3f : D;
    if (L > 0 && d < thr) {
        m_refinedNext.insert(k0);
        for (i32 k = 0; k < 4; ++k) refine(L - 1, cx * 2 + (k & 1), cz * 2 + (k >> 1), f, hMin, hMax, out);
        return;
    }
    out.push_back(key(L, cx, cz));
}

void VoxelWorld::computeDesired(const glm::vec3& focus) {
    const glm::vec2 f(focus.x, focus.z);
    {
        // Flughöhe über Grund – nur in groben Stufen und mit Hysterese übernehmen: sonst ändert jeder Hügel
        // unter einem die Höhe, alle Stücke wechseln gleichzeitig die Detailstufe und die Landschaft
        // sieht beim Fliegen alle paar Meter anders aus
        const i32 gt = groundTop((i32)std::floor(focus.x), (i32)std::floor(focus.z));
        const f32 alt = std::max(0.f, focus.y - (f32)(gt + 1) - 30.f);
        const f32 q = 150.f;
        const f32 stepAlt = std::floor(alt / q) * q;
        if (stepAlt > m_alt + 0.5f || alt < m_alt - 0.35f * q) m_alt = stepAlt;
    }
    std::vector<u64> want;
    const f32 top = (f32)(C << kMaxLevel);
    const i32 r = (i32)std::ceil(m_maxDist / top) + 1;
    const i32 fx = (i32)std::floor(f.x / top), fz = (i32)std::floor(f.y / top);
    for (i32 z = fz - r; z <= fz + r; ++z)
        for (i32 x = fx - r; x <= fx + r; ++x) refine(kMaxLevel, x, z, focus, 1.f, 0.f, want);   // ohne Höhe: hMin > hMax
    m_refined.swap(m_refinedNext);
    m_refinedNext.clear();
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
        if (!found) {   // sonst feinere Nachfahren, die schon da sind (bis drei Stufen tiefer, lückenlos)
            const i32 L0 = (i32)(k >> 58);
            const i32 ccx = (i32)((k >> 29) & 0x1FFFFFFF) - (1 << 27), ccz = (i32)(k & 0x1FFFFFFF) - (1 << 27);
            // deckt (L, x, z) sein Gebiet mit fertigen Stücken ab? Dann diese zeichnen
            std::function<bool(i32, i32, i32, i32, bool)> cover = [&](i32 L, i32 x, i32 z, i32 depth, bool draw) -> bool {
                const u64 ck = key(L, x, z);
                auto cit = m_chunks.find(ck);
                if (cit != m_chunks.end() && cit->second.ready) {
                    if (draw && !used[ck]) { cit->second.lastUsed = m_clock; used[ck] = true; m_drawList.push_back(ck); tris += cit->second.mesh.tris; }
                    return true;
                }
                if (L == 0 || depth == 0) return false;
                for (i32 q = 0; q < 4; ++q) if (!cover(L - 1, x * 2 + (q & 1), z * 2 + (q >> 1), depth - 1, false)) return false;
                if (draw) for (i32 q = 0; q < 4; ++q) cover(L - 1, x * 2 + (q & 1), z * 2 + (q >> 1), depth - 1, true);
                return true;
            };
            if (L0 > 0 && cover(L0, ccx, ccz, 3, false)) { cover(L0, ccx, ccz, 3, true); found = true; }
            if (!found) {
                // nichts Feineres vollständig da: das nächste fertige gröbere Stück trotzdem (kurze Kante statt Loch)
                i32 L = L0, x = ccx, z = ccz;
                while (L < kMaxLevel && !found) {
                    ++L; x = fdiv(x, 2); z = fdiv(z, 2);
                    const u64 pk = key(L, x, z);
                    auto pit = m_chunks.find(pk);
                    if (pit != m_chunks.end() && pit->second.ready) {
                        pit->second.lastUsed = m_clock;
                        if (!used[pk]) { used[pk] = true; m_drawList.push_back(pk); tris += pit->second.mesh.tris; }
                        found = true;
                    }
                }
                if (!found && L0 > 0)   // zuletzt: was an Kindern da ist
                    for (i32 q = 0; q < 4; ++q) cover(L0 - 1, ccx * 2 + (q & 1), ccz * 2 + (q >> 1), 2, true);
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
    Built out;
    out.L = job.L; out.cx = job.cx; out.cz = job.cz; out.version = job.version;
    const i32 L = job.L, S = 1 << L;
    const Gen g{ m_world, m_origin, m_coast, m_rivers };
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
    std::vector<TreeSpec> trees;
    if (L == 0) {
        collectTrees(g, bx0, bz0, trees);
        if (!trees.empty()) ymax += kTreeTall;
        for (const EditPt& e : job.edits) { ymin = std::min(ymin, e.y); ymax = std::max(ymax, e.y); }
    }
    if (L == 0) ymin -= 54;   // Platz für Höhlen unter der Oberfläche
    ymin -= 1;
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
                if (y <= c.top) {
                    b = y == c.top ? c.surf : (y > c.top - c.subN ? c.sub : c.rock);
                    if (L == 0 && c.wtop <= c.top + 1) {
                        const int cav = cavernAt(bx0 + lx, y, bz0 + lz, c.top);
                        if (cav == 3) b = BLava;
                        else if (cav || caveAir(bx0 + lx, y, bz0 + lz, c.top)) b = BAir;   // Höhle
                        else if (y < c.top - 3 && cavernAt(bx0 + lx, y + 1, bz0 + lz, c.top) == 1) {   // Boden einer Halle: Fels, stellenweise Moos
                            b = cvNoise2((f32)(bx0 + lx) / 6.f, (f32)(bz0 + lz) / 6.f, 233) > 0.62f ? BStoneMoss : c.rock;
                        }
                        else if (y > c.top - c.subN - 1) {   // Erde am Rand eines Höhleneingangs: Fels, wie ein Höhlenmaul
                            static const i32 kN[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
                            for (const auto& nd : kN) {
                                const i32 nx = lx + nd[0], nz = lz + nd[1];
                                if (nx < -1 || nx > C || nz < -1 || nz > C) continue;
                                const Col& nc = cols[(size_t)(nz + 1) * CP + (nx + 1)];
                                if (y <= nc.top && caveAir(bx0 + nx, y, bz0 + nz, nc.top)) { b = c.rock; break; }
                            }
                            if (b != c.rock && y - 1 >= ymin && caveAir(bx0 + lx, y - 1, bz0 + lz, c.top)) b = c.rock;
                        }
                    }
                }
                else if (y < c.wtop) b = BWater;
                else if (c.canopyH > 0 && y <= c.top + c.canopyH) {
                    b = (L == 1 && y <= c.top + std::max(1, c.canopyH / 3)) ? BLogOak : c.canopyLeaf;
                }
                vol->at(lx, y, lz) = b;
            }
        }
    if (L == 0) {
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
        // Himmelslicht: Flächen unter der Oberfläche (Höhlen) werden mit der Tiefe dunkel
        u8 skyL = 63;
        if (L == 0 && !water) {
            const i32 qx = std::clamp(q.x, -1, C), qz = std::clamp(q.z, -1, C);
            i32 depth = cols[(size_t)(qz + 1) * CP + (qx + 1)].top - q.y;
            if (depth > 0) { const f32 rd = ravineDepth(bx0 + qx, bz0 + qz); if (rd >= 1.f) depth = std::max(0, depth - (i32)std::floor(rd) - 1) + (i32)(rd * 0.12f); }   // Schlucht: offen zum Himmel
            if (depth > 0) skyL = (u8)std::clamp((int)std::lround(63.f * (1.f - (f32)depth / 6.f)), 0, 63);
        }
        // Bodenflecken weich einblenden: an jeder Ecke der Oberseite zur mittleren Farbe der Böden ringsum
        // tönen (zwei Blöcke weit, innen stärker gewichtet) – am Rand eines Flecks die Farbe der Umgebung,
        // nach innen die eigene
        glm::vec3 blend[4] = { glm::vec3(1.f), glm::vec3(1.f), glm::vec3(1.f), glm::vec3(1.f) };
        if (top && !water && !skirt && y == col.top && !m_layerCol.empty() && !isLeaf(b) && b < BCount) {
            auto colorOf = [&](u8 blk, const Col& cc) {
                const BlockInfo& bb = kBlocks[blk];
                glm::vec3 m = bb.top < m_layerCol.size() ? m_layerCol[bb.top] : glm::vec3(0.5f);
                if (bb.flags & FTint) m *= cc.tint;
                return m;
            };
            const glm::vec3 own = glm::max(colorOf(b, col), glm::vec3(0.02f));
            const i32 cxs[4] = { 0, 1, 1, 0 }, czs[4] = { 0, 0, 1, 1 };   // Ecken wie unten (U = x, V = z)
            for (i32 k = 0; k < 4; ++k) {
                glm::vec3 acc(0.f); f32 wsum = 0.f; bool diff = false;
                for (i32 dz = -2; dz <= 1; ++dz)
                    for (i32 dx = -2; dx <= 1; ++dx) {
                        const i32 nx = lx + cxs[k] + dx, nz = lz + czs[k] + dz;
                        if (nx < -1 || nx > C || nz < -1 || nz > C) continue;
                        const Col& nc = cols[(size_t)(nz + 1) * CP + (nx + 1)];
                        const bool inner = dx >= -1 && dx <= 0 && dz >= -1 && dz <= 0;
                        const f32 w = inner ? 1.f : 0.35f;
                        glm::vec3 r(1.f);
                        if (nc.surf != b && std::abs(nc.top - y) <= 1 && nc.wtop <= nc.top + 1) {
                            r = glm::clamp(colorOf(nc.surf, nc) / own, glm::vec3(0.5f), glm::vec3(1.9f));
                            diff = true;
                        }
                        acc += r * w; wsum += w;
                    }
                if (diff && wsum > 0.f) blend[k] = acc / wsum;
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
            v.tint = packTintSky(top ? glm::min(tint * blend[k], glm::vec3(1.99f)) : tint, ao[k], skyL);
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
                v.tint = packTintSky(glm::vec3(1.f), 1.f, 63);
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
                    v.tint = packTintSky(glm::vec3(1.f), 1.f, 63);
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
                            f32 fxs = 0.f, fzs = 0.f;   // Strömung: Mittel der Wassersäulen an der Ecke (keine Nähte)
                            for (i32 q = 0; q < 4; ++q) {
                                const i32 sx = std::clamp(lx + cx - 1 + (q & 1), -1, C), sz = std::clamp(lz + cz - 1 + (q >> 1), -1, C);
                                const f32 dq = colDepth(sx, sz);
                                if (dq > 0.f) {
                                    dsum += dq; ++nw;
                                    const Col& cq = cols[(size_t)(sz + 1) * CP + (sx + 1)];
                                    fxs += cq.fx; fzs += cq.fz;
                                } else land = true;
                            }
                            dsum = land ? 0.25f * 4.f : (nw ? dsum / (f32)nw * 4.f : 0.f);
                            WaterVertex wv{};
                            wv.x = (f32)(bx0 + lx + cx) * fS; wv.y = wy; wv.z = (f32)(bz0 + lz + cz) * fS;
                            wv.depth = dsum * 0.25f; wv.pad = 0.f;
                            wv.fx = nw ? fxs / (f32)nw : 0.f; wv.fz = nw ? fzs / (f32)nw : 0.f;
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
                    if (b == BLava && nb == BLava) continue;   // innen zwischen Lava keine Flächen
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
                const Col& nw = cols[(size_t)(lz) * CP + (lx)];                       // Nachbar nordwestlich
                (void)topY;
                const f32 dh = (f32)(c.top - nw.top);   // Stufe zum Nachbarn (gleiche Steigung bei jeder Blockgröße)
                col *= std::clamp(1.f + dh * 0.08f, 0.72f, 1.25f);
                const glm::uvec3 u = glm::uvec3(glm::clamp(col, 0.f, 1.f) * 255.f + 0.5f);
                out.top[(size_t)lz * C + lx] = u.x | (u.y << 8) | (u.z << 16) | 0xFF000000u;
            }
    }
    out.mn = mn; out.mx = mx;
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
    const Gen g{ m_world, m_origin, m_coast, m_rivers };
    const Col c = g.column(x, z, 1, 0);
    return c.top;
}

VoxelWorld::Surface VoxelWorld::surfaceAt(i32 x, i32 z) const {
    Surface r;
    if (!m_world) return r;
    const Gen g{ m_world, m_origin, m_coast, m_rivers };
    const Col c = g.column(x, z, 1, 0);
    r.top = c.top;
    r.water = c.wtop > c.top + 1;
    r.surf = c.surf;
    r.forest = c.fc;
    r.desert = c.desert;
    return r;
}

void VoxelWorld::debugColumn(i32 x, i32 z) const {
    const Gen g{ m_world, m_origin, m_coast, m_rivers };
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
    const Gen g{ m_world, m_origin, m_coast, m_rivers };
    const Col c = g.column(x, z, 1, 0);
    if (y <= c.top) return (c.wtop <= c.top + 1 && caveAir(x, y, z, c.top)) ? BAir : BStone;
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
