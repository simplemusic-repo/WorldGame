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

#include "renderer/Texture.h"
#include "GaitData.h"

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
    m_tex = loadTextureMipmapped(dir + "/models/" + id + "_color.jpg", BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
    if (!bgfx::isValid(m_tex)) {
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
// Gemessene Laufkurven (tools/anims/extract_gait.py, Quaternius CC0):
// gleichmäßig verteilte Stützpunkte, periodisch und weich (Catmull-Rom)
template <int N>
f32 gaitTable(const float (&k)[N], f32 p) {
    p -= std::floor(p);
    const f32 x = p * N;
    const int i1 = (int)x % N;
    const f32 t = x - std::floor(x);
    const f32 v0 = k[(i1 + N - 1) % N], v1 = k[i1];
    const f32 v2 = k[(i1 + 1) % N], v3 = k[(i1 + 2) % N];
    const f32 t2 = t * t, t3 = t2 * t;
    return 0.5f * ((2.f * v1) + (-v0 + v2) * t + (2.f * v0 - 5.f * v1 + 4.f * v2 - v3) * t2
                   + (-v0 + 3.f * v1 - 3.f * v2 + v3) * t3);
}
// Gehen ↔ Joggen überblenden (Grad → Bogenmaß)
f32 gaitRad(const float (&walk)[gait::kN], const float (&jog)[gait::kN], f32 p, f32 run) {
    return (gaitTable(walk, p) * (1.f - run) + gaitTable(jog, p) * run) * (kPi / 180.f);
}
f32 smoothstepf(f32 a, f32 b, f32 x) { const f32 t = std::clamp((x - a) / (b - a), 0.f, 1.f); return t * t * (3 - 2 * t); }
} // namespace

void GnomeModel::update(f32 dt, f32 fwdSpeed, f32 sideSpeed, f32 runSpeed, bool airborne, bool swimming) {
    m_time += dt;
    const f32 speed = std::sqrt(fwdSpeed * fwdSpeed + sideSpeed * sideSpeed);
    const f32 pace = std::clamp(speed / std::max(runSpeed, 0.1f), 0.f, 1.8f);
    m_pace = approach(m_pace, pace, 8.f, dt);
    m_walk = approach(m_walk, speed > 0.2f ? 1.f : 0.f, 7.f, dt);
    m_air  = approach(m_air, airborne ? 1.f : 0.f, airborne ? 10.f : 14.f, dt);
    m_swim = approach(m_swim, swimming ? 1.f : 0.f, 5.f, dt);
    m_swimMove = approach(m_swimMove, std::clamp(std::sqrt(fwdSpeed * fwdSpeed + sideSpeed * sideSpeed) / 1.8f, 0.f, 1.f), 3.f, dt);
    m_swimT += dt * (0.55f + 0.45f * m_swimMove);
    m_jumpT = airborne ? m_jumpT + dt : 0.f;   // Sprung-Animation läuft ab dem Absprung
    // seitwärts? (weich umblenden); Richtung merken, solange man sich bewegt
    const f32 sideShare = speed > 0.2f ? std::abs(sideSpeed) / speed : 0.f;
    m_side = approach(m_side, smoothstepf(0.55f, 0.92f, sideShare), 8.f, dt);
    if (std::abs(sideSpeed) > 0.2f) m_sideDir = sideSpeed > 0.f ? 1.f : -1.f;
    if (std::abs(fwdSpeed) > 0.2f)  m_backward = approach(m_backward, fwdSpeed < 0.f ? 1.f : 0.f, 10.f, dt);

    // Schrittzyklus (0…1): kurze Gnombeine → kurze, schnelle Schritte
    // normales Tempo = ausdrucksvolles Gehen, erst beim Sprinten Rennen
    // Gehen (~2,2 m/s, mit „/“) = Geh-Animation, normales Laufen (6 m/s) =
    // Jogging-Animation, Rennen (Shift) = Jogging mit längeren Schritten.
    // Schrittlänge so, dass die Animationen in ihrem eigenen Takt laufen
    // (Gehen ~1 s, Joggen ~0,6 s je Doppelschritt) – kein hektisches Trippeln
    const f32 run = smoothstepf(0.45f, 0.85f, m_pace);
    const f32 stride = (2.2f + 1.4f * run + 1.6f * std::max(0.f, m_pace - 1.f)) * (1.f - 0.45f * m_side);
    const f32 dir = 1.f - 2.f * m_backward * (1.f - m_side);            // rückwärts: Zyklus läuft rückwärts
    m_phase += dt * speed / stride * dir;
    m_phase -= std::floor(m_phase);

    const f32 t = m_time, w = m_walk * (1.f - m_air), id = (1.f - m_walk) * (1.f - m_air), a = m_air;
    const f32 fw = w * (1.f - m_side), sw = w * m_side;   // vorwärts- bzw. seitwärts-Anteil
    const f32 p = m_phase, pR = p + 0.5f;                 // rechtes Bein ein halber Zyklus versetzt
    // ── Beine vorwärts: Laufanimation (Gehen) bzw. Jogging (Rennen) ──
    using namespace gait;
    auto hip  = [&](f32 q) { return gaitRad(kWalk_hip,  kJog_hip,  q, run); };
    auto knee = [&](f32 q) { return gaitRad(kWalk_knee, kJog_knee, q, run); };
    f32 thighL = fw * hip(p), thighR = fw * hip(pR);
    f32 kneeL  = fw * knee(p), kneeR = fw * knee(pR);

    // ── Seitwärts: Führungsbein spreizt ab, das andere zieht nach ─
    f32 abdL = fw * gaitRad(kWalk_abd, kJog_abd, p, run), abdR = -fw * gaitRad(kWalk_abd, kJog_abd, pR, run);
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
    // Sprung: Pose aus der Sprung-Animation (Quaternius jump_loop), langsam schwebend
    const f32 jp = m_jumpT / gait::kJumpDuration;
    auto jr = [&](const float (&k)[gait::kJumpN]) { return gaitTable(k, jp) * (kPi / 180.f); };
    thighL += a * jr(gait::kJump_hipL);  thighR += a * jr(gait::kJump_hipR);
    kneeL  += a * jr(gait::kJump_kneeL); kneeR  += a * jr(gait::kJump_kneeR);
    abdL   += a * 0.7f * jr(gait::kJump_abdL);
    abdR   -= a * 0.7f * jr(gait::kJump_abdR);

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
    // Hüften stehen beim Gnom weit auseinander → beim Gehen/Laufen setzt er
    // die Füße fast auf eine Linie unter der Körpermitte (wie ein Mensch);
    // im Stehen bleibt die normale Breite
    const f32 hipW = std::abs(m_pivot[ThighL].x), legL = m_pivot[ThighL].y;
    const f32 narrow = fw * std::atan2(hipW * 0.72f, legL);
    abdL -= narrow; abdR += narrow;

    // ── Arme: gegengleich zu den Beinen ──────────────────────
    // Gehen ~±20°, Rennen ~±35° mit stärker gebeugtem Ellbogen
    const f32 armIdle = id * is.armAmp * std::sin(t * is.swayFreq * 0.9f + 1.3f);
    // Armschwung aus der Animation (+ = nach hinten)
    const f32 swingL = fw * gaitRad(kWalk_arm, kJog_arm, p, run);
    const f32 swingR = fw * gaitRad(kWalk_arm, kJog_arm, pR, run);
    // Sprung: Arme kraftvoll nach oben (vorne-oben und seitlich hoch)
    // Sprung: Arme seitlich ausgebreitet wie in der Animation (Winkel gegen
    // die Ruhehaltung des Modells gerechnet)
    const f32 restArm = std::atan2(std::abs(m_pivot[ForeArmL].x - m_pivot[UpperArmL].x),
                                   std::max(m_pivot[UpperArmL].y - m_pivot[ForeArmL].y, 1e-3f));
    f32 uaL = swingL + armIdle + id * 0.03f * breathe + a * jr(gait::kJump_armL) - sw * 0.1f;
    f32 uaR = swingR - armIdle * 0.8f + id * 0.03f * breathe + a * jr(gait::kJump_armR) - sw * 0.1f;
    const f32 adductG = 0.22f + id * 0.03f * breathe - sw * 0.12f;
    f32 adductL = adductG * (1.f - a) + a * (restArm - jr(gait::kJump_armAbdL));
    f32 adductR = adductG * (1.f - a) + a * (restArm - jr(gait::kJump_armAbdR));
    // Ellbogen beim Laufen wie im Stehen (nur leicht gebeugt), Arme schwingen nur
    const f32 elbowBase = 0.25f + sw * 0.15f
                        + id * 0.06f * (0.5f + 0.5f * std::sin(t * 0.8f));
    // Unterarm: Beugung pendelt wie in der Animation
    f32 elbowL = elbowBase * (1.f - a) + a * jr(gait::kJump_elbL) + fw * 0.3f * gaitRad(kWalk_elb, kJog_elb, p, run);
    f32 elbowR = elbowBase * (1.f - a) + a * jr(gait::kJump_elbR) + fw * 0.3f * gaitRad(kWalk_elb, kJog_elb, pR, run);

    // ── Körper ───────────────────────────────────────────────
    // Gehen: am höchsten über dem Standbein (2× pro Zyklus), Rennen: tief in der Standphase, hoch in der Flugphase
    // Gehen: am tiefsten beim Abfedern (10 %), am höchsten beim Hochkommen (35 %)
    // Auf und Ab des Beckens aus der Animation (Anteil der Beinlänge)
    const f32 legLen = m_pivot[ThighL].y;
    const f32 bobGait = (gaitTable(kWalk_bob, p) * (1.f - run) + gaitTable(kJog_bob, p) * run) * legLen;
    const f32 bobSide = 0.015f * -std::cos(2.f * kPi * p * 2.f);
    f32 bob   = fw * bobGait + sw * bobSide - fw * 0.01f * run
                    + id * (0.004f * breathe - 0.012f * is.bounceAmp * bounce - 0.006f) - a * 0.02f;
    const f32 uphill = std::clamp((m_gPitchL + m_gPitchR) * 0.5f, -0.6f, 0.6f);   // bergauf vorbeugen
    // aufrecht gehen/joggen, erst beim Rennen (Shift) nach vorn gelehnt
    f32 lean  = w * uphill * 0.45f + fw * (0.01f + 0.03f * run + 0.24f * smoothstepf(1.05f, 1.45f, m_pace) + gaitRad(kWalk_lean, kJog_lean, p, run) * (0.5f + 0.5f * smoothstepf(1.05f, 1.45f, m_pace))) * (1.f - 2.f * m_backward) + a * jr(gait::kJump_lean);
    const f32 twist = fw * gaitRad(kWalk_twist, kJog_twist, p, run) + id * 0.05f * std::sin(t * is.swayFreq * 0.6f);
    // Hüfte senkt sich zur Schwungbeinseite, Oberkörper pendelt zum Standbein
    const f32 sway  = id * (is.swayAmp * std::sin(t * is.swayFreq) + is.swayAmp * 0.8f * shift)
                    + fw * gaitRad(kWalk_sway, kJog_sway, p, run) + sw * 0.05f * m_sideDir;
    const f32 shiftX = id * is.shiftAmp * shift + fw * 0.012f * std::sin(2.f * kPi * p);
    const f32 lookY = id * is.lookAmp * (std::sin(t * is.lookFreq) * 0.8f + 0.35f * std::sin(t * is.lookFreq * 2.7f + 1.f));
    // Kopf wippt verzögert nach (Überlappung) und neigt sich leicht im Takt
    const f32 lookX = id * 0.05f * std::sin(t * 0.53f) - fw * lean * 0.6f - a * 0.15f
                    + fw * (1.f - run) * 0.07f * std::sin(4.f * kPi * (p - 0.10f) - 1.2f);
    const f32 tilt  = id * is.tiltAmp * std::sin(t * is.lookFreq * 1.7f + 0.6f)
                    + fw * (1.f - run) * 0.05f * std::sin(2.f * kPi * p + 0.5f);

    // ── Schwimmen: Brustschwimmen (vorwärts) bzw. Wassertreten (auf der Stelle) ──
    f32 swimPitch = 0.f;
    if (m_swim > 0.001f) {
        const f32 s = m_swim, mv = m_swimMove;
        const f32 ph = 2.f * kPi * m_swimT;
        // Brustzug: Arme vorstrecken, zur Seite ziehen, zur Brust; Beine kicken gegengleich
        const f32 arm  = 0.5f + 0.5f * std::sin(ph);            // 1 = Zug nach außen
        const f32 kick = 0.5f + 0.5f * std::sin(ph + kPi);
        const f32 bUa = -2.2f + 1.0f * arm, bAd = 0.15f - 0.95f * arm, bEl = 0.25f + 1.1f * (1.f - arm);
        const f32 bTh = 0.15f + 0.65f * kick, bKn = 0.25f + 1.4f * kick, bAb = 0.25f * kick;
        // Wassertreten: Beine radeln, Arme wedeln seitlich
        const f32 tThL = 0.55f + 0.35f * std::sin(ph), tThR = 0.55f + 0.35f * std::sin(ph + kPi);
        const f32 tKnL = 0.95f + 0.45f * std::sin(ph + 0.8f), tKnR = 0.95f + 0.45f * std::sin(ph + kPi + 0.8f);
        const f32 tAd = restArm - 1.05f + 0.22f * std::sin(ph * 2.f), tUa = -0.35f, tEl = 0.55f;
        auto mixv = [&](f32& v, f32 target) { v += (target - v) * s; };
        mixv(thighL, bTh * mv + tThL * (1.f - mv)); mixv(thighR, bTh * mv + tThR * (1.f - mv));
        mixv(kneeL, bKn * mv + tKnL * (1.f - mv));  mixv(kneeR, bKn * mv + tKnR * (1.f - mv));
        mixv(abdL, bAb * mv);                        mixv(abdR, -bAb * mv);
        mixv(uaL, bUa * mv + tUa * (1.f - mv));      mixv(uaR, bUa * mv + tUa * (1.f - mv));
        mixv(adductL, bAd * mv + tAd * (1.f - mv));  mixv(adductR, bAd * mv + tAd * (1.f - mv));
        mixv(elbowL, bEl * mv + tEl * (1.f - mv));   mixv(elbowR, bEl * mv + tEl * (1.f - mv));
        mixv(lean, -0.25f * mv);                     // Kopf hoch beim Schwimmen
        mixv(bob, 0.f);
        swimPitch = s * (1.25f * mv + 0.12f * (1.f - mv));   // vorwärts: fast waagerecht im Wasser
    }

    using glm::mat4;
    const glm::vec3* pv = m_pivot;
    const mat4 pelvis = glm::translate(mat4(1.f), { shiftX, bob + m_ikPelvis * (1.f - a) * (1.f - m_swim), 0.f })
                      * about(pv[Pelvis], rx(swimPitch) * ry(twist) * rz(sway));
    const mat4 spine  = pelvis * about(pv[Spine], rx(lean + id * is.breatheAmp * breathe) * ry(-twist * 1.6f) * rz(-sway * 1.5f));
    const mat4 head   = spine * about(pv[Head], ry(lookY - twist * 0.3f) * rx(lookX) * rz(tilt - sway * 0.5f));
    // vorwärts schwingen = Drehung um -x; abspreizen = Drehung um z; Knie beugt = +x
    // ── Im Stehen: Füße fest am Boden ────────────────────────
    // Becken und Oberkörper dürfen sich wiegen; die Beine werden per
    // Zweigelenk-IK so gestellt, dass die Füße an ihrem Platz bleiben.
    f32 abdTL = -sway + abdL, abdTR = -sway + abdR;
    const f32 lockW = id * (1.f - m_swim);   // nur im Stehen an Land (in der Luft ist id = 0)
    if (lockW > 0.001f) {
        const f32 l1 = pv[ThighL].y - pv[ShinL].y, l2 = pv[ShinL].y - 0.02f;
        const glm::mat4 inv = glm::inverse(pelvis);
        auto lock = [&](Bone thighB, f32 raise, f32& abdT, f32& thigh, f32& knee) {
            const glm::vec3 hip = pv[thighB];
            // Fuß bleibt unter der Hüfte in Ruhehaltung (Knie minimal gebeugt), IK hebt ihn
            const glm::vec3 foot(hip.x, hip.y - (l1 + l2) * 0.985f + raise, hip.z);
            const glm::vec3 d = glm::vec3(inv * glm::vec4(foot, 1.f)) - hip;
            const f32 L = std::clamp(glm::length(d), 0.35f * (l1 + l2), l1 + l2 - 0.002f);
            const glm::vec3 e = glm::normalize(d);
            const f32 kneeA  = kPi - std::acos(std::clamp((l1 * l1 + l2 * l2 - L * L) / (2.f * l1 * l2), -1.f, 1.f));
            const f32 thighA = std::acos(std::clamp((l1 * l1 + L * L - l2 * l2) / (2.f * l1 * L), -1.f, 1.f));
            const f32 tLock = std::asin(std::clamp(e.z, -1.f, 1.f)) + thighA;
            const f32 aLock = std::atan2(e.x, -e.y);
            abdT  = abdT  + (aLock - abdT) * lockW;
            thigh = thigh + (tLock - thigh) * lockW;
            knee  = knee  + (kneeA - knee) * lockW;
        };
        lock(ThighL, m_ikRaiseL, abdTL, thighL, kneeL);
        lock(ThighR, m_ikRaiseR, abdTR, thighR, kneeR);
    }
    const mat4 tL = pelvis * about(pv[ThighL], rz(abdTL) * rx(-thighL));
    const mat4 tR = pelvis * about(pv[ThighR], rz(abdTR) * rx(-thighR));
    // ── Füße: Abrollen aus der Animation, auf dem Boden der Neigung folgend ──
    auto footRot = [&](const float (&wk)[gait::kN], const float (&jg)[gait::kN], f32 q,
                       const float (&jmp)[gait::kJumpN], f32 thigh, f32 knee, f32 abdT, f32 gP, f32 gR, f32 side) {
        const f32 clip  = fw * gaitRad(wk, jg, q, run) * 0.6f + a * jr(jmp) * 0.6f;   // Spitze hoch = +
        // auf dem Boden (Fuß flach in der Animation) liegt er auf der Neigung auf
        const f32 plant = (1.f - a) * (1.f - m_swim) * (1.f - smoothstepf(0.15f, 0.45f, std::abs(clip)));
        const f32 pitch = clip + gP * plant;
        const f32 roll  = gR * plant * side - abdT;    // Abspreizen ausgleichen → Sohle bleibt waagerecht
        return rx(thigh - knee - pitch) * rz(roll);
    };
    const mat4 fL = about(pv[FootL], footRot(kWalk_foot, kJog_foot, p,  gait::kJump_footL, thighL, kneeL, abdTL, m_gPitchL, m_gRollL,  1.f));
    const mat4 fR = about(pv[FootR], footRot(kWalk_foot, kJog_foot, pR, gait::kJump_footR, thighR, kneeR, abdTR, m_gPitchR, m_gRollR, -1.f));
    const mat4 uL = spine * about(pv[UpperArmL], rx(uaL) * rz(-adductL));
    const mat4 uR = spine * about(pv[UpperArmR], rx(uaR) * rz(adductR));

    m_bones[Pelvis]    = pelvis;
    m_bones[Spine]     = spine;
    m_bones[Head]      = head;
    m_bones[ThighL]    = tL;
    m_bones[ShinL]     = tL * about(pv[ShinL], rx(kneeL));
    m_bones[FootL]     = m_bones[ShinL] * fL;
    m_bones[ThighR]    = tR;
    m_bones[ShinR]     = tR * about(pv[ShinR], rx(kneeR));
    m_bones[FootR]     = m_bones[ShinR] * fR;

    // ── Haare: wippen im Schritt-Rhythmus, federn weich nach ──
    {
        const f32 stepBounce = std::sin(4.f * kPi * (p - 0.18f));           // zweimal je Doppelschritt
        const f32 sideSwing  = std::sin(2.f * kPi * p - 0.9f);
        const f32 tx = fw * (0.07f + 0.05f * run) * stepBounce + fw * (0.05f + 0.08f * run) + a * 0.14f
                     + id * 0.012f * std::sin(t * 1.3f);
        const f32 tz = fw * (0.05f + 0.03f * run) * sideSwing + id * 0.01f * std::sin(t * 0.9f + 1.f);
        // Feder mit Dämpfung (zieht nach, schwingt kaum über)
        const f32 k = 90.f, dmp = 11.f, h = std::min(dt, 0.05f);
        m_hairVX += ((tx - m_hairX) * k - m_hairVX * dmp) * h; m_hairX += m_hairVX * h;
        m_hairVZ += ((tz - m_hairZ) * k - m_hairVZ * dmp) * h; m_hairZ += m_hairVZ * h;
        m_bones[Hair] = head * about(pv[Hair], rx(-m_hairX) * rz(m_hairZ));
    }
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
    // Fußsohlen dort, wo die Animation sie gerade hinsetzt (nicht nur Ruhelage)
    // → bergauf/bergab stimmt die Höhe auch mitten im Schritt
    auto sole = [&](Bone foot, Bone thigh) {
        glm::vec3 a = glm::vec3(m_bones[foot] * glm::vec4(m_pivot[foot], 1.f));
        a.y = 0.f;
        if (!std::isfinite(a.x)) a = glm::vec3(m_pivot[thigh].x, 0.f, 0.04f);
        return glm::vec3(world * glm::vec4(a.x * height, 0.f, (a.z + 0.03f) * height, 1.f));
    };
    const glm::vec3 fl = sole(FootL, ThighL), fr = sole(FootR, ThighR);
    const f32 dL = groundY(fl.x, fl.z) - y0, dR = groundY(fr.x, fr.z) - y0;   // Boden relativ zur Figur (m)
    {   // Neigung unter jedem Fuß (vorwärts = Pitch, seitlich = Roll)
        const glm::vec3 fw = glm::normalize(glm::vec3(world[2])), sd = glm::normalize(glm::vec3(world[0]));
        const f32 e = 0.12f;
        auto slope = [&](const glm::vec3& f, const glm::vec3& d) {
            return std::atan((groundY(f.x + d.x * e, f.z + d.z * e) - groundY(f.x - d.x * e, f.z - d.z * e)) / (2.f * e));
        };
        const f32 kk = 1.f - std::exp(-dt * 12.f);
        m_gPitchL += (std::clamp(slope(fl, fw), -0.8f, 0.8f) - m_gPitchL) * kk;
        m_gPitchR += (std::clamp(slope(fr, fw), -0.8f, 0.8f) - m_gPitchR) * kk;
        m_gRollL  += (std::clamp(slope(fl, sd), -0.6f, 0.6f) - m_gRollL) * kk;
        m_gRollR  += (std::clamp(-slope(fr, sd), -0.6f, 0.6f) - m_gRollR) * kk;
    }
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
