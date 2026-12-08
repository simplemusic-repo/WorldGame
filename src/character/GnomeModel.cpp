#include "GnomeModel.h"
#include "MeshBuilder.h"
#include "core/Log.h"
#include "renderer/Shaders.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>
#include <glm/gtc/matrix_transform.hpp>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#include <stb_image.h>

namespace wg {

namespace {

constexpr f32 kPi = 3.14159265358979f;

struct SkinVertex {
    f32 x, y, z;
    f32 nx, ny, nz;
    f32 u, v;
    u8  bone[4];
    u8  weight[4];
};
static_assert(sizeof(SkinVertex) == 40, "Format von gnome.wgm");

bgfx::VertexLayout& skinLayout() {
    static bgfx::VertexLayout l;
    static bool init = false;
    if (!init) {
        l.begin()
            .add(bgfx::Attrib::Position,  3, bgfx::AttribType::Float)
            .add(bgfx::Attrib::Normal,    3, bgfx::AttribType::Float)
            .add(bgfx::Attrib::TexCoord0, 2, bgfx::AttribType::Float)
            .add(bgfx::Attrib::Indices,   4, bgfx::AttribType::Uint8, true)    // normiert: auf allen Grafiksystemen gleich (Metal liest ganze Zahlen sonst falsch)
            .add(bgfx::Attrib::Weight,    4, bgfx::AttribType::Uint8, true)
            .end();
        init = true;
    }
    return l;
}

std::vector<u8> readFile(const std::string& path) {
    std::vector<u8> d;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return d;
    std::fseek(f, 0, SEEK_END);
    const long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    d.resize(n > 0 ? (size_t)n : 0);
    if (!d.empty() && std::fread(d.data(), 1, d.size(), f) != d.size()) d.clear();
    std::fclose(f);
    return d;
}

glm::mat4 about(const glm::vec3& pivot, const glm::mat4& r) {
    return glm::translate(glm::mat4(1.f), pivot) * r * glm::translate(glm::mat4(1.f), -pivot);
}
glm::mat4 rx(f32 a) { return glm::rotate(glm::mat4(1.f), a, { 1, 0, 0 }); }
glm::mat4 ry(f32 a) { return glm::rotate(glm::mat4(1.f), a, { 0, 1, 0 }); }
glm::mat4 rz(f32 a) { return glm::rotate(glm::mat4(1.f), a, { 0, 0, 1 }); }
f32 approach(f32 v, f32 target, f32 rate, f32 dt) { return v + (target - v) * (1.f - std::exp(-rate * dt)); }

} // namespace

GnomeModel::~GnomeModel() { release(); }

void GnomeModel::release() {
    for (auto* h : { &m_vb, &m_shadowVb }) if (bgfx::isValid(*h)) { bgfx::destroy(*h); *h = BGFX_INVALID_HANDLE; }
    for (auto* h : { &m_ib, &m_shadowIb }) if (bgfx::isValid(*h)) { bgfx::destroy(*h); *h = BGFX_INVALID_HANDLE; }
    if (bgfx::isValid(m_tex))     { bgfx::destroy(m_tex);     m_tex = BGFX_INVALID_HANDLE; }
    if (bgfx::isValid(m_sampler)) { bgfx::destroy(m_sampler); m_sampler = BGFX_INVALID_HANDLE; }
}

bool GnomeModel::load(const std::string& dir, const std::string& id) {
    release();
    const std::vector<u8> mesh = readFile(dir + "/models/" + id + ".wgm");
    if (mesh.size() < 16 || std::memcmp(mesh.data(), "WGM2", 4) != 0) {
        WG_LOG_WARN("Figur nicht gefunden: %s/models/%s.wgm", dir.c_str(), id.c_str());
        return false;
    }
    u32 vc, ic, bc;
    std::memcpy(&vc, mesh.data() + 4, 4);
    std::memcpy(&ic, mesh.data() + 8, 4);
    std::memcpy(&bc, mesh.data() + 12, 4);
    const size_t head = 16 + (size_t)bc * 12;
    const size_t need = head + (size_t)vc * sizeof(SkinVertex) + (size_t)ic * 2;
    if (bc != BoneCount || mesh.size() < need) { WG_LOG_WARN("%s.wgm beschädigt", id.c_str()); return false; }
    std::memcpy(m_pivot, mesh.data() + 16, sizeof(m_pivot));

    m_vb = bgfx::createVertexBuffer(bgfx::copy(mesh.data() + head, vc * (u32)sizeof(SkinVertex)), skinLayout());
    m_ib = bgfx::createIndexBuffer(bgfx::copy(mesh.data() + head + (size_t)vc * sizeof(SkinVertex), ic * 2));

    // Ruhe-Animation je Figur
    m_idle = IdleStyle{};
    if (id == "gnomin") {   // lebhaft: federt leicht, neigt den Kopf, wippt mit den Armen
        m_idle.swayFreq = 1.05f; m_idle.swayAmp = 0.035f;
        m_idle.shiftFreq = 0.31f; m_idle.shiftAmp = 0.010f;
        m_idle.breatheFreq = 2.3f; m_idle.breatheAmp = 0.018f;
        m_idle.lookFreq = 0.52f; m_idle.lookAmp = 0.30f;
        m_idle.tiltAmp = 0.09f;
        m_idle.bounceFreq = 1.6f; m_idle.bounceAmp = 0.05f;
        m_idle.armAmp = 0.08f;
    } else {                // Gnom: ruhig, verlagert gemächlich das Gewicht, schaut sich um
        m_idle.swayFreq = 0.55f; m_idle.swayAmp = 0.028f;
        m_idle.shiftFreq = 0.19f; m_idle.shiftAmp = 0.016f;
        m_idle.breatheFreq = 1.6f; m_idle.breatheAmp = 0.025f;
        m_idle.lookFreq = 0.29f; m_idle.lookAmp = 0.25f;
        m_idle.tiltAmp = 0.03f;
        m_idle.armAmp = 0.05f;
    }

    // Farbtextur + Mipmaps (scharf und ruhig, auch wenn die Figur klein ist)
    const std::vector<u8> jpg = readFile(dir + "/models/" + id + "_color.jpg");
    int w = 0, h = 0, n = 0;
    stbi_uc* px = jpg.empty() ? nullptr : stbi_load_from_memory(jpg.data(), (int)jpg.size(), &w, &h, &n, 4);
    if (px) {
        std::vector<u8> all(px, px + (size_t)w * h * 4);
        std::vector<u8> level(all);
        int lw = w, lh = h, levels = 1;
        while (lw > 1 || lh > 1) {
            const int nw = std::max(lw / 2, 1), nh = std::max(lh / 2, 1);
            std::vector<u8> next((size_t)nw * nh * 4);
            for (int y = 0; y < nh; ++y)
                for (int x = 0; x < nw; ++x)
                    for (int c = 0; c < 4; ++c) {
                        const int x0 = std::min(x * 2, lw - 1), x1 = std::min(x * 2 + 1, lw - 1);
                        const int y0 = std::min(y * 2, lh - 1), y1 = std::min(y * 2 + 1, lh - 1);
                        const int s = level[((size_t)y0 * lw + x0) * 4 + c] + level[((size_t)y0 * lw + x1) * 4 + c]
                                    + level[((size_t)y1 * lw + x0) * 4 + c] + level[((size_t)y1 * lw + x1) * 4 + c];
                        next[((size_t)y * nw + x) * 4 + c] = (u8)((s + 2) / 4);
                    }
            all.insert(all.end(), next.begin(), next.end());
            level.swap(next);
            lw = nw; lh = nh; ++levels;
        }
        stbi_image_free(px);
        m_tex = bgfx::createTexture2D((u16)w, (u16)h, true, 1, bgfx::TextureFormat::RGBA8,
                                      BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP,
                                      bgfx::copy(all.data(), (u32)all.size()));
    } else {
        WG_LOG_WARN("Textur der Figur fehlt: %s/models/%s_color.jpg", dir.c_str(), id.c_str());
        const u32 grey = 0xFFB0B0B0u;
        m_tex = bgfx::createTexture2D(1, 1, false, 1, bgfx::TextureFormat::RGBA8, 0, bgfx::copy(&grey, 4));
    }
    m_sampler = bgfx::createUniform("s_tex", bgfx::UniformType::Sampler);

    // weicher Kreisschatten
    MeshData md;
    addDisc(md, glm::scale(glm::translate(glm::mat4(1.f), { 0, 0.015f, 0 }), { 0.3f, 1, 0.3f }),
            { 0.08f, 0.10f, 0.12f }, 0.45f);
    m_shadowVb = bgfx::createVertexBuffer(bgfx::copy(md.verts.data(), (u32)(md.verts.size() * sizeof(CharVertex))),
                                          CharVertex::layout);
    m_shadowIb = bgfx::createIndexBuffer(bgfx::copy(md.idx.data(), (u32)(md.idx.size() * sizeof(u16))));

    for (auto& b : m_bones) b = glm::mat4(1.f);
    WG_LOG_INFO("Figur geladen: %u Ecken, %u Dreiecke", vc, ic / 3);
    return true;
}

namespace {
// Gangkurven nach Messwerten aus der Ganganalyse (Grad, über einen
// Doppelschritt 0…1, Fersenaufsatz bei 0):
// Gehen: Hüfte ~25° Beugung beim Aufsetzen, ~10° Streckung bei 30–50 %,
//        Knie ~15–20° beim Abfedern, ~60° Beugung im Schwung (Standphase 60 %)
// Rennen: Hüfte ~45° beim Aufsetzen, ~55° im späten Schwung, Knie ~40° in
//        der Mitte der Standphase, ~90° im Schwung (Abstoßen bei ~38 %)
struct Key { f32 p, v; };
// Gehen im Stil eines klassischen Trickfilm-Laufzyklus (Vorlage des Nutzers):
// Kontakt (weiter Schritt, beide Beine gestreckt) → Abfedern (Knie beugt,
// Körper am tiefsten) → Passieren (Schwungbein hoch angewinkelt) → Hoch
// (Körper am höchsten, Abdruck über die Zehen) → nächster Kontakt
constexpr Key kWalkHip[]  = { {0.00f, 32}, {0.10f, 26}, {0.25f, 2},  {0.35f, -14}, {0.45f, -27}, {0.50f, -31},
                              {0.60f, -22}, {0.72f, 6}, {0.86f, 29}, {1.00f, 32} };
constexpr Key kWalkKnee[] = { {0.00f, 3},  {0.10f, 22}, {0.25f, 8},  {0.35f, 3},   {0.45f, 12},  {0.52f, 28},
                              {0.62f, 62}, {0.72f, 74}, {0.85f, 32}, {0.95f, 4},   {1.00f, 3} };
constexpr Key kRunHip[]   = { {0.00f, 40}, {0.18f, 15}, {0.38f, -10},{0.52f, -8},  {0.70f, 28}, {0.86f, 52}, {1.00f, 40} };
constexpr Key kRunKnee[]  = { {0.00f, 25}, {0.14f, 40}, {0.38f, 16}, {0.56f, 78},  {0.68f, 92}, {0.84f, 45}, {1.00f, 25} };

// Periodische, weiche Interpolation (Catmull-Rom) durch die Stützpunkte
template <size_t N>
f32 curve(const Key (&k)[N], f32 p) {
    p -= std::floor(p);
    size_t i = 0;
    while (i + 1 < N - 1 && p > k[i + 1].p) ++i;
    auto at = [&](long j) {   // periodisch fortsetzen (letzter Punkt = erster)
        const long n = (long)N - 1;
        long m = ((j % n) + n) % n;
        const f32 shift = (f32)((j - m) / n);
        return Key{ k[m].p + shift, k[m].v };
    };
    const Key k0 = at((long)i - 1), k1 = at((long)i), k2 = at((long)i + 1), k3 = at((long)i + 2);
    const f32 t = (p - k1.p) / std::max(k2.p - k1.p, 1e-4f);
    const f32 t2 = t * t, t3 = t2 * t;
    const f32 v = 0.5f * ((2.f * k1.v) + (-k0.v + k2.v) * t + (2.f * k0.v - 5.f * k1.v + 4.f * k2.v - k3.v) * t2
                         + (-k0.v + 3.f * k1.v - 3.f * k2.v + k3.v) * t3);
    return v * (kPi / 180.f);
}
f32 smoothstepf(f32 a, f32 b, f32 x) { const f32 t = std::clamp((x - a) / (b - a), 0.f, 1.f); return t * t * (3 - 2 * t); }
} // namespace

void GnomeModel::update(f32 dt, f32 fwdSpeed, f32 sideSpeed, f32 runSpeed, bool airborne) {
    m_time += dt;
    const f32 speed = std::sqrt(fwdSpeed * fwdSpeed + sideSpeed * sideSpeed);
    const f32 pace = std::clamp(speed / std::max(runSpeed, 0.1f), 0.f, 1.8f);
    m_pace = approach(m_pace, pace, 8.f, dt);
    m_walk = approach(m_walk, speed > 0.2f ? 1.f : 0.f, 7.f, dt);
    m_air  = approach(m_air, airborne ? 1.f : 0.f, airborne ? 10.f : 14.f, dt);
    // seitwärts? (weich umblenden); Richtung merken, solange man sich bewegt
    const f32 sideShare = speed > 0.2f ? std::abs(sideSpeed) / speed : 0.f;
    m_side = approach(m_side, smoothstepf(0.55f, 0.92f, sideShare), 8.f, dt);
    if (std::abs(sideSpeed) > 0.2f) m_sideDir = sideSpeed > 0.f ? 1.f : -1.f;
    if (std::abs(fwdSpeed) > 0.2f)  m_backward = approach(m_backward, fwdSpeed < 0.f ? 1.f : 0.f, 10.f, dt);

    // Schrittzyklus (0…1): kurze Gnombeine → kurze, schnelle Schritte
    // normales Tempo = ausdrucksvolles Gehen, erst beim Sprinten Rennen
    const f32 run = smoothstepf(0.95f, 1.45f, m_pace);
    const f32 stride = (1.9f + 0.2f * run) * (1.f - 0.45f * m_side);    // m je Doppelschritt (große Schritte)
    const f32 dir = 1.f - 2.f * m_backward * (1.f - m_side);            // rückwärts: Zyklus läuft rückwärts
    m_phase += dt * speed / stride * dir;
    m_phase -= std::floor(m_phase);

    const f32 t = m_time, w = m_walk * (1.f - m_air), id = (1.f - m_walk) * (1.f - m_air), a = m_air;
    const f32 fw = w * (1.f - m_side), sw = w * m_side;   // vorwärts- bzw. seitwärts-Anteil
    const f32 p = m_phase, pR = p + 0.5f;                 // rechtes Bein ein halber Zyklus versetzt
    const f32 legScale = 1.0f - 0.15f * run;              // Gehen voll ausdrucksvoll, Rennen etwas kleiner

    // ── Beine vorwärts (Ganganalyse, Gehen ↔ Rennen) ────────
    auto hip  = [&](f32 q) { return (curve(kWalkHip, q)  * (1.f - run) + curve(kRunHip, q)  * run) * legScale; };
    auto knee = [&](f32 q) { return (curve(kWalkKnee, q) * (1.f - run) + curve(kRunKnee, q) * run) * legScale; };
    f32 thighL = fw * hip(p), thighR = fw * hip(pR);
    f32 kneeL  = fw * knee(p), kneeR = fw * knee(pR);

    // ── Seitwärts: Führungsbein spreizt ab, das andere zieht nach ─
    f32 abdL = 0.f, abdR = 0.f;
    if (sw > 0.001f) {
        const f32 A = 0.38f + 0.10f * run;
        const f32 lead  = 0.5f - 0.5f * std::cos(2.f * kPi * p);           // 0 → 1 → 0
        const f32 trail = 0.5f - 0.5f * std::cos(2.f * kPi * (p - 0.45f));
        const f32 liftLead  = std::max(0.f, std::sin(2.f * kPi * p));       // Knie heben beim Schwingen
        const f32 liftTrail = std::max(0.f, std::sin(2.f * kPi * (p - 0.45f)));
        // sideDir > 0: nach links (+x) – linkes Bein führt
        const f32 aLead = A * lead, aTrail = -A * 0.45f * trail;           // Nachziehbein kreuzt leicht zur Mitte
        if (m_sideDir > 0.f) { abdL = aLead; abdR = -aTrail; kneeL += sw * 0.55f * liftLead; kneeR += sw * 0.45f * liftTrail; }
        else                 { abdR = -aLead; abdL = aTrail; kneeR += sw * 0.55f * liftLead; kneeL += sw * 0.45f * liftTrail; }
        abdL *= sw; abdR *= sw;
        kneeL += sw * 0.12f; kneeR += sw * 0.12f;                           // leicht in den Knien
    }
    // Sprung: Knie anziehen
    thighL += a * 0.75f; thighR += a * 0.25f;
    kneeL  += a * 1.25f; kneeR  += a * 0.70f;

    // ── Ruhe: jede Figur auf ihre Art, nie ganz steif ─────────
    const IdleStyle& is = m_idle;
    const f32 breathe = std::sin(t * is.breatheFreq);
    const f32 shift   = std::sin(t * is.shiftFreq * kPi);                     // Gewicht links/rechts
    const f32 bounce  = is.bounceFreq > 0.f ? 0.5f + 0.5f * std::sin(t * is.bounceFreq * kPi) : 0.f;
    kneeL += id * (0.06f + 0.10f * std::max(0.f, -shift) + is.bounceAmp * bounce);
    kneeR += id * (0.06f + 0.10f * std::max(0.f,  shift) + is.bounceAmp * bounce);
    thighL += id * (0.03f + 0.05f * std::max(0.f, -shift) + is.bounceAmp * bounce * 0.5f);
    thighR += id * (0.03f + 0.05f * std::max(0.f,  shift) + is.bounceAmp * bounce * 0.5f);

    // ── Inverse Kinematik: höheres Bein anwinkeln (Zweigelenk, Kosinussatz) ──
    {
        const f32 l1 = m_pivot[ThighL].y - m_pivot[ShinL].y, l2 = m_pivot[ShinL].y - 0.02f;
        auto bend = [&](f32 raise, f32& thigh, f32& knee) {
            const f32 D0 = l1 + l2 - 0.005f;
            const f32 D  = std::clamp(D0 - raise, 0.35f * (l1 + l2), D0);
            const f32 kneeA  = kPi - std::acos(std::clamp((l1 * l1 + l2 * l2 - D * D) / (2.f * l1 * l2), -1.f, 1.f));
            const f32 thighA = std::acos(std::clamp((l1 * l1 + D * D - l2 * l2) / (2.f * l1 * D), -1.f, 1.f));
            thigh += thighA; knee += kneeA;
        };
        const f32 ikW = 1.f - a;   // in der Luft aus
        bend(m_ikRaiseL * ikW, thighL, kneeL);
        bend(m_ikRaiseR * ikW, thighR, kneeR);
    }

    // Beine beim Laufen dichter zusammen (Füße Richtung Mitte)
    const f32 narrow = 0.07f * fw;
    abdL -= narrow; abdR += narrow;

    // ── Arme: gegengleich zu den Beinen ──────────────────────
    // Gehen ~±20°, Rennen ~±35° mit stärker gebeugtem Ellbogen
    const f32 armAmpl = (0.62f - 0.12f * run) * fw;                    // kräftiger Armschwung wie in der Vorlage
    const f32 armIdle = id * is.armAmp * std::sin(t * is.swayFreq * 0.9f + 1.3f);
    // Arme am weitesten beim Kontakt (gegen das gleichseitige Bein), Hände
    // schwingen leicht nach (überlappende Bewegung)
    const f32 armPh  = 2.f * kPi * (p - 0.05f);
    const f32 swingL =  armAmpl * std::cos(armPh);    // + = nach hinten
    const f32 swingR = -armAmpl * std::cos(armPh);
    // Sprung: Arme kraftvoll nach oben (vorne-oben und seitlich hoch)
    const f32 uaL = swingL + armIdle + id * 0.03f * breathe - a * 1.35f - sw * 0.1f;
    const f32 uaR = swingR - armIdle * 0.8f + id * 0.03f * breathe - a * 1.35f - sw * 0.1f;
    const f32 adduct = 0.22f * (1.f - a) - a * 0.55f + id * 0.03f * breathe - sw * 0.12f;
    const f32 elbowBase = 0.25f + fw * (0.15f + 0.95f * run) + a * 0.35f + sw * 0.35f
                        + id * 0.06f * (0.5f + 0.5f * std::sin(t * 0.8f));
    // Unterarm hängt nach: beugt sich, wenn der Arm nach vorne schwingt
    const f32 lagL = std::max(0.f, -std::sin(armPh - 0.6f)), lagR = std::max(0.f, std::sin(armPh - 0.6f));
    const f32 elbowL = elbowBase + fw * (1.f - run) * 0.45f * lagL;
    const f32 elbowR = elbowBase + fw * (1.f - run) * 0.45f * lagR;

    // ── Körper ───────────────────────────────────────────────
    // Gehen: am höchsten über dem Standbein (2× pro Zyklus), Rennen: tief in der Standphase, hoch in der Flugphase
    // Gehen: am tiefsten beim Abfedern (10 %), am höchsten beim Hochkommen (35 %)
    const f32 bobWalk = 0.030f * -std::cos(4.f * kPi * (p - 0.10f));
    const f32 bobRun  = 0.030f * -std::cos(4.f * kPi * (p - 0.14f));
    const f32 bobSide = 0.015f * -std::cos(2.f * kPi * p * 2.f);
    const f32 bob   = fw * (bobWalk * (1.f - run) + bobRun * run) + sw * bobSide - fw * 0.01f * run
                    + id * (0.004f * breathe - 0.012f * is.bounceAmp * bounce - 0.006f) - a * 0.02f;
    const f32 lean  = fw * (0.05f + 0.13f * run) * (1.f - 2.f * m_backward) + a * 0.18f;
    const f32 twist = fw * (0.08f + 0.06f * run) * std::sin(2.f * kPi * p) + id * 0.05f * std::sin(t * is.swayFreq * 0.6f);
    // Hüfte senkt sich zur Schwungbeinseite, Oberkörper pendelt zum Standbein
    const f32 sway  = id * (is.swayAmp * std::sin(t * is.swayFreq) + is.swayAmp * 0.8f * shift)
                    + fw * 0.04f * std::sin(2.f * kPi * p) + sw * 0.05f * m_sideDir;
    const f32 shiftX = id * is.shiftAmp * shift + fw * 0.012f * std::sin(2.f * kPi * p);
    const f32 lookY = id * is.lookAmp * (std::sin(t * is.lookFreq) * 0.8f + 0.35f * std::sin(t * is.lookFreq * 2.7f + 1.f));
    // Kopf wippt verzögert nach (Überlappung) und neigt sich leicht im Takt
    const f32 lookX = id * 0.05f * std::sin(t * 0.53f) - fw * lean * 0.6f - a * 0.15f
                    + fw * (1.f - run) * 0.07f * std::sin(4.f * kPi * (p - 0.10f) - 1.2f);
    const f32 tilt  = id * is.tiltAmp * std::sin(t * is.lookFreq * 1.7f + 0.6f)
                    + fw * (1.f - run) * 0.05f * std::sin(2.f * kPi * p + 0.5f);

    using glm::mat4;
    const glm::vec3* pv = m_pivot;
    const mat4 pelvis = glm::translate(mat4(1.f), { shiftX, bob + m_ikPelvis * (1.f - a), 0.f })
                      * about(pv[Pelvis], ry(twist) * rz(sway));
    const mat4 spine  = pelvis * about(pv[Spine], rx(lean + id * is.breatheAmp * breathe) * ry(-twist * 1.6f) * rz(-sway * 1.5f));
    const mat4 head   = spine * about(pv[Head], ry(lookY - twist * 0.3f) * rx(lookX) * rz(tilt - sway * 0.5f));
    // vorwärts schwingen = Drehung um -x; abspreizen = Drehung um z; Knie beugt = +x
    const mat4 tL = pelvis * about(pv[ThighL], rz(-sway + abdL) * rx(-thighL));
    const mat4 tR = pelvis * about(pv[ThighR], rz(-sway + abdR) * rx(-thighR));
    const mat4 uL = spine * about(pv[UpperArmL], rx(uaL) * rz(-adduct));
    const mat4 uR = spine * about(pv[UpperArmR], rx(uaR) * rz(adduct));

    m_bones[Pelvis]    = pelvis;
    m_bones[Spine]     = spine;
    m_bones[Head]      = head;
    m_bones[ThighL]    = tL;
    m_bones[ShinL]     = tL * about(pv[ShinL], rx(kneeL));
    m_bones[ThighR]    = tR;
    m_bones[ShinR]     = tR * about(pv[ShinR], rx(kneeR));
    m_bones[UpperArmL] = uL;
    m_bones[ForeArmL]  = uL * about(pv[ForeArmL], rx(-elbowL));
    m_bones[UpperArmR] = uR;
    m_bones[ForeArmR]  = uR * about(pv[ForeArmR], rx(-elbowR));
}

void GnomeModel::footIK(const glm::mat4& world, const std::function<f32(f32, f32)>& groundY, f32 dt, bool airborne) {
    const f32 y0 = world[3][1];
    {   // Bodenneigung unter der Figur (für die Schattenscheibe)
        const f32 x = world[3][0], z = world[3][2], e = 0.35f;
        const f32 hx = groundY(x + e, z) - groundY(x - e, z), hz = groundY(x, z + e) - groundY(x, z - e);
        const glm::vec3 n = glm::normalize(glm::vec3(-hx / (2.f * e), 1.f, -hz / (2.f * e)));
        m_groundNormal += (n - m_groundNormal) * std::min(dt * 10.f, 1.f);
    }
    // Fußsohlen (Ruhelage) in der Welt
    const glm::vec3 fl = glm::vec3(world * glm::vec4(m_pivot[ThighL].x * height, 0.f, 0.04f * height, 1.f));
    const glm::vec3 fr = glm::vec3(world * glm::vec4(m_pivot[ThighR].x * height, 0.f, 0.04f * height, 1.f));
    const f32 dL = groundY(fl.x, fl.z) - y0, dR = groundY(fr.x, fr.z) - y0;   // Boden relativ zur Figur (m)
    f32 pel = 0.f, rL = 0.f, rR = 0.f;
    if (!airborne) {
        pel = std::clamp(std::min({ dL, dR, 0.f }), -0.30f * height, 0.f);        // Becken senken
        rL  = std::clamp(dL - pel, 0.f, 0.30f * height);                           // Bein anwinkeln
        rR  = std::clamp(dR - pel, 0.f, 0.30f * height);
    }
    const f32 k = 1.f - std::exp(-dt * 14.f);
    m_ikPelvis += (pel / height - m_ikPelvis) * k;
    m_ikRaiseL += (rL / height - m_ikRaiseL) * k;
    m_ikRaiseR += (rR / height - m_ikRaiseR) * k;
}

void GnomeModel::drawDepth(bgfx::ViewId view, bgfx::ProgramHandle program, const glm::mat4& world) {
    if (!valid() || !bgfx::isValid(program)) return;
    const glm::mat4 base = world * glm::scale(glm::mat4(1.f), glm::vec3(height));
    glm::mat4 mtx[BoneCount];
    for (int i = 0; i < BoneCount; ++i) mtx[i] = base * m_bones[i];
    bgfx::setTransform(&mtx[0][0][0], BoneCount);
    bgfx::setVertexBuffer(0, m_vb);
    bgfx::setIndexBuffer(m_ib);
    bgfx::setState(BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS);
    bgfx::submit(view, program);
}

void GnomeModel::draw(bgfx::ViewId view, bgfx::ProgramHandle skinProgram, bgfx::ProgramHandle shadowProgram,
                      const glm::mat4& world, f32 groundY) {
    if (!valid()) return;
    // Schatten liegt auf dem Boden; je höher die Figur, desto kleiner
    if (bgfx::isValid(shadowProgram)) {
        const f32 hgt = std::max(world[3][1] - groundY, 0.f);
        const f32 shrink = 1.f - std::min(hgt / 3.f, 1.f) * 0.55f;
        // Schattenscheibe liegt schräg wie der Hang (sonst taucht sie im Hang unter)
        const glm::vec3 up(0, 1, 0), nrm = glm::normalize(m_groundNormal);
        glm::mat4 tilt(1.f);
        const f32 c = glm::dot(up, nrm);
        if (c < 0.9999f) tilt = glm::rotate(glm::mat4(1.f), std::acos(std::clamp(c, -1.f, 1.f)), glm::normalize(glm::cross(up, nrm)));
        const glm::mat4 sh = glm::translate(glm::mat4(1.f), { world[3][0], groundY + 0.02f, world[3][2] }) * tilt
                           * glm::scale(glm::mat4(1.f), { shrink, 1.f, shrink });
        bgfx::setTransform(&sh[0][0]);
        bgfx::setVertexBuffer(0, m_shadowVb);
        bgfx::setIndexBuffer(m_shadowIb);
        bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_DEPTH_TEST_LESS | BGFX_STATE_BLEND_ALPHA);
        bgfx::submit(view, shadowProgram);
    }
    if (!bgfx::isValid(skinProgram)) return;
    const glm::mat4 base = world * glm::scale(glm::mat4(1.f), glm::vec3(height));
    glm::mat4 mtx[BoneCount];
    for (int i = 0; i < BoneCount; ++i) mtx[i] = base * m_bones[i];
    bgfx::setTransform(&mtx[0][0][0], BoneCount);
    bgfx::setVertexBuffer(0, m_vb);
    bgfx::setIndexBuffer(m_ib);
    bgfx::setTexture(0, m_sampler, m_tex);
    bindShadowMap();
    bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_WRITE_Z
                   | BGFX_STATE_DEPTH_TEST_LESS | BGFX_STATE_MSAA);
    bgfx::submit(view, skinProgram);
}

} // namespace wg
