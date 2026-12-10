#include "world/Animals.h"
#include "character/BlockFigure.h"   // FigVertex (gleiche Vertexform und derselbe Shader wie die Figuren)
#include "voxel/VoxelWorld.h"
#include "voxel/Blocks.h"
#include "renderer/Texture.h"
#include "renderer/Shaders.h"
#include "sky/Clouds.h"

#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace wg {

namespace {

constexpr f32 kTex = 1024.f;
constexpr f32 kPi = 3.14159265f;

struct Rect { f32 x0, y0, x1, y1; };   // x1 < x0: gespiegelt
// Flächen: +x, −x, +y (oben), −y (unten), +z (vorn), −z (hinten)
struct Faces { Rect f[6]; };

void addBox(std::vector<FigVertex>& v, glm::vec3 a, glm::vec3 b, const Faces& fc) {
    auto uv = [&](const Rect& r, f32 s, f32 t) {
        const f32 in = 1.5f;
        const f32 lo = std::min(r.x0, r.x1), hi = std::max(r.x0, r.x1);
        const f32 u = r.x1 < r.x0 ? hi - in - (hi - lo - 2.f * in) * s : lo + in + (hi - lo - 2.f * in) * s;
        return glm::vec2(u / kTex, (r.y0 + in + (r.y1 - r.y0 - 2.f * in) * t) / kTex);
    };
    auto quad = [&](const glm::vec3& n, const Rect& r, glm::vec3 c0, glm::vec3 c1, glm::vec3 c2, glm::vec3 c3) {
        const glm::vec3 cs[4] = { c0, c1, c2, c3 };
        const glm::vec2 ts[4] = { uv(r, 0, 0), uv(r, 1, 0), uv(r, 1, 1), uv(r, 0, 1) };
        for (int k = 0; k < 4; ++k) v.push_back({ cs[k].x, cs[k].y, cs[k].z, n.x, n.y, n.z, ts[k].x, ts[k].y });
    };
    quad({ 1, 0, 0 }, fc.f[0], { b.x, b.y, b.z }, { b.x, b.y, a.z }, { b.x, a.y, a.z }, { b.x, a.y, b.z });
    quad({ -1, 0, 0 }, fc.f[1], { a.x, b.y, a.z }, { a.x, b.y, b.z }, { a.x, a.y, b.z }, { a.x, a.y, a.z });
    quad({ 0, 1, 0 }, fc.f[2], { a.x, b.y, a.z }, { b.x, b.y, a.z }, { b.x, b.y, b.z }, { a.x, b.y, b.z });
    quad({ 0, -1, 0 }, fc.f[3], { a.x, a.y, b.z }, { b.x, a.y, b.z }, { b.x, a.y, a.z }, { a.x, a.y, a.z });
    quad({ 0, 0, 1 }, fc.f[4], { a.x, b.y, b.z }, { b.x, b.y, b.z }, { b.x, a.y, b.z }, { a.x, a.y, b.z });
    quad({ 0, 0, -1 }, fc.f[5], { b.x, b.y, a.z }, { a.x, b.y, a.z }, { a.x, a.y, a.z }, { b.x, a.y, a.z });
}

Rect mir(const Rect& r) { return { r.x1, r.y0, r.x0, r.y1 }; }

// Rumpf: Seiten = Seitenansicht (Kopf im Bild links = vorn), sonst Fell aus der Mitte
Faces bodyFaces(const Rect& side, const Rect& fur, const Rect& belly) {
    return { { side, mir(side), fur, belly, fur, fur } };
}
Faces allFaces(const Rect& r) { return { { r, r, r, r, r, r } }; }
// Kopf aus dem Kreuz: Seiten links/rechts, oben, vorn = Gesicht
Faces headFaces(const Rect& face, const Rect& sideL, const Rect& sideR, const Rect& top, const Rect& bottom) {
    return { { sideR, sideL, top, bottom, face, top } };
}

inline f32 lumOf(const u8* p) { return 0.30f * p[0] + 0.59f * p[1] + 0.11f * p[2]; }
inline bool inR(int x, int y, int x0, int y0, int x1, int y1) { return x >= x0 && x < x1 && y >= y0 && y < y1; }
// Pferdebereich im Tileset (Kopfkreuz, Hals/Mähne, Rumpf, Beine, Schweif)
inline bool horseArea(int x, int y) { return inR(x, y, 560, 40, 980, 360) || inR(x, y, 560, 355, 985, 530); }
inline bool horseFace(int x, int y) { return inR(x, y, 702, 184, 833, 345); }
constexpr int kEyeX = 996, kEyeY = 996;   // eigenes Augenfeld (16 × 16) in einer freien Ecke

// Pferd aufbereiten: helle Reste des Hintergrunds am Rand von Körper und Beinen mit Fell füllen,
// die gemalten Augen von der Stirn nehmen (sie sitzen jetzt als kleine Quader seitlich am Kopf)
void prepareHorse(std::vector<u8>& img, int w) {
    std::vector<u8> bad((size_t)w * w, 0);
    for (int y = 40; y < 530; ++y)
        for (int x = 560; x < 985; ++x) {
            if (!horseArea(x, y)) continue;
            const u8* p = &img[((size_t)y * w + x) * 4];
            const int mx = std::max(p[0], std::max(p[1], p[2])), mn = std::min(p[0], std::min(p[1], p[2]));
            const bool pale = (lumOf(p) > 165.f && mx - mn < 60) || (lumOf(p) > 95.f && mx - mn < 40);   // auch graue Glanzstellen
            const bool eye = inR(x, y, 712, 224, 740, 250) || inR(x, y, 795, 224, 823, 250);
            if (horseFace(x, y)) { if (eye && (lumOf(p) < 75.f || pale)) bad[(size_t)y * w + x] = 1; }   // Blesse bleibt
            else if (pale) bad[(size_t)y * w + x] = 1;
        }
    for (int it = 0; it < 24; ++it) {   // von außen nach innen mit dem Mittel der guten Nachbarn füllen
        bool any = false;
        std::vector<u8> nb = bad;
        for (int y = 41; y < 529; ++y)
            for (int x = 561; x < 984; ++x) {
                if (!bad[(size_t)y * w + x]) continue;
                int r = 0, g = 0, b = 0, n = 0;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (bad[(size_t)(y + dy) * w + x + dx]) continue;
                        const u8* q = &img[((size_t)(y + dy) * w + x + dx) * 4];
                        r += q[0]; g += q[1]; b += q[2]; ++n;
                    }
                if (n < 2) { any = true; continue; }
                u8* p = &img[((size_t)y * w + x) * 4];
                p[0] = (u8)(r / n); p[1] = (u8)(g / n); p[2] = (u8)(b / n);
                nb[(size_t)y * w + x] = 0;
            }
        bad.swap(nb);
        if (!any) break;
    }
    // Auge: dunkelbraune Iris mit Glanzpunkt, Lidrand
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 16; ++x) {
            u8* p = &img[((size_t)(kEyeY + y) * w + kEyeX + x) * 4];
            const bool rim = x < 2 || x > 13 || y < 2 || y > 13;
            const bool glint = x >= 4 && x < 8 && y >= 4 && y < 8;
            const u8 c[3] = { (u8)(glint ? 236 : rim ? 70 : 34), (u8)(glint ? 232 : rim ? 44 : 22), (u8)(glint ? 226 : rim ? 30 : 18) };
            p[0] = c[0]; p[1] = c[1]; p[2] = c[2]; p[3] = 255;
        }
}

