#include "world/Chests.h"
#include "world/CaveGuide.h"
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
#include <cstdlib>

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
bgfx::TextureHandle makeDot(bool premult);   // weicher Fleck für die Partikel (unten)

struct Tile { f32 x0, y0, x1, y1; };   // Pixel im Atlas
Tile cell(int col, int row, int w = 1) { return { (f32)col * 128.f, (f32)row * 128.f, (f32)(col + w) * 128.f, (f32)(row + 1) * 128.f }; }
Tile prop(int i) { return { (f32)i * 128.f, 1024.f, (f32)(i + 1) * 128.f, 1152.f }; }
enum Prop : int { PInterior, PWood, PIron, PStone, PBark, PLogEnd, PEmber, PFlameO, PFlameY, PFlameW, PSoot, PCrystal0 };
// Farben der Kristalle (Licht): türkis, magenta, violett, grün, gelb
const glm::vec3 kCrystalCol[5] = { { 0.25f, 0.90f, 1.00f }, { 1.00f, 0.30f, 0.80f }, { 0.65f, 0.38f, 1.00f }, { 0.35f, 1.00f, 0.55f }, { 1.00f, 0.82f, 0.25f } };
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
    const Tile in = { 0.f + (f32)mat * 128.f, 1152.f, 128.f + (f32)mat * 128.f, 1280.f };   // innen einfarbig im Material der Kiste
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
    // Deckel hohl: Innenwände (Wandstärke t) in der Farbe des Materials, unten ein schmaler Rand
    {
        const f32 t = 0.05f, wi = w - t, di = d - t, yi = kH - t, tii = ti - t * 0.6f;
        const glm::vec2 a0(0, 0), a1(1, 0), a2(1, 1), a3(0, 1);
        Q(lid, true, { wi, yi, tii }, { -wi, yi, tii }, { -wi, kHb, di }, { wi, kHb, di }, in, a0, a1, a2, a3);       // vorn innen
        Q(lid, true, { -wi, yi, -tii }, { wi, yi, -tii }, { wi, kHb, -di }, { -wi, kHb, -di }, in, a0, a1, a2, a3);   // hinten innen
        Q(lid, true, { -wi, yi, tii }, { wi, yi, tii }, { wi, yi, -tii }, { -wi, yi, -tii }, in, a0, a1, a2, a3);     // Decke innen
        Q(lid, true, { wi, yi, -tii }, { wi, yi, tii }, { wi, kHb, di }, { wi, kHb, -di }, in, a0, a1, a2, a3);       // rechts innen
        Q(lid, true, { -wi, yi, tii }, { -wi, yi, -tii }, { -wi, kHb, -di }, { -wi, kHb, di }, in, a0, a1, a2, a3);   // links innen
        Q(lid, true, { -w, kHb, di }, { w, kHb, di }, { w, kHb, d }, { -w, kHb, d }, in, a0, a1, a2, a3);             // Rand unten
        Q(lid, true, { -w, kHb, -d }, { w, kHb, -d }, { w, kHb, -di }, { -w, kHb, -di }, in, a0, a1, a2, a3);
        Q(lid, true, { -w, kHb, -di }, { -wi, kHb, -di }, { -wi, kHb, di }, { -w, kHb, di }, in, a0, a1, a2, a3);
        Q(lid, true, { wi, kHb, -di }, { w, kHb, -di }, { w, kHb, di }, { wi, kHb, di }, in, a0, a1, a2, a3);
    }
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
    for (auto& row : m_crystal) for (Mesh& m : row) kill(m);
    if (bgfx::isValid(m_ib)) bgfx::destroy(m_ib);
    if (bgfx::isValid(m_tex)) bgfx::destroy(m_tex);
    if (bgfx::isValid(m_sampler)) bgfx::destroy(m_sampler);
    m_ib = BGFX_INVALID_HANDLE; m_tex = BGFX_INVALID_HANDLE; m_sampler = BGFX_INVALID_HANDLE;
    for (bgfx::TextureHandle* t : { &m_dotAdd, &m_dotAlpha, &m_square }) { if (bgfx::isValid(*t)) bgfx::destroy(*t); *t = BGFX_INVALID_HANDLE; }
    if (bgfx::isValid(m_pProg)) bgfx::destroy(m_pProg);
    if (bgfx::isValid(m_pSampler)) bgfx::destroy(m_pSampler);
    m_pProg = BGFX_INVALID_HANDLE; m_pSampler = BGFX_INVALID_HANDLE;
    m_parts.clear();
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
    const Tile brass = { 1024.f, 1152.f, 1152.f, 1280.f };
    {   // frei stehende Fackel wie im Licht-Tileset: Holzstiel, Messingbänder, verkohlter Kopf (Boden bei y = 0)
        std::vector<FigVertex> v;
        boxM(v, I, { -0.045f, 0.f, -0.045f }, { 0.045f, 1.14f, 0.045f }, prop(PWood));
        boxM(v, I, { -0.062f, 0.96f, -0.062f }, { 0.062f, 1.01f, 0.062f }, brass);
        boxM(v, I, { -0.066f, 1.06f, -0.066f }, { 0.066f, 1.12f, 0.066f }, brass);
        boxM(v, I, { -0.075f, 1.12f, -0.075f }, { 0.075f, 1.26f, 0.075f }, prop(PSoot));   // Kopf
        boxM(v, I, { -0.05f, 1.26f, -0.05f }, { 0.05f, 1.33f, 0.05f }, prop(PSoot));       // Spitze
        upload(m_torchStand, v);
    }
    {   // Lagerfeuer wie im Licht-Tileset: geschlossener Kranz aus hellen Ziegeln, gekreuzte Scheite, Glut
        std::vector<FigVertex> v;
        constexpr int kSeg = 14;
        for (int k = 0; k < kSeg; ++k) {
            const f32 a = (f32)k / (f32)kSeg * 6.2831853f;
            const glm::mat4 r = glm::rotate(glm::translate(I, glm::vec3(std::sin(a) * 0.52f, 0.f, std::cos(a) * 0.52f)), a, glm::vec3(0, 1, 0));
            const f32 half = 0.52f * 3.14159f / (f32)kSeg + 0.015f;
            boxM(v, r, { -half, 0.f, -0.09f }, { half, 0.26f, 0.09f }, prop(PStone));
        }
        boxM(v, I, { -0.40f, 0.f, -0.40f }, { 0.40f, 0.05f, 0.40f }, prop(PEmber));        // Glut (leuchtet)
        for (int k = 0; k < 3; ++k) {   // Scheite: gekreuzt, zur Mitte hin angehoben
            const glm::mat4 r = glm::rotate(glm::rotate(glm::translate(I, glm::vec3(0.f, 0.10f, 0.f)), (f32)k * 2.094f + 0.4f, glm::vec3(0, 1, 0)),
                                            -0.32f, glm::vec3(1, 0, 0));
            boxM(v, r, { -0.065f, -0.065f, -0.42f }, { 0.065f, 0.065f, 0.12f }, prop(PBark));
            boxM(v, r, { -0.066f, -0.066f, -0.44f }, { 0.066f, 0.066f, -0.42f }, prop(PLogEnd));   // Schnittfläche
        }
        upload(m_fireBase, v);
    }
    for (int c = 0; c < kCrystalColors; ++c)   // Kristallgruppen: schräge, spitz zulaufende Säulen (leuchten selbst)
        for (int var = 0; var < kCrystalVariants; ++var) {
            std::vector<FigVertex> v;
            u32 r = 0x51C3u + (u32)var * 7919u + (u32)c * 104729u;
            const int n = 4 + (int)(xs(r) % 4u);
            for (int k = 0; k < n; ++k) {
                const f32 a = rnd(r) * 6.2831853f, off = k == 0 ? 0.f : 0.2f + rnd(r) * 0.45f;
                const f32 h = ((k == 0 ? 1.1f : 0.45f) + rnd(r) * (k == 0 ? 0.7f : 0.6f)) * 1.8f, w = (0.07f + rnd(r) * 0.07f) * 1.7f;
                glm::mat4 m = glm::translate(I, glm::vec3(std::sin(a) * off, 0.f, std::cos(a) * off));
                m = glm::rotate(m, a, glm::vec3(0, 1, 0));
                m = glm::rotate(m, (k == 0 ? 0.08f : 0.25f + rnd(r) * 0.45f), glm::vec3(1, 0, 0));   // nach außen geneigt
                boxM(v, m, { -w, -0.1f, -w }, { w, h * 0.78f, w }, prop(PCrystal0 + c));
                boxM(v, m, { -w * 0.55f, h * 0.78f, -w * 0.55f }, { w * 0.55f, h, w * 0.55f }, prop(PCrystal0 + c));   // Spitze
            }
            upload(m_crystal[c][var], v);
        }
    for (int k = 0; k < 3; ++k) {   // Flammen: Würfel, beim Zeichnen gestreckt und flackernd
        std::vector<FigVertex> v;
        boxM(v, I, { -0.5f, 0.f, -0.5f }, { 0.5f, 1.f, 0.5f }, prop(PFlameO + k));
        upload(m_flame[k], v);
    }
    m_pProg = createUiProgram();
    m_pSampler = bgfx::createUniform("s_tex", bgfx::UniformType::Sampler);
    m_dotAdd = makeDot(true);
    m_dotAlpha = makeDot(false);
    {   // weißes Quadrat für Pixel
        const u8 white[4 * 4 * 4] = { 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
                                      255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
                                      255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
                                      255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255 };
        m_square = bgfx::createTexture2D(4, 4, false, 1, bgfx::TextureFormat::RGBA8, BGFX_SAMPLER_POINT, bgfx::copy(white, sizeof white));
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
    if (auto it = m_opened.find(c.key); it != m_opened.end()) {
        if (it->second.empty()) return;   // leergeräumt: die Kiste ist verschwunden
        c.opened = true; c.items = it->second;
    }
    c.lid = 0.f;
    m_chests.push_back(c);
}

