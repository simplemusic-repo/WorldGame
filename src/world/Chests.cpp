#include "world/Chests.h"
#include "character/BlockFigure.h"   // FigVertex: gleiche Vertexform und derselbe Shader wie Figuren und Tiere
#include "voxel/VoxelWorld.h"
#include "voxel/Blocks.h"
#include "terrain/TerrainTile.h"     // WorldOrigin
#include "renderer/Texture.h"
#include "renderer/Shaders.h"
#include "sky/Clouds.h"
#include "game/Gear.h"

#include <SDL.h>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>

namespace wg {

namespace {

constexpr f32 kAW = 2048.f, kAH = 2048.f;   // Atlasgröße (unten frei)
constexpr f32 kD = 0.40f;                   // halbe Tiefe
constexpr f32 kH = 0.82f;                   // Höhe
constexpr f32 kHb = 0.62f;                  // ab hier Deckel (gewölbt, oben abgeschrägt)
constexpr f32 kC = 0.10f;                   // Einzug der Abschrägung oben
constexpr f32 kCell = 64.f;                 // Zellgröße der Verteilung (m)
constexpr f32 kGenR = 170.f, kDropR = 280.f;
inline f32 halfW(bool wide) { return wide ? 0.93f : 0.43f; }

struct Tile { f32 x0, y0, x1, y1; };   // Pixel im Atlas
Tile cell(int col, int row, int w = 1) { return { (f32)col * 128.f, (f32)row * 128.f, (f32)(col + w) * 128.f, (f32)(row + 1) * 128.f }; }
Tile prop(int i) { return { (f32)i * 128.f, 1024.f, (f32)(i + 1) * 128.f, 1152.f }; }
enum Prop : int { PInterior, PWood, PIron, PStone, PBark, PLogEnd, PEmber, PFlameO, PFlameY, PFlameW, PSoot };
glm::vec2 uv(const Tile& t, f32 s, f32 v) {
    const f32 in = 1.5f;
    return { (t.x0 + in + (t.x1 - t.x0 - 2.f * in) * s) / kAW, (t.y0 + in + (t.y1 - t.y0 - 2.f * in) * v) / kAH };
}

void quad(std::vector<FigVertex>& v, const glm::vec3* p, const glm::vec2* t) {
    const glm::vec3 n = glm::normalize(glm::cross(p[1] - p[0], p[3] - p[0]));
    for (int k = 0; k < 4; ++k) v.push_back({ p[k].x, p[k].y, p[k].z, n.x, n.y, n.z, t[k].x, t[k].y });
}
// Quader (alle Seiten dasselbe Feld), mit Lage-Matrix m
void boxM(std::vector<FigVertex>& v, const glm::mat4& m, glm::vec3 a, glm::vec3 b, const Tile& t) {
    auto P = [&](f32 x, f32 y, f32 z) { return glm::vec3(m * glm::vec4(x, y, z, 1.f)); };
    const glm::vec2 q[4] = { uv(t, 0, 0), uv(t, 1, 0), uv(t, 1, 1), uv(t, 0, 1) };
    const glm::vec3 f[6][4] = {
        { P(b.x, b.y, b.z), P(b.x, b.y, a.z), P(b.x, a.y, a.z), P(b.x, a.y, b.z) },
        { P(a.x, b.y, a.z), P(a.x, b.y, b.z), P(a.x, a.y, b.z), P(a.x, a.y, a.z) },
        { P(a.x, b.y, a.z), P(b.x, b.y, a.z), P(b.x, b.y, b.z), P(a.x, b.y, b.z) },
        { P(a.x, a.y, b.z), P(b.x, a.y, b.z), P(b.x, a.y, a.z), P(a.x, a.y, a.z) },
        { P(a.x, b.y, b.z), P(b.x, b.y, b.z), P(b.x, a.y, b.z), P(a.x, a.y, b.z) },
        { P(b.x, b.y, a.z), P(a.x, b.y, a.z), P(a.x, a.y, a.z), P(b.x, a.y, a.z) } };
    for (const auto& fc : f) quad(v, fc, q);
}

// Kiste: Vorderseite +z, Mitte unten im Ursprung. Rumpf bis kHb, darüber der Deckel
// (Deckel in eigenen Koordinaten: Scharnier hinten oben am Rumpf im Ursprung)
void buildChest(bool wide, int mat, std::vector<FigVertex>& body, std::vector<FigVertex>& lid) {
    const f32 w = halfW(wide), d = kD, ti = d - kC;
    Tile front, top, back, sideL, sideR, bottom;
    if (!wide) {
        front = cell(0, mat); top = cell(1, mat); back = cell(2, mat); sideL = cell(3, mat); sideR = cell(4, mat); bottom = cell(5, mat);
    } else {
        front = cell(8, mat, 2); top = cell(10, mat, 2); back = cell(12, mat, 2); sideL = sideR = cell(14, mat); bottom = cell(15, mat);
    }
    const f32 vb = (kH - kHb) / kH;   // Bildzeile, an der der Deckel beginnt
    const glm::vec3 hinge(0.f, kHb, -d);
    auto Q = [&](std::vector<FigVertex>& out, bool isLid, glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 e, const Tile& t,
                 glm::vec2 ta, glm::vec2 tb, glm::vec2 tc, glm::vec2 te) {
        if (isLid) { a -= hinge; b -= hinge; c -= hinge; e -= hinge; }
        const glm::vec3 p[4] = { a, b, c, e };
        const glm::vec2 q[4] = { uv(t, ta.x, ta.y), uv(t, tb.x, tb.y), uv(t, tc.x, tc.y), uv(t, te.x, te.y) };
        quad(out, p, q);
    };
    // Rumpf
    Q(body, false, { -w, kHb, d }, { w, kHb, d }, { w, 0.f, d }, { -w, 0.f, d }, front, { 0, vb }, { 1, vb }, { 1, 1 }, { 0, 1 });
    Q(body, false, { w, kHb, -d }, { -w, kHb, -d }, { -w, 0.f, -d }, { w, 0.f, -d }, back, { 0, vb }, { 1, vb }, { 1, 1 }, { 0, 1 });
    Q(body, false, { -w, 0.f, d }, { w, 0.f, d }, { w, 0.f, -d }, { -w, 0.f, -d }, bottom, { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 });
    Q(body, false, { w, kHb, d }, { w, kHb, -d }, { w, 0.f, -d }, { w, 0.f, d }, sideR, { 0, vb }, { 1, vb }, { 1, 1 }, { 0, 1 });
    Q(body, false, { -w, kHb, -d }, { -w, kHb, d }, { -w, 0.f, d }, { -w, 0.f, -d }, sideL, { 0, vb }, { 1, vb }, { 1, 1 }, { 0, 1 });
    // Inneres (offen sichtbar): dunkler Boden knapp unter dem Rand, Innenwände
    const f32 iw = w - 0.05f, idp = d - 0.05f, iy = kHb - 0.30f;
    const Tile in = prop(PInterior);
    Q(body, false, { -iw, iy, -idp }, { iw, iy, -idp }, { iw, iy, idp }, { -iw, iy, idp }, in, { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 });
    Q(body, false, { -iw, kHb, -idp }, { iw, kHb, -idp }, { iw, iy, -idp }, { -iw, iy, -idp }, in, { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 });
    Q(body, false, { iw, kHb, idp }, { -iw, kHb, idp }, { -iw, iy, idp }, { iw, iy, idp }, in, { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 });
    Q(body, false, { -iw, kHb, idp }, { -iw, kHb, -idp }, { -iw, iy, -idp }, { -iw, iy, idp }, in, { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 });
    Q(body, false, { iw, kHb, -idp }, { iw, kHb, idp }, { iw, iy, idp }, { iw, iy, -idp }, in, { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 });
    // Rand oben (Dicke der Wände)
    Q(body, false, { -w, kHb, idp }, { w, kHb, idp }, { w, kHb, d }, { -w, kHb, d }, in, { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 });
    Q(body, false, { -w, kHb, -d }, { w, kHb, -d }, { w, kHb, -idp }, { -w, kHb, -idp }, in, { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 });
    // Deckel: vorn und hinten abgeschrägt, oben flach, Seiten mit gemaltem Profil, Unterseite dunkel
    const f32 s0 = kC / (2.f * d), s1 = 1.f - s0;
    Q(lid, true, { -w, kH, ti }, { w, kH, ti }, { w, kHb, d }, { -w, kHb, d }, front, { 0, 0 }, { 1, 0 }, { 1, vb }, { 0, vb });
    Q(lid, true, { w, kH, -ti }, { -w, kH, -ti }, { -w, kHb, -d }, { w, kHb, -d }, back, { 0, 0 }, { 1, 0 }, { 1, vb }, { 0, vb });
    Q(lid, true, { -w, kH, -ti }, { w, kH, -ti }, { w, kH, ti }, { -w, kH, ti }, top, { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 });
    Q(lid, true, { w, kH, ti }, { w, kH, -ti }, { w, kHb, -d }, { w, kHb, d }, sideR, { s0, 0 }, { s1, 0 }, { 1, vb }, { 0, vb });
    Q(lid, true, { -w, kH, -ti }, { -w, kH, ti }, { -w, kHb, d }, { -w, kHb, -d }, sideL, { s0, 0 }, { s1, 0 }, { 1, vb }, { 0, vb });
    Q(lid, true, { -w, kHb, d }, { w, kHb, d }, { w, kHb, -d }, { -w, kHb, -d }, bottom, { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 });   // Innenseite des Deckels
}

inline glm::mat4 modelOf(const glm::vec3& p, f32 yaw) {
    return glm::rotate(glm::translate(glm::mat4(1.f), p), yaw, glm::vec3(0, 1, 0));
}
inline u32 hashU(i64 a, i64 b, u32 salt) {
    u64 h = (u64)a * 0x9E3779B97F4A7C15ull ^ ((u64)b + 0x632BE59BD9B4E019ull) * 0xC2B2AE3D27D4EB4Full ^ (u64)salt * 0x165667B19E3779F9ull;
    h ^= h >> 29; h *= 0xBF58476D1CE4E5B9ull; h ^= h >> 32;
    return (u32)h;
}
inline u32 xs(u32& s) { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
inline f32 rnd(u32& s) { return (f32)(xs(s) & 0xFFFFFF) / 16777216.f; }
inline i64 cellKey(i32 cx, i32 cz) { return ((i64)cx << 32) ^ (i64)(u32)cz; }

std::string prefFile(const char* name) {
    char* base = SDL_GetPrefPath("WorldGame", "WorldGame");
    std::string p = base ? std::string(base) + name : std::string(name);
    if (base) SDL_free(base);
    return p;
}

// Seltenheit der Kisten (1 = einfachste): Holz, Strandgut, Eisen, Stein, Kupfer, Silber, Gold, Kristall
// Index: Material (Holz, Eisen, Stein, Gold, Silber, Kupfer, Kristall, Strandgut) → Rang 0 … 7
constexpr int kTier[Chests::kMaterials] = { 0, 2, 3, 6, 5, 4, 7, 1 };

// Material nach Ort: an der Oberfläche meist Holz (am Strand Strandgut), in Höhlen öfter Stein, Eisen und Edleres
int pickMaterial(u32& r, bool cave, bool sand) {
    if (!cave && sand && rnd(r) < 0.7f) return Chests::Beach;
    // je seltener (höherer Rang), desto weniger oft; in Höhlen etwas mehr Seltenes
    static const int kByTier[8] = { Chests::Wood, Chests::Beach, Chests::Iron, Chests::Stone, Chests::Copper, Chests::Silver, Chests::Gold, Chests::Crystal };
    static const f32 kSurf[8] = { 42, 6, 18, 13, 9, 6, 4, 2 };
    static const f32 kCave[8] = { 16, 4, 20, 18, 14, 11, 9, 8 };
    const f32* w = cave ? kCave : kSurf;
    f32 sum = 0.f; for (int i = 0; i < 8; ++i) sum += w[i];
    f32 x = rnd(r) * sum;
    for (int i = 0; i < 8; ++i) { if ((x -= w[i]) < 0.f) return kByTier[i]; }
    return Chests::Wood;
}

} // namespace

Chests::~Chests() { release(); }

void Chests::release() {
    auto kill = [](Mesh& m) { if (bgfx::isValid(m.vb)) bgfx::destroy(m.vb); m.vb = BGFX_INVALID_HANDLE; m.quads = 0; };
    for (auto& row : m_body) for (Mesh& m : row) kill(m);
    for (auto& row : m_lid) for (Mesh& m : row) kill(m);
    kill(m_torchWall); kill(m_torchStand); kill(m_fireBase);
    for (Mesh& m : m_flame) kill(m);
    if (bgfx::isValid(m_ib)) bgfx::destroy(m_ib);
    if (bgfx::isValid(m_tex)) bgfx::destroy(m_tex);
    if (bgfx::isValid(m_sampler)) bgfx::destroy(m_sampler);
    m_ib = BGFX_INVALID_HANDLE; m_tex = BGFX_INVALID_HANDLE; m_sampler = BGFX_INVALID_HANDLE;
}

bool Chests::init(const std::string& atlasFile) {
    release();
    std::vector<u8> img; int w = 0, h = 0;
    if (!loadImageFilled(atlasFile, 0, 0, 0, 0, img, w, h)) return false;
    m_tex = createTextureRGBA(std::move(img), w, h, BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
    m_sampler = bgfx::createUniform("s_skin", bgfx::UniformType::Sampler);
    auto upload = [](Mesh& m, const std::vector<FigVertex>& v) {
        m.quads = (u32)(v.size() / 4);
        if (m.quads) m.vb = bgfx::createVertexBuffer(bgfx::copy(v.data(), (u32)(v.size() * sizeof(FigVertex))), FigVertex::layout);
    };
    for (int wide = 0; wide < 2; ++wide)
        for (int m = 0; m < kMaterials; ++m) {
            std::vector<FigVertex> b, l;
            buildChest(wide != 0, m, b, l);
            upload(m_body[wide][m], b);
            upload(m_lid[wide][m], l);
        }
    const glm::mat4 I(1.f);
    {   // Wandfackel: Eisenhalter an der Wand (Wand bei z = 0, Fackel ragt nach +z), Stiel schräg nach vorn
        std::vector<FigVertex> v;
        boxM(v, I, { -0.07f, -0.16f, 0.f }, { 0.07f, 0.02f, 0.04f }, prop(PIron));          // Wandplatte
        boxM(v, I, { -0.025f, -0.10f, 0.04f }, { 0.025f, -0.05f, 0.20f }, prop(PIron));     // Arm
        boxM(v, I, { -0.06f, -0.12f, 0.16f }, { 0.06f, -0.03f, 0.26f }, prop(PIron));       // Ring
        const glm::mat4 tilt = glm::rotate(glm::translate(I, glm::vec3(0.f, -0.08f, 0.21f)), 0.35f, glm::vec3(1, 0, 0));
        boxM(v, tilt, { -0.035f, -0.22f, -0.035f }, { 0.035f, 0.20f, 0.035f }, prop(PWood));  // Stiel
        boxM(v, tilt, { -0.05f, 0.16f, -0.05f }, { 0.05f, 0.25f, 0.05f }, prop(PSoot));       // umwickelter Kopf
        upload(m_torchWall, v);
    }
    {   // frei stehende Fackel (Boden bei y = 0)
        std::vector<FigVertex> v;
        boxM(v, I, { -0.04f, 0.f, -0.04f }, { 0.04f, 1.20f, 0.04f }, prop(PWood));
        boxM(v, I, { -0.09f, 1.10f, -0.09f }, { 0.09f, 1.24f, 0.09f }, prop(PIron));
        boxM(v, I, { -0.06f, 1.24f, -0.06f }, { 0.06f, 1.32f, 0.06f }, prop(PSoot));
        for (int k = 0; k < 3; ++k) {   // Füße
            const glm::mat4 r = glm::rotate(I, (f32)k * 2.094f, glm::vec3(0, 1, 0));
            boxM(v, r, { -0.025f, 0.f, 0.f }, { 0.025f, 0.05f, 0.22f }, prop(PIron));
        }
        upload(m_torchStand, v);
    }
    {   // Lagerfeuer: Steinkranz, gekreuzte Scheite, Glutbett
        std::vector<FigVertex> v;
        for (int k = 0; k < 10; ++k) {
            const f32 a = (f32)k / 10.f * 6.2831853f;
            const glm::mat4 r = glm::rotate(glm::translate(I, glm::vec3(std::sin(a) * 0.55f, 0.f, std::cos(a) * 0.55f)), a, glm::vec3(0, 1, 0));
            const f32 s = 0.10f + 0.03f * (f32)((k * 7) % 3);
            boxM(v, r, { -0.13f, 0.f, -s }, { 0.13f, 0.12f + 0.03f * (f32)(k % 2), s }, prop(PStone));
        }
        boxM(v, I, { -0.38f, 0.f, -0.38f }, { 0.38f, 0.04f, 0.38f }, prop(PEmber));        // Glut (leuchtet)
        for (int k = 0; k < 3; ++k) {
            const glm::mat4 r = glm::rotate(glm::rotate(glm::translate(I, glm::vec3(0.f, 0.14f, 0.f)), (f32)k * 2.094f + 0.3f, glm::vec3(0, 1, 0)),
                                            0.45f, glm::vec3(1, 0, 0));
            boxM(v, r, { -0.06f, -0.06f, -0.05f }, { 0.06f, 0.06f, 0.46f }, prop(PBark));
        }
        upload(m_fireBase, v);
    }
    for (int k = 0; k < 3; ++k) {   // Flammen: Würfel, beim Zeichnen gestreckt und flackernd
        std::vector<FigVertex> v;
        boxM(v, I, { -0.5f, 0.f, -0.5f }, { 0.5f, 1.f, 0.5f }, prop(PFlameO + k));
        upload(m_flame[k], v);
    }
    std::vector<u16> idx;
    for (u16 f = 0; f < 128; ++f) for (u16 k : { 0, 1, 2, 0, 2, 3 }) idx.push_back((u16)(f * 4 + k));
    m_ib = bgfx::createIndexBuffer(bgfx::copy(idx.data(), (u32)(idx.size() * sizeof(u16))));
    loadOpened();
    return bgfx::isValid(m_tex);
}

// ── Beute ─────────────────────────────────────────────────────
std::vector<u8> Chests::rollLoot(u64 seed, int material, bool wide) {
    u32 r = (u32)(seed ^ (seed >> 32)) | 1u;
    for (int k = 0; k < 4; ++k) xs(r);
    // Seltenheit nach dem Rang der Kiste: je besser die Kiste, desto besser der Inhalt
    const int tier = kTier[std::clamp(material, 0, kMaterials - 1)];
    const f32 target = 1.f + (f32)tier * 3.f / 7.f;   // Rang 0 → gewöhnlich … Rang 7 → episch
    const int lo = std::max(1, (int)std::floor(target - 1.0f)), hi = std::min(4, (int)std::ceil(target + 0.6f));
    int n = wide ? 2 + (int)(rnd(r) * 3.f) : 1 + (int)(rnd(r) * 2.f);   // 2–4 bzw. 1–2
    if (tier >= 5 && rnd(r) < 0.5f) n = std::min(n + 1, wide ? 4 : 2);  // edle Kisten sind öfter voll
    struct Cand { u8 id; f32 w; };
    std::vector<Cand> pool;
    for (const GearDef& d : kGear) {
        if (d.id == GLinenShirt || d.id == GWalkingPants || d.id == GLeatherShoes) continue;   // Einstiegskleidung hat man schon
        if (d.quality < lo || d.quality > hi) continue;
        f32 w = std::exp(-((f32)d.quality - target) * ((f32)d.quality - target) / 0.7f);   // nahe am Rang am häufigsten
        if (material == Beach && d.set == SetTide) w *= 4.f;
        if (material == Crystal && d.set == SetCrystal) w *= 4.f;
        if (material == Iron && d.set == SetIron) w *= 2.f;
        if (material == Copper && d.set == SetTinker) w *= 2.5f;
        if (material == Wood && d.set == SetRanger) w *= 2.f;
        if (material == Silver && d.set == SetStar) w *= 2.f;
        pool.push_back({ d.id, w });
    }
    std::vector<u8> out;
    std::vector<int> usedSets;
    for (int i = 0; i < n && !pool.empty(); ++i) {
        f32 sum = 0.f; for (const Cand& c : pool) sum += c.w;
        f32 x = rnd(r) * sum;
        size_t pick = 0;
        for (; pick + 1 < pool.size(); ++pick) if ((x -= pool[pick].w) < 0.f) break;
        const u8 id = pool[pick].id;
        out.push_back(id);
        const int set = gearDef(id)->set;
        // nie zwei Teile desselben Sets in einer Kiste (und kein Stück doppelt)
        pool.erase(std::remove_if(pool.begin(), pool.end(), [&](const Cand& c) {
            return c.id == id || (set != SetNone && gearDef(c.id)->set == set);
        }), pool.end());
        (void)usedSets;
    }
    return out;
}

// ── Verteilung ────────────────────────────────────────────────
void Chests::addChest(const glm::vec3& pos, f32 yaw, int mat, bool wide, const WorldOrigin& origin, i64 cell) {
    Chest c;
    c.pos = pos; c.yaw = yaw; c.mat = std::clamp(mat, 0, kMaterials - 1); c.wide = wide; c.cell = cell;
    f64 la, lo; origin.toLatLon(pos, la, lo);
    char k[64]; std::snprintf(k, sizeof k, "%.5f,%.5f", la, lo);   // auf gut einen Meter
    c.key = k;
    c.seed = (u64)std::llround(la * 1e5) * 1000003ull ^ (u64)std::llround(lo * 1e5);
    c.opened = m_opened.count(c.key) > 0;
    c.lid = c.opened ? 1.f : 0.f;
    m_chests.push_back(c);
}

void Chests::genCell(i32 cx, i32 cz, const VoxelWorld& vox, const WorldOrigin& origin) {
    const i64 key = cellKey(cx, cz);
    u32 r = hashU(cx, cz, 0xC4E57u) | 1u;
    const i32 x0 = (i32)std::floor((f32)cx * kCell), z0 = (i32)std::floor((f32)cz * kCell);
    const i32 N = (i32)kCell;
    auto yawTo = [](f32 dx, f32 dz) { return std::round(std::atan2(dx, dz) / 1.5707963f) * 1.5707963f; };

    // 1) Kiste in einer Mulde (selten)
    if (rnd(r) < 0.10f) {
        f32 best = 1e9f; glm::ivec3 bp(INT_MIN);
        bool sand = false;
        for (int k = 0; k < 10; ++k) {
            const i32 x = x0 + 3 + (i32)(rnd(r) * (f32)(N - 6)), z = z0 + 3 + (i32)(rnd(r) * (f32)(N - 6));
            const VoxelWorld::Surface s = vox.surfaceAt(x, z);
            if (s.water || s.forest > 0.55f) continue;
            f32 avg = 0.f; int steep = 0;
            for (int d = 0; d < 8; ++d) {
                const f32 a = (f32)d * 0.785398f;
                const i32 t = vox.surfaceAt(x + (i32)std::lround(std::sin(a) * 3.f), z + (i32)std::lround(std::cos(a) * 3.f)).top;
                avg += (f32)t; if (std::abs(t - s.top) > 2) ++steep;
            }
            avg /= 8.f;
            const f32 hollow = (f32)s.top - avg + (f32)steep * 0.6f;   // je tiefer die Mulde, desto lieber
            if (hollow < best && std::abs(vox.surfaceAt(x + 1, z).top - s.top) == 0) { best = hollow; bp = { x, s.top, z }; sand = s.surf == BSand; }
        }
        if (bp.x != INT_MIN) {
            const int mat = pickMaterial(r, false, sand);
            const f32 yaw = (f32)(xs(r) % 4u) * 1.5707963f;
            const bool wide = rnd(r) < 0.30f &&   // breit nur, wenn der Nachbarblock gleich hoch ist
                vox.surfaceAt(bp.x + (i32)std::lround(std::cos(yaw)), bp.z - (i32)std::lround(std::sin(yaw))).top == bp.y;
            glm::vec3 p((f32)bp.x + 0.5f, (f32)bp.y + 1.f, (f32)bp.z + 0.5f);
            if (wide) { p.x += 0.5f * std::cos(yaw); p.z -= 0.5f * std::sin(yaw); }
            addChest(p, yaw, mat, wide, origin, key);
        }
    }

    // 2) Höhlen: Böden im Raster suchen
    struct Floor { i32 x, y, z; };
    std::vector<Floor> floors;
    for (i32 z = z0 + 2; z < z0 + N; z += 4)
        for (i32 x = x0 + 2; x < x0 + N; x += 4) {
            const VoxelWorld::Surface s = vox.surfaceAt(x, z);
            if (s.water) continue;
            const i32 f = vox.caveFloor(x, z, s.top);
            if (f == INT_MIN || !vox.caveAir(x, f + 2, z, s.top)) continue;
            floors.push_back({ x, f, z });
        }
    if (floors.empty()) return;
    for (size_t i = floors.size(); i > 1; --i) std::swap(floors[i - 1], floors[xs(r) % i]);   // mischen

    auto solidAt = [&](i32 x, i32 y, i32 z) {
        const i32 t = vox.surfaceAt(x, z).top;
        return y <= t && !vox.caveAir(x, y, z, t);
    };
    // Fackeln an den Wänden entlang der Gänge (Abstand ≥ 9 m)
    int placed = 0;
    for (const Floor& f : floors) {
        if (placed >= 7) break;
        bool near = false;
        const glm::vec3 c((f32)f.x + 0.5f, (f32)f.y + 1.6f, (f32)f.z + 0.5f);
        for (const Torch& t : m_torches) if (t.cell == key && glm::distance(t.pos, c) < 9.f) { near = true; break; }
        if (near) continue;
        static const glm::ivec2 kDirs[4] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
        // nächste Wand in einer der vier Richtungen (bis 3 Blöcke)
        for (int k = 0; k < 4; ++k) {
            const glm::ivec2 dd = kDirs[(k + (int)(xs(r) % 4u)) % 4];
            int dist = 0;
            for (int s = 1; s <= 3; ++s) if (solidAt(f.x + dd.x * s, f.y + 1, f.z + dd.y * s)) { dist = s; break; }
            if (!dist) continue;
            Torch t;
            // an der Wandfläche: Wand bei (Blockgrenze), Fackel ragt in den Gang
            const glm::vec3 wall((f32)(f.x + dd.x * dist) + 0.5f - (f32)dd.x * 0.5f, (f32)f.y + 1.75f, (f32)(f.z + dd.y * dist) + 0.5f - (f32)dd.y * 0.5f);
            t.pos = wall; t.dir = glm::vec3(-(f32)dd.x, 0.f, -(f32)dd.y); t.seed = rnd(r) * 10.f; t.cell = key;
            m_torches.push_back(t);
            ++placed;
            break;
        }
    }
    // Kiste am Ende eines Gangs (wenige offene Richtungen), manchmal mit Lagerfeuer
    if (rnd(r) < 0.55f) {
        int bestOpen = 99; size_t bi = 0; glm::vec2 openDir(0.f);
        for (size_t i = 0; i < std::min<size_t>(floors.size(), 14); ++i) {
            const Floor& f = floors[i];
            int open = 0; glm::vec2 od(0.f);
            for (int d = 0; d < 8; ++d) {
                const f32 a = (f32)d * 0.785398f;
                const i32 x = f.x + (i32)std::lround(std::sin(a) * 3.f), z = f.z + (i32)std::lround(std::cos(a) * 3.f);
                if (!solidAt(x, f.y + 1, z)) { ++open; od += glm::vec2(std::sin(a), std::cos(a)); }
            }
            if (open > 0 && open < bestOpen) { bestOpen = open; bi = i; openDir = od; }
        }
        if (bestOpen < 99) {
            const Floor& f = floors[bi];
            const int mat = pickMaterial(r, true, false);
            const f32 yaw = glm::length(openDir) > 0.01f ? yawTo(openDir.x, openDir.y) : 0.f;   // Vorderseite zum offenen Gang
            bool wide = rnd(r) < 0.35f;
            if (wide) {   // nur, wenn daneben Boden auf gleicher Höhe und Platz ist
                const i32 nx = f.x + (i32)std::lround(std::cos(yaw)), nz = f.z - (i32)std::lround(std::sin(yaw));
                const i32 nt = vox.surfaceAt(nx, nz).top;
                wide = vox.caveAir(nx, f.y, nz, nt) && vox.caveAir(nx, f.y + 1, nz, nt) && !vox.caveAir(nx, f.y - 1, nz, nt);
            }
            glm::vec3 p((f32)f.x + 0.5f, (f32)f.y, (f32)f.z + 0.5f);
            if (wide) { p.x += 0.5f * std::cos(yaw); p.z -= 0.5f * std::sin(yaw); }
            addChest(p, yaw, mat, wide, origin, key);
            if (rnd(r) < 0.5f && glm::length(openDir) > 0.01f) {   // Lagerfeuer im Gang davor
                const glm::vec2 od = glm::normalize(openDir);
                const i32 fx = (i32)std::floor(p.x + od.x * 2.4f), fz = (i32)std::floor(p.z + od.y * 2.4f);
                const i32 t = vox.surfaceAt(fx, fz).top;
                const i32 ff = vox.caveFloor(fx, fz, t);
                if (ff != INT_MIN && std::abs(ff - f.y) <= 1) {
                    Fire fi; fi.pos = { (f32)fx + 0.5f, (f32)ff, (f32)fz + 0.5f }; fi.seed = rnd(r) * 10.f; fi.cell = key;
                    m_fires.push_back(fi);
                }
            }
        }
    }
}

void Chests::update(f32 dt, const glm::vec3& player, const VoxelWorld& vox, const WorldOrigin& origin, f64 originKey) {
    m_time += dt;
    if (originKey != m_originKey) { m_originKey = originKey; clear(); }
    for (Chest& c : m_chests) c.lid = c.opened ? std::min(1.f, c.lid + dt * 1.6f) : 0.f;
    // weit entfernte Zellen vergessen
    const i32 pcx = (i32)std::floor(player.x / kCell), pcz = (i32)std::floor(player.z / kCell);
    auto far = [&](i64 cell) {
        const i32 cx = (i32)(cell >> 32), cz = (i32)(u32)cell;
        const f32 dx = ((f32)cx + 0.5f) * kCell - player.x, dz = ((f32)cz + 0.5f) * kCell - player.z;
        return dx * dx + dz * dz > kDropR * kDropR;
    };
    for (auto it = m_cells.begin(); it != m_cells.end();) {
        if (*it != -1 && far(*it)) {
            const i64 k = *it;
            m_chests.erase(std::remove_if(m_chests.begin(), m_chests.end(), [&](const Chest& c) { return c.cell == k; }), m_chests.end());
            m_torches.erase(std::remove_if(m_torches.begin(), m_torches.end(), [&](const Torch& t) { return t.cell == k; }), m_torches.end());
            m_fires.erase(std::remove_if(m_fires.begin(), m_fires.end(), [&](const Fire& f) { return f.cell == k; }), m_fires.end());
            it = m_cells.erase(it);
        } else ++it;
    }
    // eine neue Zelle je Bild (nächste zuerst)
    const i32 R = (i32)std::ceil(kGenR / kCell);
    i32 bx = INT_MIN, bz = 0; f32 bd = 1e30f;
    for (i32 z = pcz - R; z <= pcz + R; ++z)
        for (i32 x = pcx - R; x <= pcx + R; ++x) {
            if (m_cells.count(cellKey(x, z))) continue;
            const f32 dx = ((f32)x + 0.5f) * kCell - player.x, dz = ((f32)z + 0.5f) * kCell - player.z;
            const f32 d = dx * dx + dz * dz;
            if (d < kGenR * kGenR && d < bd) { bd = d; bx = x; bz = z; }
        }
    if (bx != INT_MIN) {
        // erst erzeugen, wenn die Blöcke dort fertig sind (gleiche Höhlen wie gebaut)
        const glm::vec3 c(((f32)bx + 0.5f) * kCell, player.y, ((f32)bz + 0.5f) * kCell);
        if (vox.nearReady(c) || bd > 90.f * 90.f) {
            m_cells.insert(cellKey(bx, bz));
            genCell(bx, bz, vox, origin);
        }
    }
}

// ── Begegnung ────────────────────────────────────────────────
glm::vec2 Chests::collide(const glm::vec3& p, f32 r) const {
    glm::vec2 total(0.f);
    for (const Chest& c : m_chests) {
        if (p.y > c.pos.y + kH - 0.15f || p.y + 1.3f < c.pos.y) continue;   // oben drauf oder weit darunter
        const glm::vec2 d(p.x - c.pos.x, p.z - c.pos.z);
        if (d.x * d.x + d.y * d.y > 4.f) continue;
        const f32 fs = std::sin(c.yaw), fc = std::cos(c.yaw);
        const f32 lx = d.x * fc - d.y * fs, lz = d.x * fs + d.y * fc;   // örtlich: x Breite, z nach vorn
        const f32 ex = halfW(c.wide) + r, ez = kD + r;
        const f32 px = ex - std::abs(lx), pz = ez - std::abs(lz);
        if (px <= 0.f || pz <= 0.f) continue;
        f32 mx = 0.f, mz = 0.f;   // auf dem kürzesten Weg hinaus
        if (px < pz) mx = lx >= 0.f ? px : -px; else mz = lz >= 0.f ? pz : -pz;
        total += glm::vec2(mx * fc + mz * fs, -mx * fs + mz * fc);
    }
    for (const Fire& f : m_fires) {   // ins Feuer läuft man nicht
        const glm::vec2 d(p.x - f.pos.x, p.z - f.pos.z);
        const f32 l = glm::length(d), R = 0.7f + r;
        if (l < R && l > 1e-4f && std::abs(p.y - f.pos.y) < 1.2f) total += d / l * (R - l);
    }
    return total;
}

int Chests::nearby(const glm::vec3& p, f32 heading) const {
    int best = -1; f32 bd = 1e9f;
    const glm::vec2 fwd(std::sin(heading), std::cos(heading));
    for (size_t i = 0; i < m_chests.size(); ++i) {
        const Chest& c = m_chests[i];
        if (c.opened || std::abs(p.y - c.pos.y) > 1.6f) continue;
        const glm::vec2 d(c.pos.x - p.x, c.pos.z - p.z);
        const f32 l = glm::length(d);
        if (l > 2.4f + (c.wide ? 0.5f : 0.f)) continue;
        const f32 score = l - 0.6f * glm::dot(d / std::max(l, 1e-3f), fwd);   // lieber die, auf die man schaut
        if (score < bd) { bd = score; best = (int)i; }
    }
    return best;
}

std::vector<u8> Chests::open(int idx) {
    if (idx < 0 || idx >= (int)m_chests.size() || m_chests[(size_t)idx].opened) return {};
    Chest& c = m_chests[(size_t)idx];
    c.opened = true;
    m_opened.insert(c.key);
    saveOpened();
    return rollLoot(c.seed, c.mat, c.wide);
}

void Chests::loadOpened() {
    m_opened.clear();
    FILE* f = std::fopen(prefFile("kisten.txt").c_str(), "rb");
    if (!f) return;
    char line[128];
    while (std::fgets(line, sizeof line, f)) {
        std::string s(line);
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
        if (!s.empty()) m_opened.insert(s);
    }
    std::fclose(f);
}

void Chests::saveOpened() const {
    const std::string p = prefFile("kisten.txt"), part = p + ".part";
    FILE* f = std::fopen(part.c_str(), "wb");
    if (!f) return;
    for (const std::string& s : m_opened) std::fprintf(f, "%s\n", s.c_str());
    std::fclose(f);
    std::remove(p.c_str());
    std::rename(part.c_str(), p.c_str());
}

// ── Licht ────────────────────────────────────────────────────
int Chests::lights(const glm::vec3& cam, glm::vec4* out) const {
    struct L { f32 d; glm::vec4 v; };
    std::vector<L> all;
    auto flick = [&](f32 seed, f32 base) {
        return base * (1.f + 0.10f * std::sin(m_time * 13.f + seed) + 0.07f * std::sin(m_time * 29.f + seed * 2.3f)
                       + 0.05f * std::sin(m_time * 47.f + seed * 5.1f));
    };
    for (const Torch& t : m_torches) {
        const glm::vec3 p = t.pos + t.dir * 0.32f + glm::vec3(0.f, 0.22f, 0.f);
        all.push_back({ glm::distance(p, cam), glm::vec4(p, flick(t.seed, 1.0f)) });
    }
    for (const Fire& f : m_fires) {
        const glm::vec3 p = f.pos + glm::vec3(0.f, 0.45f, 0.f);
        all.push_back({ glm::distance(p, cam), glm::vec4(p, flick(f.seed, 1.7f)) });
    }
    std::sort(all.begin(), all.end(), [](const L& a, const L& b) { return a.d < b.d; });
    int n = 0;
    for (const L& l : all) { if (n >= kMaxLights || l.d > 60.f) break; out[n++] = l.v; }
    return n;
}

// ── Zeichnen ─────────────────────────────────────────────────
void Chests::submitMesh(bgfx::ViewId view, bgfx::ProgramHandle prog, bgfx::VertexBufferHandle vb, u32 quads, const glm::mat4& m, u64 state) const {
    if (!bgfx::isValid(vb) || quads == 0) return;
    bgfx::setTransform(&m[0][0]);
    bgfx::setVertexBuffer(0, vb);
    bgfx::setIndexBuffer(m_ib, 0, quads * 6);
    bgfx::setTexture(0, m_sampler, m_tex);
    bindShadowTexture();
    Clouds::bindOro();
    bgfx::setState(state);
    bgfx::submit(view, prog);
}

void Chests::drawAll(bgfx::ViewId view, bgfx::ProgramHandle prog, const glm::vec3& cam, f32 maxDist, u64 st, bool flames) const {
    const f32 md2 = maxDist * maxDist;
    for (const Chest& c : m_chests) {
        const glm::vec3 d = c.pos - cam;
        if (glm::dot(d, d) > md2) continue;
        const glm::mat4 m = modelOf(c.pos, c.yaw);
        const int w = c.wide ? 1 : 0;
        submitMesh(view, prog, m_body[w][c.mat].vb, m_body[w][c.mat].quads, m, st);
        // Deckel klappt um das hintere Scharnier nach hinten auf (mit kleinem Nachfedern)
        const f32 t = c.lid, e = t < 1.f ? 1.f - (1.f - t) * (1.f - t) : 1.f;
        const f32 ang = -1.85f * e - 0.08f * std::sin(t * 9.f) * (1.f - t);
        const glm::mat4 lm = glm::rotate(glm::translate(m, glm::vec3(0.f, kHb, -kD)), ang, glm::vec3(1, 0, 0));
        submitMesh(view, prog, m_lid[w][c.mat].vb, m_lid[w][c.mat].quads, lm, st);
    }
    auto flame = [&](const glm::vec3& base, f32 seed, f32 size) {
        if (!flames) return;
        for (int k = 0; k < 3; ++k) {   // außen orange, innen gelb, Kern hell – jede Lage flackert anders
            const f32 tt = m_time * (7.f + (f32)k * 3.f) + seed * (1.f + (f32)k);
            const f32 h = size * (1.0f - 0.25f * (f32)k) * (0.85f + 0.2f * std::sin(tt) + 0.1f * std::sin(tt * 2.7f));
            const f32 w = size * (0.55f - 0.15f * (f32)k) * (0.92f + 0.1f * std::sin(tt * 1.7f));
            const glm::mat4 fm = glm::scale(glm::rotate(glm::translate(glm::mat4(1.f), base + glm::vec3(0.02f * std::sin(tt * 1.3f), 0.f, 0.02f * std::cos(tt))),
                                                        m_time * 0.6f + seed + (f32)k, glm::vec3(0, 1, 0)), glm::vec3(w, h, w));
            submitMesh(view, prog, m_flame[k].vb, m_flame[k].quads, fm, st);
        }
    };
    for (const Torch& t : m_torches) {
        const glm::vec3 d = t.pos - cam;
        if (glm::dot(d, d) > md2) continue;
        if (glm::length(t.dir) > 0.5f) {
            const f32 yaw = std::atan2(t.dir.x, t.dir.z);
            submitMesh(view, prog, m_torchWall.vb, m_torchWall.quads, modelOf(t.pos, yaw), st);
            flame(t.pos + t.dir * 0.32f + glm::vec3(0.f, 0.13f, 0.f), t.seed, 0.20f);
        } else {
            submitMesh(view, prog, m_torchStand.vb, m_torchStand.quads, modelOf(t.pos, t.seed), st);
            flame(t.pos + glm::vec3(0.f, 1.30f, 0.f), t.seed, 0.20f);
        }
    }
    for (const Fire& f : m_fires) {
        const glm::vec3 d = f.pos - cam;
        if (glm::dot(d, d) > md2) continue;
        submitMesh(view, prog, m_fireBase.vb, m_fireBase.quads, modelOf(f.pos, f.seed), st);
        flame(f.pos + glm::vec3(0.f, 0.04f, 0.f), f.seed, 0.62f);
        flame(f.pos + glm::vec3(0.16f, 0.04f, -0.1f), f.seed + 3.f, 0.38f);
        flame(f.pos + glm::vec3(-0.14f, 0.04f, 0.12f), f.seed + 6.f, 0.34f);
    }
}

void Chests::draw(bgfx::ViewId view, bgfx::ProgramHandle prog, const glm::vec3& cam, f32 maxDist) const {
    if (!bgfx::isValid(m_tex) || !bgfx::isValid(prog)) return;
    drawAll(view, prog, cam, maxDist, BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS | BGFX_STATE_MSAA, true);
}

void Chests::drawDepth(bgfx::ViewId view, bgfx::ProgramHandle prog, const glm::vec3& center, f32 radius) const {
    if (!bgfx::isValid(m_tex) || !bgfx::isValid(prog)) return;
    drawAll(view, prog, center, radius, BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS, false);   // Flammen werfen keinen Schatten
}

void Chests::spawnShowcase(const glm::vec3& player, f32 heading, const VoxelWorld& vox, const WorldOrigin& origin) {
    // zwei Reihen im Halbkreis vor der Figur: vorn die Einzelkisten, dahinter die Doppelkisten
    for (int wide = 0; wide < 2; ++wide)
        for (int m = 0; m < kMaterials; ++m) {
            const f32 R = wide ? 13.f : 8.f;
            const f32 a = heading + ((f32)m - 3.5f) * (wide ? 0.21f : 0.30f);
            glm::vec3 p = player + glm::vec3(std::sin(a), 0.f, std::cos(a)) * R;
            const VoxelWorld::Surface s = vox.surfaceAt((i32)std::floor(p.x), (i32)std::floor(p.z));
            if (s.water) continue;
            p.x = std::floor(p.x) + 0.5f; p.z = std::floor(p.z) + 0.5f; p.y = (f32)s.top + 1.f;
            const f32 yaw = std::round(std::atan2(player.x - p.x, player.z - p.z) / 1.5707963f) * 1.5707963f;   // Vorderseite zur Figur
            if (wide) {
                const i32 nx = (i32)std::floor(p.x + std::cos(yaw)), nz = (i32)std::floor(p.z - std::sin(yaw));
                p.y = std::max(p.y, (f32)vox.surfaceAt(nx, nz).top + 1.f);   // nicht eingegraben
                p.x += 0.5f * std::cos(yaw); p.z -= 0.5f * std::sin(yaw);
            }
            addChest(p, yaw, m, wide != 0, origin, -1);
        }
    // Lagerfeuer und zwei Fackeln hinter der Figur – zum Ansehen am Abend
    const glm::vec3 back(-std::sin(heading), 0.f, -std::cos(heading)), side(std::cos(heading), 0.f, -std::sin(heading));
    {
        glm::vec3 p = player + back * 5.f;
        const VoxelWorld::Surface s = vox.surfaceAt((i32)std::floor(p.x), (i32)std::floor(p.z));
        if (!s.water) {
            Fire f; f.pos = { std::floor(p.x) + 0.5f, (f32)s.top + 1.f, std::floor(p.z) + 0.5f }; f.seed = 1.3f; f.cell = -1;
            m_fires.push_back(f);
            for (const f32 sx : { -1.f, 1.f }) {
                const glm::vec3 q = f.pos + side * sx * 2.6f;
                const VoxelWorld::Surface s2 = vox.surfaceAt((i32)std::floor(q.x), (i32)std::floor(q.z));
                Torch t; t.pos = { q.x, (f32)s2.top + 1.f, q.z }; t.dir = glm::vec3(0.f); t.seed = 2.f + sx; t.cell = -1;
                m_torches.push_back(t);
            }
        }
    }
    m_cells.insert(-1);
}

} // namespace wg