// Hund: helle Reste des Hintergrunds an Beinen und Rumpf mit Fellfarbe füllen
void prepareDog(std::vector<u8>& img, int w) {
    const int X0 = 600, X1 = 1000, Y0 = 575, Y1 = 990;
    std::vector<u8> bad((size_t)w * w, 0);
    for (int y = Y0; y < Y1; ++y)
        for (int x = X0; x < X1; ++x) {
            if (inR(x, y, 718, 648, 801, 755)) continue;   // Gesicht bleibt
            const u8* p = &img[((size_t)y * w + x) * 4];
            const int mx = std::max(p[0], std::max(p[1], p[2])), mn = std::min(p[0], std::min(p[1], p[2]));
            if ((lumOf(p) > 170.f && mx - mn < 70) || (lumOf(p) > 120.f && mx - mn < 30)) bad[(size_t)y * w + x] = 1;
        }
    for (int it = 0; it < 30; ++it) {
        bool any = false;
        std::vector<u8> nb = bad;
        for (int y = Y0 + 1; y < Y1 - 1; ++y)
            for (int x = X0 + 1; x < X1 - 1; ++x) {
                if (!bad[(size_t)y * w + x]) continue;
                int r = 0, g = 0, b = 0, n = 0;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (bad[(size_t)(y + dy) * w + x + dx]) continue;
                        const u8* q = &img[((size_t)(y + dy) * w + x + dx) * 4];
                        r += q[0]; g += q[1]; b += q[2]; ++n;
                    }
                if (n < 2) { any = true; continue; }
                u8* p = &img[((size_t)y * w + x) * 4];
                p[0] = (u8)(r / n); p[1] = (u8)(g / n); p[2] = (u8)(b / n);
                nb[(size_t)y * w + x] = 0;
            }
        bad.swap(nb);
        if (!any) break;
    }
}

inline f32 vnoise(f32 x, f32 y, u32 salt) {   // weiches Wertrauschen für Scheckflecken
    const int xi = (int)std::floor(x), yi = (int)std::floor(y);
    const f32 fx = x - xi, fy = y - yi;
    auto hv = [&](int a, int b) { u32 h = (u32)a * 374761393u + (u32)b * 668265263u + salt * 2246822519u; h = (h ^ (h >> 13)) * 1274126177u; return (f32)((h ^ (h >> 16)) & 0xFFFF) / 65535.f; };
    const f32 sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy);
    return (hv(xi, yi) * (1 - sx) + hv(xi + 1, yi) * sx) * (1 - sy) + (hv(xi, yi + 1) * (1 - sx) + hv(xi + 1, yi + 1) * sx) * sy;
}

// Fellvarianten: 1 Rappe (schwarz), 2 Schecke (braun mit großen weißen Flecken)
void horseCoat(std::vector<u8>& img, int w, int coat) {
    const f32 furL = 118.f;
    for (int y = 40; y < 530; ++y)
        for (int x = 560; x < 985; ++x) {
            if (!horseArea(x, y)) continue;
            u8* p = &img[((size_t)y * w + x) * 4];
            const f32 L = lumOf(p);
            const bool blaze = horseFace(x, y) && L > 180.f;
            if (blaze) continue;
            if (coat == 1) {
                const f32 k = std::clamp(L / furL, 0.25f, 1.6f);
                p[0] = (u8)std::clamp(58.f * k, 0.f, 255.f); p[1] = (u8)std::clamp(50.f * k, 0.f, 255.f); p[2] = (u8)std::clamp(52.f * k, 0.f, 255.f);
            } else if (coat == 2) {
                if (L < 72.f) continue;   // Mähne, Schweif, Hufe bleiben dunkel
                const f32 n = 0.65f * vnoise(x / 34.f, y / 34.f, 3) + 0.35f * vnoise(x / 13.f, y / 13.f, 5);
                if (n < 0.56f) continue;
                const f32 k = std::clamp(L / furL, 0.7f, 1.15f);
                p[0] = (u8)std::clamp(236.f * k, 0.f, 255.f); p[1] = (u8)std::clamp(230.f * k, 0.f, 255.f); p[2] = (u8)std::clamp(220.f * k, 0.f, 255.f);
            }
        }
}

inline u32 xs(u32& s) { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
inline f32 rnd(u32& s) { return (f32)(xs(s) & 0xFFFFFF) / 16777216.f; }
inline f32 hash01(i32 x, i32 z, u32 salt) {
    u32 h = (u32)x * 73856093u ^ (u32)z * 19349663u ^ salt * 83492791u;
    h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;
    return (f32)(h & 0xFFFFFF) / 16777216.f;
}
inline glm::mat4 T(const glm::vec3& v) { return glm::translate(glm::mat4(1.f), v); }
inline glm::mat4 Rx(f32 a) { return glm::rotate(glm::mat4(1.f), a, glm::vec3(1, 0, 0)); }
inline glm::mat4 Ry(f32 a) { return glm::rotate(glm::mat4(1.f), a, glm::vec3(0, 1, 0)); }
inline f32 angDiff(f32 a, f32 b) { f32 d = std::fmod(a - b + kPi, 2.f * kPi); if (d < 0) d += 2.f * kPi; return d - kPi; }

constexpr f32 kHerdCell = 192.f, kPetCell = 150.f;
constexpr f32 kRadius[4] = { 0.5f, 0.75f, 0.2f, 0.3f };   // Platzbedarf je Art (Schaf, Pferd, Katze, Hund)
constexpr f32 kSpawnR = 230.f, kDespawnR = 330.f;

} // namespace

Animals::~Animals() { release(); }