void Chests::addCrystals(const glm::vec3& at, bool hang, u32& r, i64 cell) {
    CrystalProp c;
    c.pos = at; c.hang = hang; c.cell = cell;
    c.color = (int)(xs(r) % (u32)kCrystalColors);
    c.variant = (int)(xs(r) % (u32)kCrystalVariants);
    c.yaw = rnd(r) * 6.2831853f; c.seed = rnd(r) * 10.f;
    m_crystals.push_back(c);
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

    // 1b) Fackeln an den Höhleneingängen (je eine links und rechts vom Maul)
    {
        const f32 rc = (f32)VoxelWorld::kRampCellSize;
        const i32 r0x = (i32)std::floor((f32)x0 / rc) - 1, r1x = (i32)std::floor((f32)(x0 + N) / rc) + 1;
        const i32 r0z = (i32)std::floor((f32)z0 / rc) - 1, r1z = (i32)std::floor((f32)(z0 + N) / rc) + 1;
        for (i32 rz = r0z; rz <= r1z; ++rz)
            for (i32 rx = r0x; rx <= r1x; ++rx) {
                glm::vec2 m, d;
                if (!VoxelWorld::rampMouth(rx, rz, m, d)) continue;
                if (m.x < (f32)x0 || m.x >= (f32)(x0 + N) || m.y < (f32)z0 || m.y >= (f32)(z0 + N)) continue;   // gehört zu dieser Zelle
                // nur manche Eingänge sind beleuchtet – die meisten (und gerade die guten) muss man selbst finden
                if (((u32)(rx * 73856093) ^ (u32)(rz * 19349663) ^ 0x7A3u) % 100u >= 30u) continue;
                const glm::vec2 side(d.y, -d.x);
                for (const f32 sd : { -1.f, 1.f }) {
                    const glm::vec2 q = m + side * sd * 2.9f - d * 0.8f;
                    const VoxelWorld::Surface sf = vox.surfaceAt((i32)std::floor(q.x), (i32)std::floor(q.y));
                    if (sf.water || vox.caveAir((i32)std::floor(q.x), sf.top, (i32)std::floor(q.y), sf.top)) continue;
                    Torch t; t.pos = { std::floor(q.x) + 0.5f, (f32)sf.top + 1.f, std::floor(q.y) + 0.5f }; t.dir = glm::vec3(0.f);
                    t.seed = rnd(r) * 10.f; t.cell = key;
                    m_torches.push_back(t);
                }
            }
    }

    // 1c) Hallen und kleine Höhlen: in der Mitte eine Kiste mit Lagerfeuer, rundherum Fackeln, Lava glüht
    for (int layer = 0; layer < 2; ++layer) {
        const f32 cc = (f32)(layer ? VoxelWorld::kCavernCellSmall : VoxelWorld::kCavernCell);
        for (i32 vz = (i32)std::floor((f32)z0 / cc) - 1; vz <= (i32)std::floor((f32)(z0 + N) / cc) + 1; ++vz)
            for (i32 vx = (i32)std::floor((f32)x0 / cc) - 1; vx <= (i32)std::floor((f32)(x0 + N) / cc) + 1; ++vx) {
                const VoxelWorld::Cavern v = vox.cavernOf(vx, vz, layer);
                if (!v.has) continue;
                auto floorAt = [&](f32 fx, f32 fz) -> i32 {   // Boden der Halle an einer Stelle (INT_MIN: Fels)
                    const i32 ix = (i32)std::floor(fx), iz = (i32)std::floor(fz);
                    const i32 t = vox.groundTop(ix, iz);
                    for (i32 y = v.floorY - 5; y < v.floorY + 8; ++y)
                        if (vox.cavernAt(ix, y, iz, t) == 1 && vox.cavernAt(ix, y + 1, iz, t) == 1 && vox.cavernAt(ix, y + 2, iz, t) == 1 && vox.cavernAt(ix, y - 1, iz, t) == 0)
                            return y;
                    return INT_MIN;
                };
                // glühende Lava: Lichtpunkte über den Becken (Raster, nur in dieser Zelle)
                if (layer == 0)
                    for (i32 gz = z0 + 3; gz < z0 + N; gz += 6)
                        for (i32 gx = x0 + 3; gx < x0 + N; gx += 6) {
                            const f32 ddx = (f32)gx - v.x, ddz = (f32)gz - v.z;
                            if (ddx * ddx + ddz * ddz > v.R * v.R) continue;
                            const i32 t = vox.groundTop(gx, gz);
                            for (i32 y = v.floorY - 6; y < v.floorY + 4; ++y)
                                if (vox.cavernAt(gx, y, gz, t) == 3) { m_glows.push_back({ { (f32)gx + 0.5f, (f32)y + 1.3f, (f32)gz + 0.5f }, rnd(r) * 10.f, key }); break; }
                        }
                // Kiste der Halle: vorab festgelegt – je edler, desto dunkler (die guten muss man suchen)
                u32 mr = (u32)(vx * 2654435761u) ^ (u32)(vz * 40503u) ^ (u32)(layer * 911u) ^ 0x5EEDu;
                const int hallMat = pickMaterial(mr, true, false);
                const int hallTier = kTier[hallMat];
                // Fackeln im Kreis (nur die, die in dieser Zelle liegen)
                const int nT = hallTier >= 5 ? 0 : hallTier >= 3 ? (layer ? 1 : 2) : (layer ? 3 : 7);
                for (int k = 0; k < nT; ++k) {
                    const f32 a = (f32)k / (f32)nT * 6.2831853f + v.ea;
                    const f32 fx = v.x + std::sin(a) * v.R * 0.62f, fz = v.z + std::cos(a) * v.R * 0.62f;
                    if (fx < (f32)x0 || fx >= (f32)(x0 + N) || fz < (f32)z0 || fz >= (f32)(z0 + N)) continue;
                    const i32 fy = floorAt(fx, fz);
                    if (fy == INT_MIN) continue;
                    Torch t; t.pos = { std::floor(fx) + 0.5f, (f32)fy, std::floor(fz) + 0.5f }; t.dir = glm::vec3(0.f); t.seed = rnd(r) * 10.f; t.cell = key;
                    m_torches.push_back(t);
                }
                // leuchtende Kristalle: am Rand am Boden und oben an der Decke, bunt gemischt
                {
                    const int nC = layer ? 10 : 30;
                    u32 cr = (u32)(vx * 92837111) ^ (u32)(vz * 689287499) ^ (u32)(layer * 7777) ^ 0xC12u;
                    for (int k = 0; k < nC; ++k) {
                        const f32 a = rnd(cr) * 6.2831853f;
                        const bool up = rnd(cr) < 0.35f;   // Decke
                        const f32 rr = v.R * (up ? 0.25f + rnd(cr) * 0.45f : 0.55f + rnd(cr) * 0.35f);
                        const f32 fx = v.x + std::sin(a) * rr, fz = v.z + std::cos(a) * rr;
                        if (fx < (f32)x0 || fx >= (f32)(x0 + N) || fz < (f32)z0 || fz >= (f32)(z0 + N)) { xs(cr); xs(cr); xs(cr); continue; }
                        const i32 ix = (i32)std::floor(fx), iz = (i32)std::floor(fz);
                        const i32 t = vox.groundTop(ix, iz);
                        if (up) {   // von der Decke hängend: oberste Luft der Halle suchen
                            for (i32 y = v.floorY + 26; y > v.floorY; --y)
                                if (vox.cavernAt(ix, y, iz, t) == 1 && vox.cavernAt(ix, y + 1, iz, t) == 0) { addCrystals({ fx, (f32)y + 1.f, fz }, true, cr, key); break; }
                        } else {
                            const i32 fy = floorAt(fx, fz);
                            if (fy != INT_MIN) addCrystals({ fx, (f32)fy, fz }, false, cr, key);
                        }
                    }
                }
                if (v.x < (f32)x0 || v.x >= (f32)(x0 + N) || v.z < (f32)z0 || v.z >= (f32)(z0 + N)) continue;   // Mitte gehört zu dieser Zelle
                const i32 cy = floorAt(v.x, v.z);
                if (cy == INT_MIN) continue;
                const int mat = hallMat;
                addChest({ std::floor(v.x) + 0.5f, (f32)cy, std::floor(v.z) + 0.5f }, std::round(v.ea / 1.5707963f) * 1.5707963f, mat, rnd(r) < 0.5f, origin, key);
                const f32 fx = v.x + std::sin(v.ea) * 3.f, fz = v.z + std::cos(v.ea) * 3.f;
                const i32 fy = floorAt(fx, fz);
                if (fy != INT_MIN) { Fire fi; fi.pos = { std::floor(fx) + 0.5f, (f32)fy, std::floor(fz) + 0.5f }; fi.seed = rnd(r) * 10.f; fi.cell = key; m_fires.push_back(fi); }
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
    // jede Höhle hat ihre Kiste; je edler sie ist, desto weniger Fackeln führen hin
    const int tunnelMat = pickMaterial(r, true, false);
    const int tunnelTier = kTier[tunnelMat];
    const int maxTorches = tunnelTier >= 5 ? 0 : tunnelTier >= 3 ? 2 : 6;
    // Fackeln an den Wänden entlang der Gänge (Abstand ≥ 9 m)
    int placed = 0;
    for (const Floor& f : floors) {
        if (placed >= maxTorches) break;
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
    // auch in den Gängen hier und da Kristalle
    for (size_t i = 0; i < floors.size() && i < 24; i += 5)
        if (rnd(r) < 0.45f) addCrystals({ (f32)floors[i].x + 0.3f + rnd(r) * 0.4f, (f32)floors[i].y, (f32)floors[i].z + 0.3f + rnd(r) * 0.4f }, false, r, key);
    // Kiste am Ende eines Gangs (wenige offene Richtungen), manchmal mit Lagerfeuer – nur an einer Stelle,
    // die man von draußen auch erreicht (abgeschlossene Hohlräume bekommen keine)
    {
        struct Cand { size_t i; int open; };
        std::vector<Cand> cs;
        for (size_t i = 0; i < std::min<size_t>(floors.size(), 24); ++i) {
            const Floor& f = floors[i];
            int open = 0;
            for (int d = 0; d < 8; ++d) {
                const f32 a = (f32)d * 0.785398f;
                const i32 x = f.x + (i32)std::lround(std::sin(a) * 3.f), z = f.z + (i32)std::lround(std::cos(a) * 3.f);
                if (!solidAt(x, f.y + 1, z)) ++open;
            }
            if (open > 0) cs.push_back({ i, open });
        }
        std::stable_sort(cs.begin(), cs.end(), [](const Cand& a, const Cand& b) { return a.open < b.open; });
        PendingChest pc; pc.cell = key; pc.mat = tunnelMat; pc.seed = xs(r);
        for (const Cand& c : cs) pc.cands.push_back({ floors[c.i].x, floors[c.i].y, floors[c.i].z });
        if (!pc.cands.empty() && placeTunnelChest(pc, vox, origin) < 0) m_pending.push_back(std::move(pc));
    }
}

int Chests::placeTunnelChest(const PendingChest& pc, const VoxelWorld& vox, const WorldOrigin& origin) {
    auto solidAt = [&](i32 x, i32 y, i32 z) {
        const i32 t = vox.surfaceAt(x, z).top;
        return y <= t && !vox.caveAir(x, y, z, t);
    };
    bool waiting = false;
    for (const glm::ivec3& f : pc.cands) {
        const int c = CaveGuide::connected(f, vox);
        if (c < 0) { waiting = true; break; }
        if (std::getenv("WG_CHESTLOG")) { std::printf("Gangkiste %d,%d,%d: %s\n", f.x, f.y, f.z, c ? "erreichbar" : "abgeschlossen"); std::fflush(stdout); }
        if (c == 0) continue;
        u32 r = pc.seed ? pc.seed : 1u;
        glm::vec2 openDir(0.f);
        for (int d = 0; d < 8; ++d) {
            const f32 a = (f32)d * 0.785398f;
            const i32 x = f.x + (i32)std::lround(std::sin(a) * 3.f), z = f.z + (i32)std::lround(std::cos(a) * 3.f);
            if (!solidAt(x, f.y + 1, z)) openDir += glm::vec2(std::sin(a), std::cos(a));
        }
        const f32 yaw = glm::length(openDir) > 0.01f ? std::round(std::atan2(openDir.x, openDir.y) / 1.5707963f) * 1.5707963f : 0.f;   // Vorderseite zum offenen Gang
        bool wide = rnd(r) < 0.35f;
        if (wide) {   // nur, wenn daneben Boden auf gleicher Höhe und Platz ist
            const i32 nx = f.x + (i32)std::lround(std::cos(yaw)), nz = f.z - (i32)std::lround(std::sin(yaw));
            const i32 nt = vox.surfaceAt(nx, nz).top;
            wide = vox.caveAir(nx, f.y, nz, nt) && vox.caveAir(nx, f.y + 1, nz, nt) && !vox.caveAir(nx, f.y - 1, nz, nt);
        }
        glm::vec3 p((f32)f.x + 0.5f, (f32)f.y, (f32)f.z + 0.5f);
        if (wide) { p.x += 0.5f * std::cos(yaw); p.z -= 0.5f * std::sin(yaw); }
        addChest(p, yaw, pc.mat, wide, origin, pc.cell);
        if (rnd(r) < 0.5f && glm::length(openDir) > 0.01f) {   // Lagerfeuer im Gang davor
            const glm::vec2 od = glm::normalize(openDir);
            const i32 fx = (i32)std::floor(p.x + od.x * 2.4f), fz = (i32)std::floor(p.z + od.y * 2.4f);
            const i32 t = vox.surfaceAt(fx, fz).top;
            const i32 ff = vox.caveFloor(fx, fz, t);
            if (ff != INT_MIN && std::abs(ff - f.y) <= 1) {
                Fire fi; fi.pos = { (f32)fx + 0.5f, (f32)ff, (f32)fz + 0.5f }; fi.seed = rnd(r) * 10.f; fi.cell = pc.cell;
                m_fires.push_back(fi);
            }
        }
        return 1;
    }
    return waiting ? -1 : 0;
}

void Chests::update(f32 dt, const glm::vec3& player, const VoxelWorld& vox, const WorldOrigin& origin, f64 originKey) {
    m_time += dt;
    if (originKey != m_originKey) { m_originKey = originKey; clear(); m_parts.clear(); }
    updateParticles(dt, player);
    for (size_t i = 0; i < m_chests.size(); ++i) {   // Deckel: auf, solange man hineinschaut, sonst langsam wieder zu
        Chest& c = m_chests[i];
        if (c.gone >= 0.f) c.gone += dt;
        if ((int)i == m_viewing) c.lid = std::min(1.f, c.lid + dt * 1.6f);
        else c.lid = std::max(0.f, c.lid - dt * 1.1f);
    }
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
            m_glows.erase(std::remove_if(m_glows.begin(), m_glows.end(), [&](const Glow& g) { return g.cell == k; }), m_glows.end());
            m_crystals.erase(std::remove_if(m_crystals.begin(), m_crystals.end(), [&](const CrystalProp& c) { return c.cell == k; }), m_crystals.end());
            it = m_cells.erase(it);
        } else ++it;
    }
    // wartende Gangkisten: sobald die Blöcke dort geladen sind (eine je Bild)
    m_pending.erase(std::remove_if(m_pending.begin(), m_pending.end(), [&](const PendingChest& pc) { return !m_cells.count(pc.cell); }), m_pending.end());
    if (!m_pending.empty()) {
        static size_t rr = 0;
        const size_t i = rr++ % m_pending.size();
        if (placeTunnelChest(m_pending[i], vox, origin) >= 0) m_pending.erase(m_pending.begin() + (std::ptrdiff_t)i);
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
        if (c.gone >= 0.f) continue;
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

bool Chests::inReach(int idx, const glm::vec3& player) const {
    if (idx < 0 || idx >= (int)m_chests.size()) return false;
    const Chest& c = m_chests[(size_t)idx];
    if (c.gone >= 0.f) return false;
    const glm::vec2 d(c.pos.x - player.x, c.pos.z - player.z);
    return std::abs(player.y - c.pos.y) < 2.0f && glm::length(d) < 3.2f + (c.wide ? 0.5f : 0.f);
}

int Chests::pick(f32 mx, f32 my, const glm::mat4& viewProj, f32 sw, f32 sh, const glm::vec3& player) const {
    int best = -1; f32 bd = 1e9f;
    for (size_t i = 0; i < m_chests.size(); ++i) {
        if (!inReach((int)i, player)) continue;
        const Chest& c = m_chests[i];
        const glm::vec4 q = viewProj * glm::vec4(c.pos + glm::vec3(0.f, kH * 0.5f, 0.f), 1.f);
        if (q.w <= 0.05f) continue;
        const f32 sx = (q.x / q.w * 0.5f + 0.5f) * sw, sy = (1.f - (q.y / q.w * 0.5f + 0.5f)) * sh;
        const glm::vec4 q2 = viewProj * glm::vec4(c.pos + glm::vec3(0.f, kH, 0.f), 1.f);   // Größe auf dem Bildschirm (ungefähr)
        const f32 sy2 = (1.f - (q2.y / q2.w * 0.5f + 0.5f)) * sh;
        const f32 r = std::max(40.f, std::abs(sy - sy2) * (c.wide ? 2.6f : 1.6f));
        const f32 d = std::hypot(mx - sx, my - sy);
        if (d < r && d < bd) { bd = d; best = (int)i; }
    }
    return best;
}

void Chests::open(int idx) {
    if (idx < 0 || idx >= (int)m_chests.size() || m_chests[(size_t)idx].opened) return;
    Chest& c = m_chests[(size_t)idx];
    c.opened = true;
    c.items = rollLoot(c.seed, c.mat, c.wide);
    m_opened[c.key] = c.items;
    saveOpened();
}

void Chests::dissolve(int idx) {
    if (idx < 0 || idx >= (int)m_chests.size() || m_chests[(size_t)idx].gone >= 0.f) return;
    Chest& c = m_chests[(size_t)idx];
    c.gone = 0.f;
    // Pixel in den Farben der Kiste steigen auf und verblassen
    static const glm::vec3 kCol[kMaterials] = { { 0.55f, 0.36f, 0.20f }, { 0.50f, 0.52f, 0.56f }, { 0.52f, 0.56f, 0.46f }, { 0.98f, 0.78f, 0.28f },
                                                { 0.80f, 0.84f, 0.90f }, { 0.80f, 0.48f, 0.26f }, { 0.45f, 0.40f, 0.85f }, { 0.40f, 0.55f, 0.45f } };
    const f32 w = halfW(c.wide), fs = std::sin(c.yaw), fc = std::cos(c.yaw);
    for (int k = 0; k < 220; ++k) {
        Particle p; p.kind = 3;
        const f32 lx = (rnd(m_prng) * 2.f - 1.f) * w, lz = (rnd(m_prng) * 2.f - 1.f) * kD, ly = rnd(m_prng) * kH;
        p.p = c.pos + glm::vec3(lx * fc + lz * fs, ly, -lx * fs + lz * fc);
        p.v = glm::vec3((rnd(m_prng) - 0.5f) * 0.6f, 0.4f + rnd(m_prng) * 1.2f, (rnd(m_prng) - 0.5f) * 0.6f);
        p.life = 0.7f + rnd(m_prng) * 0.9f; p.size = 0.035f + rnd(m_prng) * 0.03f;
        p.col = kCol[c.mat] * (0.7f + 0.6f * rnd(m_prng));
        if (rnd(m_prng) < 0.15f) p.col = glm::vec3(1.f, 0.95f, 0.7f);   // ein paar Funkler
        m_parts.push_back(p);
    }
}

u8 Chests::take(int idx, int k) {
    if (idx < 0 || idx >= (int)m_chests.size()) return 0;
    Chest& c = m_chests[(size_t)idx];
    if (k < 0 || k >= (int)c.items.size()) return 0;
    const u8 id = c.items[(size_t)k];
    c.items.erase(c.items.begin() + k);
    m_opened[c.key] = c.items;
    saveOpened();
    return id;
}

void Chests::loadOpened() {
    m_opened.clear();
    FILE* f = std::fopen(prefFile("kisten.txt").c_str(), "rb");
    if (!f) return;
    char line[256];
    while (std::fgets(line, sizeof line, f)) {
        std::string s(line);
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
        if (s.empty()) continue;
        const size_t bar = s.find('|');
        std::vector<u8> items;
        if (bar != std::string::npos)   // Inhalt: je Stück zwei Hex-Ziffern
            for (size_t i = bar + 1; i + 2 <= s.size(); i += 2) items.push_back((u8)std::strtoul(s.substr(i, 2).c_str(), nullptr, 16));
        m_opened[bar == std::string::npos ? s : s.substr(0, bar)] = items;
    }
    std::fclose(f);
}

void Chests::saveOpened() const {
    const std::string p = prefFile("kisten.txt"), part = p + ".part";
    FILE* f = std::fopen(part.c_str(), "wb");
    if (!f) return;
    for (const auto& [k, items] : m_opened) {
        std::fprintf(f, "%s|", k.c_str());
        for (u8 id : items) std::fprintf(f, "%02x", id);
        std::fprintf(f, "\n");
    }
    std::fclose(f);
    std::remove(p.c_str());
    std::rename(part.c_str(), p.c_str());
}

// ── Licht ────────────────────────────────────────────────────
int Chests::lights(const glm::vec3& cam, glm::vec4* out, glm::vec4* col) const {
    struct L { f32 d; glm::vec4 v; glm::vec3 c; };
    std::vector<L> all;
    auto flick = [&](f32 seed, f32 base) {
        // ruhig: nur ein langsames, leichtes Atmen des Lichts (schnelles Flackern macht Kopfschmerzen)
        return base * (1.f + 0.035f * std::sin(m_time * 2.1f + seed) + 0.02f * std::sin(m_time * 3.7f + seed * 2.3f));
    };
    const glm::vec3 fire(1.f, 0.62f, 0.28f);
    for (const Torch& t : m_torches) {
        const glm::vec3 p = glm::length(t.dir) > 0.5f ? t.pos + t.dir * 0.32f + glm::vec3(0.f, 0.22f, 0.f) : t.pos + glm::vec3(0.f, 1.4f, 0.f);
        all.push_back({ glm::distance(p, cam), glm::vec4(p, flick(t.seed, 1.0f)), fire });
    }
    for (const Fire& f : m_fires) {
        const glm::vec3 p = f.pos + glm::vec3(0.f, 0.45f, 0.f);
        all.push_back({ glm::distance(p, cam), glm::vec4(p, flick(f.seed, 1.7f)), fire });
    }
    for (const Glow& g : m_glows) {   // Lava: ruhiges, langsames Pulsieren, tiefes Orange
        const f32 w = 1.25f * (1.f + 0.12f * std::sin(m_time * 1.3f + g.seed));
        all.push_back({ glm::distance(g.pos, cam), glm::vec4(g.pos, w), glm::vec3(1.f, 0.45f, 0.15f) });
    }
    for (const CrystalProp& c : m_crystals) {   // Kristalle: in ihrer Farbe, sanft atmend
        const glm::vec3 p = c.pos + glm::vec3(0.f, c.hang ? -0.6f : 0.6f, 0.f);
        const f32 w = 1.35f * (1.f + 0.15f * std::sin(m_time * 0.9f + c.seed));
        all.push_back({ glm::distance(p, cam), glm::vec4(p, w), kCrystalCol[c.color] });
    }
    if (m_handOn) all.push_back({ 0.f, glm::vec4(m_handPos + glm::vec3(0.f, 0.08f, 0.f), flick(3.7f, 1.25f)), fire });          // Fackel in der Hand: immer dabei
    if (m_wispOn) all.push_back({ 0.1f, glm::vec4(m_wispPos, 1.05f * (1.f + 0.2f * std::sin(m_time * 5.f))), glm::vec3(0.70f, 1.f, 0.42f) });   // Glühwürmchen
    std::sort(all.begin(), all.end(), [](const L& a, const L& b) { return a.d < b.d; });
    int n = 0;
    for (const L& l : all) { if (n >= kMaxLights || l.d > 60.f) break; out[n] = l.v; col[n] = glm::vec4(l.c, 0.f); ++n; }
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
        if (c.gone > 0.75f) continue;   // aufgelöst
        glm::mat4 m = modelOf(c.pos, c.yaw);
        if (c.gone >= 0.f) {   // zerfällt: schrumpft in sich zusammen
            const f32 k = std::clamp(1.f - c.gone / 0.75f, 0.f, 1.f);
            m = glm::scale(glm::translate(m, glm::vec3(0.f, kH * 0.5f * (1.f - k), 0.f)), glm::vec3(k));
        }
        const int w = c.wide ? 1 : 0;
        submitMesh(view, prog, m_body[w][c.mat].vb, m_body[w][c.mat].quads, m, st);
        // Deckel klappt um das hintere Scharnier nach hinten auf (mit kleinem Nachfedern)
        const f32 t = c.lid, e = t < 1.f ? 1.f - (1.f - t) * (1.f - t) : 1.f;
        const f32 ang = -1.85f * e - 0.08f * std::sin(t * 9.f) * (1.f - t);
        const glm::mat4 lm = glm::rotate(glm::translate(m, glm::vec3(0.f, kHb, -kD)), ang, glm::vec3(1, 0, 0));
        submitMesh(view, prog, m_lid[w][c.mat].vb, m_lid[w][c.mat].quads, lm, st);
    }
    (void)flames;
    for (const Torch& t : m_torches) {
        const glm::vec3 d = t.pos - cam;
        if (glm::dot(d, d) > md2) continue;
        if (glm::length(t.dir) > 0.5f) {
            const f32 yaw = std::atan2(t.dir.x, t.dir.z);
            submitMesh(view, prog, m_torchWall.vb, m_torchWall.quads, modelOf(t.pos, yaw), st);
        } else {
            submitMesh(view, prog, m_torchStand.vb, m_torchStand.quads, modelOf(t.pos, t.seed), st);
        }
    }
    if (m_handOn && m_handMesh) {   // Fackel in der Hand: die Stehfackel, klein
        constexpr f32 k = 0.40f;
        const glm::mat4 m = glm::scale(modelOf(m_handPos - glm::vec3(0.f, 1.34f * k, 0.f), m_handYaw), glm::vec3(k));
        submitMesh(view, prog, m_torchStand.vb, m_torchStand.quads, m, st);
    }
    for (const CrystalProp& c : m_crystals) {
        const glm::vec3 d = c.pos - cam;
        if (glm::dot(d, d) > md2) continue;
        glm::mat4 m = modelOf(c.pos, c.yaw);
        if (c.hang) m = glm::rotate(m, 3.14159265f, glm::vec3(1, 0, 0));   // von der Decke nach unten
        const Mesh& me = m_crystal[c.color][c.variant];
        submitMesh(view, prog, me.vb, me.quads, m, st);
    }
    for (const Fire& f : m_fires) {
        const glm::vec3 d = f.pos - cam;
        if (glm::dot(d, d) > md2) continue;
        submitMesh(view, prog, m_fireBase.vb, m_fireBase.quads, modelOf(f.pos, f.seed), st);
    }
}


// ── Feuer als Partikel: Flammen (leuchtend, addiert), Funken, beim Lagerfeuer Rauch ──
namespace {
struct PVert { f32 x, y, z; u32 abgr; f32 u, v; };
bgfx::VertexLayout& pLayout() {
    static bgfx::VertexLayout l;
    static bool init = false;
    if (!init) {
        l.begin().add(bgfx::Attrib::Position, 3, bgfx::AttribType::Float)
                 .add(bgfx::Attrib::Color0, 4, bgfx::AttribType::Uint8, true)
                 .add(bgfx::Attrib::TexCoord0, 2, bgfx::AttribType::Float).end();
        init = true;
    }
    return l;
}
inline u32 packC(const glm::vec4& c) {
    auto b = [](f32 v) { return (u32)std::clamp(v * 255.f + 0.5f, 0.f, 255.f); };
    return b(c.a) << 24 | b(c.b) << 16 | b(c.g) << 8 | b(c.r);
}
// weicher runder Fleck: premult = Farbe schon mit der Deckung gewichtet (für das Addieren)
bgfx::TextureHandle makeDot(bool premult) {
    const int N = 64;
    std::vector<u8> img((size_t)N * N * 4);
    for (int y = 0; y < N; ++y)
        for (int x = 0; x < N; ++x) {
            const f32 dx = ((f32)x + 0.5f) / (f32)N * 2.f - 1.f, dy = ((f32)y + 0.5f) / (f32)N * 2.f - 1.f;
            const f32 r = std::sqrt(dx * dx + dy * dy);
            f32 a = std::clamp(1.f - r, 0.f, 1.f);
            a = a * a * (3.f - 2.f * a);   // weich auslaufend
            u8* q = &img[((size_t)y * N + x) * 4];
            const u8 c = (u8)std::lround(255.f * (premult ? a : 1.f));
            q[0] = q[1] = q[2] = c; q[3] = (u8)std::lround(255.f * a);
        }
    return bgfx::createTexture2D((u16)N, (u16)N, false, 1, bgfx::TextureFormat::RGBA8, BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP,
                                 bgfx::copy(img.data(), (u32)img.size()));
}
} // namespace

void Chests::updateParticles(f32 dt, const glm::vec3& cam) {
    // altern und bewegen
    for (Particle& p : m_parts) {
        p.age += dt;
        p.p += p.v * dt;
        if (m_draftOn && (p.kind == 0 || p.kind == 1)) p.v += m_draft * (0.9f * dt);   // Luftzug: Flammen neigen sich zum Ausgang
        if (p.kind == 1) { p.v.x += (0.25f - p.v.x) * dt * 0.4f; p.v *= 1.f - 0.12f * dt; }   // Rauch treibt leicht mit dem Wind
        else if (p.kind == 4) { p.v *= 1.f - 0.8f * dt; }   // Glimmer: schweben
        else if (p.kind == 0) {   // Flammen züngeln (große des Lagerfeuers ruhiger)
            const f32 j = p.size > 0.22f ? 0.5f : 1.6f;
            p.v.x += (rnd(m_prng) - 0.5f) * dt * j; p.v.z += (rnd(m_prng) - 0.5f) * dt * j;
        }
        else if (p.kind == 3) { p.v *= 1.f - 1.5f * dt; p.v.y += 0.4f * dt; }   // Pixel schweben davon
        else p.v.y -= 1.2f * dt;   // Funken werden langsamer
    }
    m_parts.erase(std::remove_if(m_parts.begin(), m_parts.end(), [](const Particle& p) { return p.age >= p.life; }), m_parts.end());
    if (m_parts.size() > 3000) return;
    auto emit = [&](f32& acc, f32 rate, auto&& make) {
        acc += rate * dt;
        while (acc >= 1.f) { acc -= 1.f; m_parts.push_back(make()); }
    };
    auto jitter = [&](f32 r) { const f32 a = rnd(m_prng) * 6.2831853f, d = std::sqrt(rnd(m_prng)) * r; return glm::vec3(std::sin(a) * d, 0.f, std::cos(a) * d); };
    for (Torch& t : m_torches) {
        if (glm::distance(t.pos, cam) > 45.f) continue;
        const glm::vec3 base = glm::length(t.dir) > 0.5f ? t.pos + t.dir * 0.32f + glm::vec3(0.f, 0.17f, 0.f) : t.pos + glm::vec3(0.f, 1.34f, 0.f);
        emit(t.acc, 38.f, [&] {
            Particle p; p.kind = 0; p.p = base + jitter(0.05f);
            p.v = glm::vec3((rnd(m_prng) - 0.5f) * 0.15f, 0.55f + rnd(m_prng) * 0.45f, (rnd(m_prng) - 0.5f) * 0.15f);
            p.life = 0.35f + rnd(m_prng) * 0.3f; p.size = 0.13f + rnd(m_prng) * 0.06f; return p;
        });
        emit(t.acc2, 1.2f, [&] {   // hin und wieder ein Funke
            Particle p; p.kind = 2; p.p = base + jitter(0.04f);
            p.v = glm::vec3((rnd(m_prng) - 0.5f) * 0.5f, 1.2f + rnd(m_prng), (rnd(m_prng) - 0.5f) * 0.5f);
            p.life = 0.5f + rnd(m_prng) * 0.5f; p.size = 0.025f; return p;
        });
    }
    if (m_handOn && m_handMesh) {   // Fackel in der Hand
        emit(m_handAcc, 30.f, [&] {
            Particle p; p.kind = 0; p.p = m_handPos + jitter(0.035f);
            p.v = glm::vec3((rnd(m_prng) - 0.5f) * 0.12f, 0.5f + rnd(m_prng) * 0.4f, (rnd(m_prng) - 0.5f) * 0.12f);
            p.life = 0.28f + rnd(m_prng) * 0.22f; p.size = 0.08f + rnd(m_prng) * 0.04f; return p;
        });
        emit(m_handAcc2, 0.8f, [&] {
            Particle p; p.kind = 2; p.p = m_handPos + jitter(0.03f);
            p.v = glm::vec3((rnd(m_prng) - 0.5f) * 0.4f, 1.0f + rnd(m_prng), (rnd(m_prng) - 0.5f) * 0.4f);
            p.life = 0.5f + rnd(m_prng) * 0.4f; p.size = 0.02f; return p;
        });
    }
    if (m_wispOn) {   // Glühwürmchen: leuchtender Schweif
        emit(m_wispAcc, 34.f, [&] {
            Particle p; p.kind = 4; p.p = m_wispPos + jitter(0.06f) + glm::vec3(0.f, (rnd(m_prng) - 0.5f) * 0.1f, 0.f);
            p.v = glm::vec3((rnd(m_prng) - 0.5f) * 0.2f, (rnd(m_prng) - 0.5f) * 0.2f, (rnd(m_prng) - 0.5f) * 0.2f);
            p.life = 0.5f + rnd(m_prng) * 0.4f; p.size = rnd(m_prng) < 0.2f ? 0.11f : 0.05f; p.col = glm::vec3(0.72f, 1.f, 0.40f); return p;
        });
    }
    if (m_draftOn) {   // Luftzug: feine Stäubchen treiben zum Ausgang
        emit(m_draftAcc, 9.f, [&] {
            Particle p; p.kind = 4;
            p.p = m_draftAt + glm::vec3((rnd(m_prng) - 0.5f) * 7.f, 0.3f + rnd(m_prng) * 1.8f, (rnd(m_prng) - 0.5f) * 7.f);
            p.v = m_draft * (0.7f + rnd(m_prng) * 0.6f) + glm::vec3(0.f, (rnd(m_prng) - 0.5f) * 0.1f, 0.f);
            p.life = 2.5f + rnd(m_prng) * 2.f; p.size = 0.022f + rnd(m_prng) * 0.015f; p.col = glm::vec3(0.85f, 0.82f, 0.70f) * 0.55f; p.seed = 1.f; return p;
        });
    }
    for (Glow& g : m_glows) {   // Lava: Funken und kleine Flämmchen steigen auf
        if (glm::distance(g.pos, cam) > 40.f) continue;
        emit(g.acc, 3.5f, [&] {
            Particle p; p.kind = rnd(m_prng) < 0.6f ? 2 : 0; p.p = g.pos + glm::vec3(0.f, -1.15f, 0.f) + jitter(2.2f);
            p.v = glm::vec3((rnd(m_prng) - 0.5f) * 0.3f, p.kind == 2 ? 1.0f + rnd(m_prng) : 0.4f + rnd(m_prng) * 0.3f, (rnd(m_prng) - 0.5f) * 0.3f);
            p.life = p.kind == 2 ? 0.9f + rnd(m_prng) * 0.6f : 0.5f; p.size = p.kind == 2 ? 0.035f : 0.16f; return p;
        });
    }
    for (Fire& f : m_fires) {
        if (glm::distance(f.pos, cam) > 55.f) continue;
        const glm::vec3 base = f.pos + glm::vec3(0.f, 0.08f, 0.f);
        emit(f.acc, 55.f, [&] {   // ruhig lodernd: weniger, langsamer, länger
            Particle p; p.kind = 0; p.p = base + jitter(0.28f);
            const f32 c = 1.f - glm::length(glm::vec2(p.p.x - base.x, p.p.z - base.z)) / 0.28f;   // in der Mitte höher
            p.v = glm::vec3((base.x - p.p.x) * 0.45f, 0.38f + c * 0.45f + rnd(m_prng) * 0.2f, (base.z - p.p.z) * 0.45f);
            p.life = 0.8f + rnd(m_prng) * 0.5f; p.size = 0.28f + rnd(m_prng) * 0.12f + 0.1f * c; return p;
        });
        emit(f.acc2, 2.0f, [&] {
            Particle p; p.kind = 2; p.p = base + jitter(0.25f);
            p.v = glm::vec3((rnd(m_prng) - 0.5f) * 0.8f, 1.8f + rnd(m_prng) * 1.4f, (rnd(m_prng) - 0.5f) * 0.8f);
            p.life = 0.8f + rnd(m_prng) * 0.8f; p.size = 0.03f; return p;
        });
        emit(f.acc3, 7.f, [&] {   // leichter Rauch steigt auf
            Particle p; p.kind = 1; p.p = base + glm::vec3(0.f, 0.9f, 0.f) + jitter(0.15f);
            p.v = glm::vec3((rnd(m_prng) - 0.5f) * 0.12f, 0.45f + rnd(m_prng) * 0.25f, (rnd(m_prng) - 0.5f) * 0.12f);
            p.life = 3.5f + rnd(m_prng) * 2.0f; p.size = 0.30f; p.seed = rnd(m_prng) * 6.28f; return p;
        });
    }
}

void Chests::drawParticles(bgfx::ViewId view, const glm::vec3& cam, const glm::vec3& camFwd, f32 ambient) const {
    if (m_parts.empty() || !bgfx::isValid(m_pProg)) return;
    const glm::vec3 right = glm::normalize(glm::cross(camFwd, glm::vec3(0, 1, 0)));
    const glm::vec3 up = glm::normalize(glm::cross(right, camFwd));
    auto batch = [&](int kindSel, bgfx::TextureHandle tex, u64 state, bool sortBack) {
        std::vector<const Particle*> list;
        for (const Particle& p : m_parts)
            if (kindSel == 3 ? p.kind == 3 : (p.kind != 3 && (kindSel == 1) == (p.kind == 1))) list.push_back(&p);
        if (list.empty()) return;
        if (sortBack) std::sort(list.begin(), list.end(), [&](const Particle* a, const Particle* b) {
            return glm::dot(a->p - cam, a->p - cam) > glm::dot(b->p - cam, b->p - cam); });
        const u32 nv = (u32)list.size() * 4, ni = (u32)list.size() * 6;
        if (bgfx::getAvailTransientVertexBuffer(nv, pLayout()) < nv || bgfx::getAvailTransientIndexBuffer(ni) < ni) return;
        bgfx::TransientVertexBuffer tvb; bgfx::TransientIndexBuffer tib;
        bgfx::allocTransientVertexBuffer(&tvb, nv, pLayout());
        bgfx::allocTransientIndexBuffer(&tib, ni);
        PVert* v = (PVert*)tvb.data; u16* id = (u16*)tib.data;
        for (u32 i = 0; i < (u32)list.size(); ++i) {
            const Particle& p = *list[i];
            const f32 t = std::clamp(p.age / p.life, 0.f, 1.f);
            glm::vec4 c; f32 sz = p.size;
            if (p.kind == 0) {   // Flamme: heller Kern → orange → dunkelrot, schrumpft nach oben
                const glm::vec3 core(1.f, 0.93f, 0.62f), mid(1.f, 0.50f, 0.12f), end(0.65f, 0.12f, 0.03f);
                const glm::vec3 col = t < 0.25f ? glm::mix(core, mid, t / 0.25f) : glm::mix(mid, end, (t - 0.25f) / 0.75f);
                const f32 a = std::pow(1.f - t, 1.3f) * std::min(1.f, p.age * 18.f) * (p.size > 0.22f ? 0.22f : 0.38f);   // viele überlagern sich: einzeln schwach
                c = glm::vec4(col * a, a);
                sz *= 1.f - 0.55f * t;
            } else if (p.kind == 4) {   // Glimmer: Glühwürmchen, Stäubchen im Luftzug
                const f32 a = std::sin(3.14159f * t) * (p.seed > 0.5f ? 0.8f : 1.f);
                c = glm::vec4(p.col * a, a);
            } else if (p.kind == 2) {   // Funke
                const f32 a = 1.f - t;
                c = glm::vec4(glm::vec3(1.f, 0.72f, 0.30f) * a, a);
            } else if (p.kind == 3) {   // Pixel der aufgelösten Kiste
                const f32 a = 1.f - t * t;
                c = glm::vec4(p.col * (0.35f + 0.65f * ambient), a);
            } else {   // Rauch: blassgrau, wird größer und verblasst; bei Nacht dunkler
                const f32 a = 0.22f * std::sin(3.14159f * std::min(1.f, t * 1.15f)) * (1.f - t * 0.3f);
                const glm::vec3 g = glm::vec3(0.62f, 0.62f, 0.64f) * (0.25f + 0.75f * ambient);
                c = glm::vec4(g, a);
                sz = p.size + t * 1.1f;
            }
            const f32 rot = p.kind == 1 ? p.seed + p.age * 0.3f : p.kind == 3 ? p.age * 4.f + p.size * 100.f : 0.f;   // Rauch dreht sich langsam, Pixel trudeln
            const glm::vec3 r = (right * std::cos(rot) + up * std::sin(rot)) * sz, u = (up * std::cos(rot) - right * std::sin(rot)) * sz;
            const u32 cc = packC(c);
            const glm::vec3 q[4] = { p.p - r + u, p.p + r + u, p.p + r - u, p.p - r - u };
            const f32 uu[4] = { 0, 1, 1, 0 }, vv[4] = { 0, 0, 1, 1 };
            for (int k = 0; k < 4; ++k) v[i * 4 + k] = { q[k].x, q[k].y, q[k].z, cc, uu[k], vv[k] };
            const u16 b = (u16)(i * 4);
            const u16 tri[6] = { b, (u16)(b + 1), (u16)(b + 2), b, (u16)(b + 2), (u16)(b + 3) };
            for (int k = 0; k < 6; ++k) id[i * 6 + k] = tri[k];
        }
        const glm::mat4 I(1.f);
        bgfx::setTransform(&I[0][0]);
        bgfx::setVertexBuffer(0, &tvb);
        bgfx::setIndexBuffer(&tib);
        bgfx::setTexture(0, m_pSampler, tex);
        bgfx::setState(state);
        bgfx::submit(view, m_pProg);
    };
    // erst der Rauch (normal gemischt, von hinten nach vorn), dann Flammen und Funken (leuchtend addiert)
    batch(1, m_dotAlpha, BGFX_STATE_WRITE_RGB | BGFX_STATE_DEPTH_TEST_LESS | BGFX_STATE_BLEND_ALPHA, true);
    batch(0, m_dotAdd, BGFX_STATE_WRITE_RGB | BGFX_STATE_DEPTH_TEST_LESS | BGFX_STATE_BLEND_ADD, false);
    batch(3, m_square, BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS | BGFX_STATE_BLEND_ALPHA, true);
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