void Animals::release() {
    for (Model& m : m_model)
        for (Mesh& p : m.part) { if (bgfx::isValid(p.vb)) bgfx::destroy(p.vb); p.vb = BGFX_INVALID_HANDLE; p.quads = 0; }
    if (bgfx::isValid(m_ib)) bgfx::destroy(m_ib);
    if (bgfx::isValid(m_tex)) bgfx::destroy(m_tex);
    for (auto& t : m_horseTex) { if (bgfx::isValid(t)) bgfx::destroy(t); t = BGFX_INVALID_HANDLE; }
    if (bgfx::isValid(m_sampler)) bgfx::destroy(m_sampler);
    m_ib = BGFX_INVALID_HANDLE; m_tex = BGFX_INVALID_HANDLE; m_sampler = BGFX_INVALID_HANDLE;
}

bool Animals::init(const std::string& skinFile) {
    release();
    {
        std::vector<u8> img; int w = 0, h = 0;
        if (loadImageFilled(skinFile, 242, 245, 238, 40, img, w, h) && w == 1024 && h == 1024) {
            prepareHorse(img, w);
            prepareDog(img, w);
            const u64 fl = BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP;
            for (int c = 1; c <= 2; ++c) { std::vector<u8> v = img; horseCoat(v, w, c); m_horseTex[c - 1] = createTextureRGBA(std::move(v), w, h, fl); }
            m_tex = createTextureRGBA(std::move(img), w, h, fl);
        }
    }
    m_sampler = bgfx::createUniform("s_skin", bgfx::UniformType::Sampler);
    auto mesh = [&](Mesh& m, glm::vec3 pivot, std::initializer_list<std::pair<std::pair<glm::vec3, glm::vec3>, Faces>> boxes, f32 pitch = 0.f) {
        std::vector<FigVertex> v;
        for (const auto& b : boxes) addBox(v, b.first.first, b.first.second, b.second);
        m.quads = (u32)(v.size() / 4);
        m.pivot = pivot;
        m.pitch = pitch;
        m.vb = bgfx::createVertexBuffer(bgfx::copy(v.data(), (u32)(v.size() * sizeof(FigVertex))), FigVertex::layout);
    };
    auto legs = [&](Model& M, f32 hx, f32 hy, f32 hz, f32 w, const Rect& r) {
        const Faces f = allFaces(r);
        const glm::vec3 a(-w, -hy, -w), b(w, 0.f, w);
        mesh(M.part[PLegFL], { hx, hy, hz }, { { { a, b }, f } });
        mesh(M.part[PLegFR], { -hx, hy, hz }, { { { a, b }, f } });
        mesh(M.part[PLegBL], { hx, hy, -hz }, { { { a, b }, f } });
        mesh(M.part[PLegBR], { -hx, hy, -hz }, { { { a, b }, f } });
    };

    {   // Schaf: wolliger Rumpf, kurze Beine (Kopfhöhe ~1 m)
        Model& M = m_model[Sheep];
        const Rect fur{ 200, 380, 300, 440 };
        mesh(M.part[PBody], { 0.f, 0.66f, 0.f }, { { { { -0.3f, -0.25f, -0.45f }, { 0.3f, 0.25f, 0.45f } },
                                                     bodyFaces({ 170, 358, 330, 462 }, fur, { 200, 440, 300, 460 }) } });
        mesh(M.part[PHead], { 0.f, 0.80f, 0.42f }, { { { { -0.18f, -0.18f, -0.04f }, { 0.18f, 0.20f, 0.32f } },
                                                       headFaces({ 198, 182, 316, 325 }, { 59, 182, 190, 320 }, { 322, 182, 453, 320 },
                                                                 { 190, 52, 322, 180 }, { 205, 300, 310, 330 }) } }, 0.15f);
        mesh(M.part[PTail], { 0.f, 0.80f, -0.45f }, { { { { -0.07f, -0.2f, -0.1f }, { 0.07f, 0.0f, 0.02f } },
                                                        allFaces({ 404, 378, 465, 460 }) } }, 0.2f);
        legs(M, 0.17f, 0.42f, 0.30f, 0.075f, { 54, 382, 104, 516 });
        M.walk = 0.8f; M.run = 2.2f; M.stride = 0.35f; M.legAmp = 0.55f;
    }
    {   // Pferd: Widerrist ~1,55 m, langer Hals, Kopf vorn unten
        Model& M = m_model[Horse];
        const Rect fur{ 700, 385, 780, 430 };
        mesh(M.part[PBody], { 0.f, 1.24f, 0.f }, { { { { -0.3f, -0.3f, -0.8f }, { 0.3f, 0.3f, 0.8f } },
                                                     bodyFaces({ 640, 368, 836, 447 }, fur, { 700, 430, 780, 445 }) } });
        const Rect mane{ 748, 60, 790, 180 };
        mesh(M.part[PNeck], { 0.f, 1.38f, 0.64f }, { { { { -0.15f, 0.f, -0.24f }, { 0.15f, 0.80f, 0.2f } },
                                                       Faces{ { fur, mir(fur), mane, fur, fur, mane } } } }, 0.45f);
        // Kopf am oberen Ende des Halses (Drehpunkt im Halsraum): lang entlang −y, so gekippt, dass das Maul
        // nach vorn unten zeigt – das Gesicht (Blesse) liegt dann oben vorn wie beim echten Pferd
        mesh(M.part[PHead], { 0.f, 0.72f, 0.04f }, { { { { -0.16f, -0.66f, -0.14f }, { 0.16f, 0.08f, 0.24f } },
                                                     headFaces({ 702, 184, 833, 345 }, { 571, 184, 702, 320 }, { 833, 184, 964, 320 },
                                                               { 702, 52, 833, 182 }, { 745, 320, 795, 345 }) },
                                                     // Ohren am Genick, nach oben gestellt
                                                     { { { 0.04f, -0.07f, 0.22f }, { 0.13f, 0.03f, 0.40f } }, allFaces({ 705, 390, 775, 428 }) },
                                                     { { { -0.13f, -0.07f, 0.22f }, { -0.04f, 0.03f, 0.40f } }, allFaces({ 705, 390, 775, 428 }) },
                                                     { { { 0.06f, -0.05f, 0.40f }, { 0.11f, 0.01f, 0.46f } }, allFaces({ 748, 60, 790, 180 }) },
                                                     { { { -0.11f, -0.05f, 0.40f }, { -0.06f, 0.01f, 0.46f } }, allFaces({ 748, 60, 790, 180 }) },
                                                     // Augen seitlich am Kopf (wie beim echten Pferd)
                                                     { { { 0.155f, -0.21f, 0.06f }, { 0.178f, -0.13f, 0.15f } }, allFaces({ kEyeX, kEyeY, kEyeX + 16, kEyeY + 16 }) },
                                                     { { { -0.178f, -0.21f, 0.06f }, { -0.155f, -0.13f, 0.15f } }, allFaces({ kEyeX, kEyeY, kEyeX + 16, kEyeY + 16 }) } }, -1.75f);
        mesh(M.part[PTail], { 0.f, 1.48f, -0.8f }, { { { { -0.08f, -0.75f, -0.14f }, { 0.08f, 0.02f, 0.03f } },
                                                       allFaces({ 920, 364, 968, 488 }) } }, 0.22f);
        legs(M, 0.19f, 0.94f, 0.62f, 0.1f, { 567, 366, 615, 522 });
        M.walk = 1.4f; M.run = 4.5f; M.stride = 0.8f; M.legAmp = 0.45f;
    }
    {   // Katze: klein, langer Schwanz nach oben
        Model& M = m_model[Cat];
        const Rect fur{ 240, 850, 300, 880 };
        mesh(M.part[PBody], { 0.f, 0.27f, 0.f }, { { { { -0.1f, -0.085f, -0.24f }, { 0.1f, 0.085f, 0.24f } },
                                                     bodyFaces({ 205, 840, 330, 918 }, fur, { 240, 905, 300, 918 }) } });
        mesh(M.part[PHead], { 0.f, 0.36f, 0.23f }, { { { { -0.09f, -0.07f, -0.03f }, { 0.09f, 0.15f, 0.15f } },
                                                       headFaces({ 215, 655, 293, 754 }, { 103, 677, 215, 754 }, { 293, 677, 405, 754 },
                                                                 { 216, 596, 293, 672 }, { 216, 756, 293, 820 }) } });
        mesh(M.part[PTail], { 0.f, 0.32f, -0.24f }, { { { { -0.022f, -0.022f, -0.36f }, { 0.022f, 0.022f, 0.f } },
                                                        Faces{ { { 334, 861, 478, 884 }, mir({ 334, 861, 478, 884 }), { 334, 861, 478, 870 },
                                                                 { 334, 875, 478, 884 }, { 440, 861, 478, 884 }, { 334, 861, 360, 884 } } } } }, 0.75f);
        legs(M, 0.065f, 0.185f, 0.17f, 0.032f, { 52, 848, 94, 972 });
        M.walk = 0.8f; M.run = 3.2f; M.stride = 0.22f; M.legAmp = 0.6f;
    }
    {   // Hund: mittelgroß, Halsband, Schwanz wedelt
        Model& M = m_model[Dog];
        const Rect fur{ 720, 860, 800, 895 };
        mesh(M.part[PBody], { 0.f, 0.44f, 0.f }, { { { { -0.14f, -0.12f, -0.32f }, { 0.14f, 0.12f, 0.32f } },
                                                     bodyFaces({ 668, 842, 846, 920 }, fur, { 730, 905, 790, 918 }) } });
        mesh(M.part[PHead], { 0.f, 0.58f, 0.32f }, { { { { -0.125f, -0.12f, -0.04f }, { 0.125f, 0.18f, 0.2f } },
                                                       headFaces({ 718, 648, 801, 755 }, { 605, 672, 718, 755 }, { 801, 672, 915, 755 },
                                                                 { 718, 584, 800, 643 }, { 718, 757, 800, 820 }) } });
        mesh(M.part[PTail], { 0.f, 0.54f, -0.32f }, { { { { -0.04f, -0.04f, -0.28f }, { 0.04f, 0.04f, 0.f } },
                                                        allFaces({ 902, 842, 984, 898 }) } }, 0.8f);
        legs(M, 0.095f, 0.32f, 0.24f, 0.05f, { 862, 856, 880, 946 });   // nur das gerade Bein (die gemalte Pfote zeigte zur Seite)
        M.walk = 1.4f; M.run = 4.0f; M.stride = 0.35f; M.legAmp = 0.6f;
    }
    if (!bgfx::isValid(m_ib)) {
        std::vector<u16> idx;
        for (u16 f = 0; f < 6 * 8; ++f) for (u16 k : { 0, 1, 2, 0, 2, 3 }) idx.push_back((u16)(f * 4 + k));
        m_ib = bgfx::createIndexBuffer(bgfx::copy(idx.data(), (u32)(idx.size() * sizeof(u16))));
    }
    return bgfx::isValid(m_tex);
}

// ── Verteilung ──────────────────────────────────────────────

void Animals::spawnCell(i64 key, int kind, i32 cx, i32 cz, const VoxelWorld& vox) {
    const f32 cs = kind == 0 ? kHerdCell : kPetCell;
    auto ground = [&](f32 x, f32 z, VoxelWorld::Surface& s) {
        s = vox.surfaceAt((i32)std::floor(x), (i32)std::floor(z));
        return !s.water;
    };
    if (kind == 0) {   // Herde (selten): Schafe oder Pferde auf offener Wiese
        if (hash01(cx, cz, 11) > 0.18f) return;   // gut jede sechste Wiesenzelle (192 m) hat eine Herde
        const f32 x = ((f32)cx + 0.25f + 0.5f * hash01(cx, cz, 12)) * cs, z = ((f32)cz + 0.25f + 0.5f * hash01(cx, cz, 13)) * cs;
        VoxelWorld::Surface s;
        if (!ground(x, z, s) || s.surf != BGrass || s.forest > 0.45f || s.desert) return;
        const int sp = hash01(cx, cz, 14) < 0.6f ? Sheep : Horse;
        const int n = sp == Sheep ? 3 + (int)(hash01(cx, cz, 15) * 5.f) : 2 + (int)(hash01(cx, cz, 15) * 4.f);
        u32 r = (u32)(key * 2654435761u) | 1u;
        const int herdId = (int)(key & 0x7FFFFFFF);
        for (int i = 0; i < n; ++i) {
            for (int tries = 0; tries < 6; ++tries) {
                const f32 ang = rnd(r) * 2.f * kPi, d = 1.5f + rnd(r) * (sp == Sheep ? 5.f : 7.f);
                const f32 px = x + std::cos(ang) * d, pz = z + std::sin(ang) * d;
                VoxelWorld::Surface q;
                if (!ground(px, pz, q) || std::abs(q.top - s.top) > 3) continue;
                Animal a;
                a.sp = sp; a.pos = { px, (f32)q.top + 1.f, pz }; a.yaw = rnd(r) * 2.f * kPi;
                a.home = { x, a.pos.y, z }; a.range = sp == Sheep ? 9.f : 14.f;
                a.cell = key; a.herd = herdId; a.seed = rnd(r) * 10.f; a.timer = rnd(r) * 3.f;
                a.state = rnd(r) < 0.5f ? Graze : Idle;
                m_list.push_back(a);
                break;
            }
        }
        return;
    }
    // Katze oder Hund: einzeln, überall an Land
    if (hash01(cx, cz, 21) > 0.7f) return;
    u32 r = (u32)(key * 2246822519u) | 1u;
    const int sp = hash01(cx, cz, 22) < 0.5f ? Cat : Dog;
    for (int tries = 0; tries < 5; ++tries) {
        const f32 x = ((f32)cx + 0.1f + 0.8f * rnd(r)) * cs, z = ((f32)cz + 0.1f + 0.8f * rnd(r)) * cs;
        VoxelWorld::Surface s;
        if (!ground(x, z, s) || s.surf == BSnow) continue;
        Animal a;
        a.sp = sp; a.pos = { x, (f32)s.top + 1.f, z }; a.yaw = rnd(r) * 2.f * kPi;
        a.home = a.pos; a.range = 22.f; a.cell = key; a.seed = rnd(r) * 10.f; a.timer = rnd(r) * 3.f;
        m_list.push_back(a);
        return;
    }
}

void Animals::spawnTest(const glm::vec3& player, f32 heading, const VoxelWorld& vox, int only) {
    const glm::vec3 fwd(std::sin(heading), 0.f, std::cos(heading)), side(fwd.z, 0.f, -fwd.x);
    if (only >= 0) {   // eine Art im Profil: links stehend, rechts grasend
        for (int i = 0; i < 2; ++i) {
            const glm::vec3 p = player + fwd * 4.5f + side * (i == 0 ? -1.4f : 1.4f) * (only == Horse ? 1.3f : 0.6f);
            const VoxelWorld::Surface s = vox.surfaceAt((i32)std::floor(p.x), (i32)std::floor(p.z));
            Animal a;
            a.sp = only; a.pos = { p.x, (f32)s.top + 1.f, p.z };
            a.yaw = i == 0 ? std::atan2(-fwd.x, -fwd.z) + 0.8f : std::atan2(side.x, side.z);   // links schräg zur Kamera
            a.home = a.pos; a.range = 0.f; a.cell = -1;
            a.state = i == 0 ? Idle : Graze; a.timer = 1e9f; a.headDown = i == 0 ? 0.f : 1.f;
            if (const char* cv = std::getenv("WG_COAT")) a.coat = std::atoi(cv);   // Test: Fellvariante
            m_list.push_back(a);
        }
        return;
    }
    const int counts[SpeciesCount] = { 3, 2, 1, 1 };
    const f32 offs[SpeciesCount] = { -4.5f, -1.0f, 2.2f, 4.0f };
    for (int sp = 0; sp < SpeciesCount; ++sp)
        for (int i = 0; i < counts[sp]; ++i) {
            const glm::vec3 p = player + fwd * (6.f + 1.6f * (f32)i) + side * offs[sp];
            const VoxelWorld::Surface s = vox.surfaceAt((i32)std::floor(p.x), (i32)std::floor(p.z));
            Animal a;
            a.sp = sp; a.pos = { p.x, (f32)s.top + 1.f, p.z };
            a.yaw = std::atan2(side.x, side.z) + 0.5f * (f32)i;
            a.home = a.pos; a.range = 3.f; a.cell = -1; a.herd = sp < Cat ? 999 + sp : -1;
            a.state = sp == Sheep && i == 0 ? Graze : Idle; a.timer = 6.f; a.seed = (f32)i; a.coat = i % 3;
            m_list.push_back(a);
        }
}

void Animals::spawnShowcase(const glm::vec3& player, const VoxelWorld& vox) {
    struct Want { int sp, n; f32 dist; f32 spread; };
    const Want wants[] = { { Sheep, 5, 32.f, 5.f }, { Horse, 3, 46.f, 7.f }, { Dog, 1, 14.f, 0.f }, { Cat, 1, 20.f, 0.f } };
    f32 ang = rnd(m_rng) * 6.2831853f;
    int herdId = 7000000;
    for (const Want& w : wants) {
        ang += 1.7f;
        // freien, trockenen Platz in dieser Richtung suchen (sonst weiterdrehen)
        for (int tries = 0; tries < 10; ++tries, ang += 0.6f) {
            const glm::vec3 c = player + glm::vec3(std::cos(ang), 0.f, std::sin(ang)) * w.dist;
            const VoxelWorld::Surface s = vox.surfaceAt((i32)std::floor(c.x), (i32)std::floor(c.z));
            if (s.water) continue;
            ++herdId;
            int placed = 0;
            for (int i = 0; i < w.n * 4 && placed < w.n; ++i) {
                const f32 a2 = rnd(m_rng) * 6.2831853f, d2 = w.spread * std::sqrt(rnd(m_rng));
                const f32 px = c.x + std::cos(a2) * d2, pz = c.z + std::sin(a2) * d2;
                const VoxelWorld::Surface q = vox.surfaceAt((i32)std::floor(px), (i32)std::floor(pz));
                if (q.water || std::abs(q.top - s.top) > 3) continue;
                Animal a;
                a.sp = w.sp; a.pos = { px, (f32)q.top + 1.f, pz }; a.yaw = rnd(m_rng) * 6.2831853f;
                a.home = { c.x, (f32)s.top + 1.f, c.z }; a.range = w.sp == Horse ? 14.f : w.sp == Sheep ? 9.f : 22.f;
                a.cell = -2; a.herd = w.n > 1 ? herdId : -1; a.seed = rnd(m_rng) * 10.f; a.timer = rnd(m_rng) * 3.f;
                a.state = w.sp <= Horse && rnd(m_rng) < 0.5f ? Graze : Idle;
                if (w.sp == Horse) a.coat = placed % 3;   // zum Ansehen: je ein Brauner, Rappe und Schecke
                m_list.push_back(a);
                ++placed;
            }
            break;
        }
    }
}

void Animals::think(Animal& a, const glm::vec3& player, const VoxelWorld& vox) {
    (void)player;
    const f32 r = rnd(m_rng);
    auto pickTarget = [&](f32 range) {
        for (int tries = 0; tries < 4; ++tries) {
            const f32 ang = rnd(m_rng) * 2.f * kPi, d = rnd(m_rng) * range;
            const glm::vec3 t = a.home + glm::vec3(std::cos(ang) * d, 0.f, std::sin(ang) * d);
            const VoxelWorld::Surface s = vox.surfaceAt((i32)std::floor(t.x), (i32)std::floor(t.z));
            if (s.water) continue;
            a.target = { t.x, (f32)s.top + 1.f, t.z };
            return true;
        }
        return false;
    };
    if (a.sp == Sheep || a.sp == Horse) {
        if (rnd(m_rng) < 0.08f) {   // die Herde zieht langsam weiter
            const f32 ang = rnd(m_rng) * 2.f * kPi;
            const glm::vec3 h = a.home + glm::vec3(std::cos(ang), 0.f, std::sin(ang)) * 6.f;
            const VoxelWorld::Surface s = vox.surfaceAt((i32)std::floor(h.x), (i32)std::floor(h.z));
            if (!s.water && s.surf == BGrass)
                for (Animal& o : m_list) if (o.herd == a.herd) o.home = h;
        }
        if (r < 0.45f) { a.state = Graze; a.timer = 4.f + rnd(m_rng) * 8.f; }
        else if (r < 0.68f) { a.state = Idle; a.timer = 2.f + rnd(m_rng) * 4.f; }
        else if (r < 0.97f || a.sp == Sheep) { a.state = pickTarget(a.range) ? Walk : Idle; a.timer = 14.f; }
        else { a.state = pickTarget(a.range * 1.5f) ? Run : Idle; a.timer = 8.f; }   // Pferde galoppieren ab und zu
        return;
    }
    if (r < 0.4f) { a.state = Idle; a.timer = 3.f + rnd(m_rng) * 6.f; }
    else if (r < 0.9f || a.sp == Cat) { a.state = pickTarget(a.range) ? Walk : Idle; a.timer = 16.f; }
    else { a.state = pickTarget(a.range) ? Run : Idle; a.timer = 8.f; }
}

void Animals::update(f32 dt, const glm::vec3& player, const VoxelWorld& vox, f64 originKey) {
    if (originKey != m_origin) { clear(); m_origin = originKey; }
    dt = std::min(dt, 0.1f);

    // Zellen um die Figur: neue Tiere setzen, ferne entfernen (einmal je Sekunde)
    if ((m_scanT -= dt) <= 0.f) {
        m_scanT = 1.f;
        for (int kind = 0; kind < 2; ++kind) {
            const f32 cs = kind == 0 ? kHerdCell : kPetCell;
            const i32 c0x = (i32)std::floor((player.x - kSpawnR) / cs), c1x = (i32)std::floor((player.x + kSpawnR) / cs);
            const i32 c0z = (i32)std::floor((player.z - kSpawnR) / cs), c1z = (i32)std::floor((player.z + kSpawnR) / cs);
            for (i32 cz = c0z; cz <= c1z; ++cz)
                for (i32 cx = c0x; cx <= c1x; ++cx) {
                    const f32 mx = ((f32)cx + 0.5f) * cs - player.x, mz = ((f32)cz + 0.5f) * cs - player.z;
                    if (mx * mx + mz * mz > kSpawnR * kSpawnR) continue;
                    const i64 key = ((i64)kind << 56) | (((i64)cx & 0xFFFFFFF) << 28) | ((i64)cz & 0xFFFFFFF);
                    if (m_cells.insert(key).second) spawnCell(key, kind, cx, cz, vox);
                }
        }
        for (auto it = m_cells.begin(); it != m_cells.end();) {
            const int kind = (int)(*it >> 56);
            const f32 cs = kind == 0 ? kHerdCell : kPetCell;
            i32 cx = (i32)((*it >> 28) & 0xFFFFFFF), cz = (i32)(*it & 0xFFFFFFF);
            if (cx & 0x8000000) cx -= 0x10000000;
            if (cz & 0x8000000) cz -= 0x10000000;
            const f32 mx = ((f32)cx + 0.5f) * cs - player.x, mz = ((f32)cz + 0.5f) * cs - player.z;
            if (mx * mx + mz * mz > kDespawnR * kDespawnR) {
                const i64 k = *it;
                m_list.erase(std::remove_if(m_list.begin(), m_list.end(), [&](const Animal& a) { return a.cell == k; }), m_list.end());
                it = m_cells.erase(it);
            } else ++it;
        }
    }

    for (Animal& a : m_list) {
        const Model& M = m_model[a.sp];
        a.t += dt;
        a.sidestepT = std::max(0.f, a.sidestepT - dt);
        const glm::vec3 toP = player - a.pos;
        const f32 dP = std::sqrt(toP.x * toP.x + toP.z * toP.z);
        // Hunde sind neugierig: kommen näher und wedeln; Katzen weichen aus, wenn man zu nah kommt
        if (a.sp == Dog && dP < 12.f && dP > 2.6f && a.state != Run) {
            a.state = Walk; a.timer = 3.f;
            a.target = player - glm::vec3(toP.x, 0.f, toP.z) / std::max(dP, 0.01f) * 2.2f;
            if (a.state == Walk && dP > 6.f) a.state = Run;
        } else if (a.sp == Dog && dP <= 2.6f && a.state != Idle) {
            a.state = Idle; a.timer = 4.f;
        } else if (a.sp == Cat && dP < 3.5f && a.state != Run) {
            const glm::vec3 away = -glm::vec3(toP.x, 0.f, toP.z) / std::max(dP, 0.01f);
            a.target = a.pos + away * 7.f;
            a.state = Run; a.timer = 4.f;
        }
        if ((a.timer -= dt) <= 0.f) think(a, player, vox);

        // laufen
        f32 want = 0.f;
        if (a.state == Walk || a.state == Run) {
            const glm::vec3 d = a.target - a.pos;
            const f32 dist = std::sqrt(d.x * d.x + d.z * d.z);
            if (dist < 0.4f) { a.state = Idle; a.timer = 1.5f + rnd(m_rng) * 3.f; }
            else {
                const f32 yawT = std::atan2(d.x, d.z);
                const f32 diff = angDiff(yawT, a.yaw);
                a.yaw += std::clamp(diff, -2.4f * dt, 2.4f * dt);
                want = (a.state == Run ? M.run : M.walk) * std::max(0.f, std::cos(diff));
            }
        }
        // Hunde schauen die Figur an, wenn sie bei ihr stehen
        if (a.sp == Dog && a.state == Idle && dP < 4.f) {
            const f32 diff = angDiff(std::atan2(toP.x, toP.z), a.yaw);
            a.yaw += std::clamp(diff, -2.f * dt, 2.f * dt);
        }
        a.speed += (want - a.speed) * (1.f - std::exp(-dt * 4.f));
        if (a.speed > 0.02f) {
            const glm::vec3 fwd(std::sin(a.yaw), 0.f, std::cos(a.yaw));
            glm::vec3 np = a.pos + fwd * a.speed * dt;
            // nicht durch andere Tiere laufen: Abstand nach Körpergröße
            for (const Animal& o : m_list) {
                if (&o == &a || std::abs(o.pos.y - a.pos.y) > 1.5f) continue;
                glm::vec3 dd = np - o.pos; dd.y = 0.f;
                const f32 l2 = dd.x * dd.x + dd.z * dd.z, rr = kRadius[a.sp] + kRadius[o.sp];
                if (l2 < rr * rr && l2 > 1e-6f) np += dd / std::sqrt(l2) * (rr - std::sqrt(l2));
            }
            // vorn prüfen: kein Wasser, keine Stufe höher als 1 Block, kein Stamm
            const glm::vec3 ahead = np + fwd * 0.4f;
            const VoxelWorld::Surface s = vox.surfaceAt((i32)std::floor(ahead.x), (i32)std::floor(ahead.z));
            const f32 gy = (f32)s.top + 1.f;
            const bool blocked = s.water || gy - a.pos.y > 1.1f || gy - a.pos.y < -2.5f ||
                                 vox.solidAt((i32)std::floor(ahead.x), s.top + 1, (i32)std::floor(ahead.z));
            if (blocked) { a.state = Idle; a.timer = 0.5f + rnd(m_rng); a.speed = 0.f; }
            else { a.pos.x = np.x; a.pos.z = np.z; }
        }
        {   // Höhe: Stufen zügig nehmen (kein Schweben zwischen zwei Höhen)
            const VoxelWorld::Surface s = vox.surfaceAt((i32)std::floor(a.pos.x), (i32)std::floor(a.pos.z));
            // Körper steht auf dem höchsten Boden unter Vorder- und Hinterende (bis eine Stufe höher):
            // so steigt das Tier rechtzeitig hinauf, statt zur Hälfte in den Block zu laufen
            static const f32 kBody[SpeciesCount] = { 0.5f, 0.9f, 0.22f, 0.34f };
            f32 gy = (f32)s.top + 1.f;
            {
                const glm::vec3 fw(std::sin(a.yaw), 0.f, std::cos(a.yaw));
                for (const f32 sg : { 1.f, -1.f }) {
                    const glm::vec3 q = a.pos + fw * (kBody[a.sp] * sg);
                    const VoxelWorld::Surface sq = vox.surfaceAt((i32)std::floor(q.x), (i32)std::floor(q.z));
                    if (!sq.water && sq.top > s.top && sq.top - s.top <= 1) gy = std::max(gy, (f32)sq.top + 1.f);
                }
            }
            const f32 dy = gy - a.pos.y;
            a.pos.y = std::abs(dy) < 0.02f ? gy : a.pos.y + dy * std::min(1.f, dt * 22.f);
            // nie halb über einer Kante stehen bleiben: Vorder- und Hinterende auf derselben Höhe wie die Mitte?
            if ((a.state == Idle || a.state == Graze) && a.speed < 0.05f && a.sidestepT <= 0.f) {
                static const f32 kReach[SpeciesCount] = { 0.55f, 0.95f, 0.25f, 0.38f };
                const glm::vec3 fwd(std::sin(a.yaw), 0.f, std::cos(a.yaw));
                const glm::vec3 fp = a.pos + fwd * kReach[a.sp], bp = a.pos - fwd * kReach[a.sp];
                const VoxelWorld::Surface sf = vox.surfaceAt((i32)std::floor(fp.x), (i32)std::floor(fp.z));
                const VoxelWorld::Surface sb = vox.surfaceAt((i32)std::floor(bp.x), (i32)std::floor(bp.z));
                if (!sf.water && sf.top != s.top && std::abs(sf.top - s.top) <= 1) {   // ganz hinauf bzw. hinunter
                    a.target = a.pos + fwd * (kReach[a.sp] * 2.f + 0.3f); a.state = Walk; a.timer = 3.f;
                } else if (!sb.water && sb.top != s.top) {                              // ein Stück vor, ganz auf diese Stufe
                    a.target = a.pos + fwd * (kReach[a.sp] + 0.3f); a.state = Walk; a.timer = 3.f;
                }
            }
        }
        // Gangbild
        a.phase += dt * a.speed / std::max(M.stride, 0.05f) * kPi * 0.5f;
        const f32 ampT = std::clamp(a.speed / std::max(M.walk, 0.1f), 0.f, 1.3f);
        a.amp += (ampT - a.amp) * (1.f - std::exp(-dt * 8.f));
        a.headDown += ((a.state == Graze ? 1.f : 0.f) - a.headDown) * (1.f - std::exp(-dt * 3.f));
        const f32 look = a.state == Idle ? 0.5f * std::sin(a.t * 0.4f + a.seed) * std::sin(a.t * 0.23f + a.seed * 2.f) : 0.f;
        a.headYaw += (look - a.headYaw) * (1.f - std::exp(-dt * 2.f));
        const f32 wagT = a.sp == Dog ? (dP < 6.f ? 1.f : 0.35f) : a.sp == Cat ? 0.5f : 0.25f;
        a.wag += (wagT - a.wag) * (1.f - std::exp(-dt * 3.f));
    }
    // überlappende Tiere (auch stehende) sanft auseinanderschieben
    for (size_t i = 0; i < m_list.size(); ++i)
        for (size_t j = i + 1; j < m_list.size(); ++j) {
            Animal& a = m_list[i]; Animal& b = m_list[j];
            if (std::abs(a.pos.y - b.pos.y) > 1.5f) continue;
            glm::vec2 dd(a.pos.x - b.pos.x, a.pos.z - b.pos.z);
            const f32 l2 = glm::dot(dd, dd), rr = kRadius[a.sp] + kRadius[b.sp];
            if (l2 >= rr * rr) continue;
            const f32 l = std::sqrt(std::max(l2, 1e-6f));
            const glm::vec2 n = l > 1e-3f ? dd / l : glm::vec2(1.f, 0.f);
            const glm::vec2 push = n * (rr - l) * std::min(1.f, dt * 6.f) * 0.5f;
            a.pos.x += push.x; a.pos.z += push.y; b.pos.x -= push.x; b.pos.z -= push.y;
        }
}

glm::vec2 Animals::collide(const glm::vec3& p, f32 r) {
    // halbe Länge und Breite des Körpers je Art (Ellipse um den Rumpf, Kopf eingeschlossen)
    static const f32 kHalfLen[SpeciesCount] = { 0.62f, 1.05f, 0.30f, 0.45f };
    static const f32 kHalfWid[SpeciesCount] = { 0.34f, 0.34f, 0.12f, 0.17f };
    glm::vec2 total(0.f);
    for (Animal& a : m_list) {
        if (std::abs(p.y - a.pos.y) > 1.6f) continue;
        const glm::vec2 d(p.x - a.pos.x, p.z - a.pos.z);
        if (d.x * d.x + d.y * d.y > 4.f) continue;
        const f32 fs = std::sin(a.yaw), fc = std::cos(a.yaw);
        const f32 lz = d.x * fs + d.y * fc, lx = d.x * fc - d.y * fs;   // längs / quer zum Tier
        const f32 ex = kHalfWid[a.sp] + r, ez = kHalfLen[a.sp] + r;
        const f32 q = (lx / ex) * (lx / ex) + (lz / ez) * (lz / ez);
        if (q >= 1.f) continue;
        // auf den Rand der Ellipse hinausschieben
        f32 nx = lx, nz = lz;
        if (q < 1e-4f) { nx = ex; nz = 0.f; }
        else { const f32 k = 1.f / std::sqrt(q); nx = lx * k; nz = lz * k; }
        const f32 dlx = nx - lx, dlz = nz - lz;
        total += glm::vec2(dlx * fc + dlz * fs, -dlx * fs + dlz * fc);
        // das Tier weicht aus: 1–2 Schritte zur Seite, weg von der Figur
        if (a.sidestepT <= 0.f && a.state != Run) {
            const f32 side = lx > 0.f ? -1.f : 1.f;
            const glm::vec3 right(fc, 0.f, -fs), fwd(fs, 0.f, fc);
            a.target = a.pos + right * side * (1.2f + 0.6f * rnd(m_rng)) + fwd * 0.3f;
            a.state = Walk; a.timer = 3.f; a.sidestepT = 2.5f;
        }
    }
    return total;
}

glm::mat4 Animals::partMatrix(const Animal& a, int p) const {
    const Model& M = m_model[a.sp];
    const Mesh& m = M.part[p];
    const f32 s = std::sin(a.phase), amp = std::min(a.amp, 1.3f) * M.legAmp;
    const f32 bob = std::abs(std::cos(a.phase)) * 0.02f * std::min(a.amp, 1.f);   // nur beim Laufen (im Stand kein Zittern)
    switch (p) {
    case PBody: return T(m.pivot + glm::vec3(0.f, bob, 0.f));
    case PLegFL: case PLegBR: return T(m.pivot) * Rx(s * amp);
    case PLegFR: case PLegBL: return T(m.pivot) * Rx(-s * amp);
    case PNeck: return T(m.pivot + glm::vec3(0.f, bob, 0.f)) * Rx(m.pitch + a.headDown * 1.25f) * Ry(a.headYaw * 0.5f);
    case PHead: {
        const f32 chew = a.headDown * 0.04f * std::sin(a.t * 6.f);
        if (M.part[PNeck].quads) {   // Pferd: Kopf am Halsende
            const Mesh& n = M.part[PNeck];
            return T(n.pivot + glm::vec3(0.f, bob, 0.f)) * Rx(n.pitch + a.headDown * 1.25f) * Ry(a.headYaw * 0.5f)
                 * T(m.pivot) * Rx(m.pitch - a.headDown * 0.3f + chew) * Ry(a.headYaw * 0.5f);
        }
        // Grasen: Kopf zum Boden
        const glm::vec3 down(0.f, -a.headDown * (m.pivot.y - 0.25f) * 0.55f, a.headDown * 0.06f);
        return T(m.pivot + down + glm::vec3(0.f, bob, 0.f)) * Ry(a.headYaw) * Rx(m.pitch + a.headDown * 0.9f + chew);
    }
    case PTail: {
        f32 wag = 0.f, lift = 0.f;
        if (a.sp == Dog) wag = std::sin(a.t * (6.f + 8.f * a.wag)) * 0.55f * a.wag;
        else if (a.sp == Cat) { wag = std::sin(a.t * 1.3f + a.seed) * 0.35f; lift = 0.1f * std::sin(a.t * 0.7f); }
        else if (a.sp == Horse) wag = std::sin(a.t * 1.9f + a.seed) * 0.25f * (0.4f + 0.6f * std::max(0.f, std::sin(a.t * 0.31f + a.seed)));
        else wag = std::sin(a.t * 3.f + a.seed) * 0.12f;
        return T(m.pivot + glm::vec3(0.f, bob, 0.f)) * Ry(wag) * Rx(m.pitch + lift + a.amp * 0.1f);
    }
    default: break;
    }
    return T(m.pivot);
}

void Animals::submit(bgfx::ViewId view, bgfx::ProgramHandle prog, const Animal& a, u64 state) const {
    const glm::mat4 w = T(a.pos) * Ry(a.yaw);
    const Model& M = m_model[a.sp];
    bgfx::TextureHandle tex = m_tex;
    if (a.sp == Horse) {   // etwa jedes vierte Pferd ein Rappe, jedes fünfte ein Schecke
        const f32 r = std::fmod(a.seed * 7.31f, 1.f);
        const int coat = a.coat >= 0 ? a.coat : r < 0.55f ? 0 : r < 0.80f ? 1 : 2;
        if (coat > 0 && bgfx::isValid(m_horseTex[coat - 1])) tex = m_horseTex[coat - 1];
    }
    for (int p = 0; p < PartCount; ++p) {
        const Mesh& m = M.part[p];
        if (!bgfx::isValid(m.vb) || m.quads == 0) continue;
        const glm::mat4 mm = w * partMatrix(a, p);
        bgfx::setTransform(&mm[0][0]);
        bgfx::setVertexBuffer(0, m.vb);
        bgfx::setIndexBuffer(m_ib, 0, m.quads * 6);
        bgfx::setTexture(0, m_sampler, tex);
        bindShadowTexture();
        Clouds::bindOro();
        bgfx::setState(state);
        bgfx::submit(view, prog);
    }
}

void Animals::draw(bgfx::ViewId view, bgfx::ProgramHandle prog, const glm::vec3& cam, f32 maxDist) const {
    if (!bgfx::isValid(m_tex) || !bgfx::isValid(prog)) return;
    const u64 st = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS | BGFX_STATE_MSAA;
    for (const Animal& a : m_list) {
        const glm::vec3 d = a.pos - cam;
        if (glm::dot(d, d) > maxDist * maxDist) continue;
        submit(view, prog, a, st);
    }
}

void Animals::drawDepth(bgfx::ViewId view, bgfx::ProgramHandle prog, const glm::vec3& center, f32 radius) const {
    if (!bgfx::isValid(m_tex) || !bgfx::isValid(prog)) return;
    for (const Animal& a : m_list) {
        const glm::vec3 d = a.pos - center;
        if (glm::dot(d, d) > radius * radius) continue;
        submit(view, prog, a, BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS);
    }
}

} // namespace wg
