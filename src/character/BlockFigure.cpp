#include "character/BlockFigure.h"
#include "sky/Clouds.h"
#include "renderer/Texture.h"
#include "renderer/Shaders.h"

#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <vector>

namespace wg {

bgfx::VertexLayout FigVertex::layout;
void FigVertex::initLayout() {
    layout.begin()
        .add(bgfx::Attrib::Position,  3, bgfx::AttribType::Float)
        .add(bgfx::Attrib::Normal,    3, bgfx::AttribType::Float)
        .add(bgfx::Attrib::TexCoord0, 2, bgfx::AttribType::Float)
        .end();
}

namespace {

constexpr f32 kUnits = 32.f;                          // Figur: 11 Beine + 11 Rumpf + 10 Kopf
constexpr f32 kU = BlockFigure::kHeight / kUnits;     // Meter je Einheit
constexpr f32 kTex = 1024.f;                          // Größe des Haut-Tilesets

struct Rect { f32 x0, y0, x1, y1; };
// Flächen in der Reihenfolge +x, −x, +y, −y, +z (vorn), −z (hinten)
struct PartDef {
    glm::vec3 pivot;      // Drehpunkt (Einheiten, Füße bei y = 0, Blick nach +z)
    glm::vec3 mn, mx;     // Quader relativ zum Drehpunkt (Einheiten)
    Rect face[6];
};

// Felder im Tileset (assets/skins/gnome_skins.jpg, 1024 × 1024): links der Gnom, rechts die Gnomin.
// Das Tileset zeigt Rumpf, Arme und Beine nur von vorn: Seiten und Rücken nehmen einen hautfarbenen
// Streifen vom Rand (Hosenbund/Träger laufen so rundherum), der Hinterkopf die Haare von oben.
// Hände: unten endet das Feld vor der Kerbe im Bild (geschlossen, Hautfarbe)
// Maße der Teile (Einheiten): Beine 5 × 11, Rumpf 10,5 × 11, Arme 3,5 × 11, Kopf 8,5 × 10 – stämmig wie im Bild
const PartDef kSkinParts[2][6] = {
  { // Gnom
    { { 0, 22, 0 }, { -4.25f, 0, -4.25f }, { 4.25f, 10, 4.25f },     // Kopf (Bart reicht unter das Gesicht)
      { { 322, 183, 453, 320 }, { 59, 183, 190, 320 }, { 190, 50, 322, 183 }, { 205, 405, 307, 452 },
        { 190, 183, 322, 372 }, { 190, 50, 322, 183 } } },
    { { 0, 11, 0 }, { -5.25f, 0, -3.f }, { 5.25f, 11, 3.f },          // Rumpf
      { { 134, 512, 158, 696 }, { 134, 512, 158, 696 }, { 226, 463, 287, 510 }, { 160, 672, 210, 693 },
        { 132, 512, 386, 696 }, { 134, 512, 158, 696 } } },
    { { -7.f, 21.5f, 0 }, { -1.75f, -10.5f, -1.75f }, { 1.75f, 0.5f, 1.75f },   // rechter Arm (im Bild links)
      { { 51, 512, 118, 684 }, { 51, 512, 118, 684 }, { 53, 514, 116, 530 }, { 53, 672, 116, 683 },
        { 51, 512, 118, 684 }, { 118, 512, 51, 684 } } },
    { { 7.f, 21.5f, 0 }, { -1.75f, -10.5f, -1.75f }, { 1.75f, 0.5f, 1.75f },    // linker Arm
      { { 407, 512, 474, 684 }, { 407, 512, 474, 684 }, { 409, 514, 472, 530 }, { 409, 672, 472, 683 },
        { 407, 512, 474, 684 }, { 474, 512, 407, 684 } } },
    { { -2.6f, 11, 0 }, { -2.5f, -11, -2.5f }, { 2.5f, 0, 2.5f },        // rechtes Bein (im Bild links)
      { { 108, 768, 241, 973 }, { 108, 768, 241, 973 }, { 110, 772, 240, 800 }, { 112, 958, 238, 972 },
        { 102, 768, 241, 973 }, { 241, 768, 108, 973 } } },
    { { 2.6f, 11, 0 }, { -2.5f, -11, -2.5f }, { 2.5f, 0, 2.5f },         // linkes Bein
      { { 284, 768, 417, 973 }, { 284, 768, 417, 973 }, { 286, 772, 416, 800 }, { 288, 958, 414, 972 },
        { 284, 768, 424, 973 }, { 417, 768, 284, 973 } } },
  },
  { // Gnomin
    { { 0, 22, 0 }, { -4.25f, 0, -4.25f }, { 4.25f, 10, 4.25f },
      { { 833, 183, 964, 320 }, { 571, 183, 702, 320 }, { 702, 50, 833, 183 }, { 717, 418, 818, 452 },
        { 702, 183, 833, 372 }, { 702, 50, 833, 183 } } },
    { { 0, 11, 0 }, { -5.25f, 0, -3.f }, { 5.25f, 11, 3.f },
      { { 633, 512, 657, 696 }, { 633, 512, 657, 696 }, { 721, 470, 782, 510 }, { 640, 680, 690, 694 },
        { 631, 512, 891, 696 }, { 633, 512, 657, 696 } } },
    { { -7.f, 21.5f, 0 }, { -1.75f, -10.5f, -1.75f }, { 1.75f, 0.5f, 1.75f },
      { { 550, 512, 616, 684 }, { 550, 512, 616, 684 }, { 552, 514, 614, 530 }, { 552, 672, 614, 683 },
        { 550, 512, 616, 684 }, { 616, 512, 550, 684 } } },
    { { 7.f, 21.5f, 0 }, { -1.75f, -10.5f, -1.75f }, { 1.75f, 0.5f, 1.75f },
      { { 906, 512, 973, 684 }, { 906, 512, 973, 684 }, { 908, 514, 971, 530 }, { 908, 672, 971, 683 },
        { 906, 512, 973, 684 }, { 973, 512, 906, 684 } } },
    { { -2.6f, 11, 0 }, { -2.5f, -11, -2.5f }, { 2.5f, 0, 2.5f },
      { { 604, 768, 728, 973 }, { 604, 768, 728, 973 }, { 606, 772, 726, 800 }, { 608, 958, 724, 972 },
        { 604, 768, 728, 973 }, { 728, 768, 604, 973 } } },
    { { 2.6f, 11, 0 }, { -2.5f, -11, -2.5f }, { 2.5f, 0, 2.5f },
      { { 781, 768, 905, 973 }, { 781, 768, 905, 973 }, { 783, 772, 903, 800 }, { 785, 958, 901, 972 },
        { 781, 768, 905, 973 }, { 905, 768, 781, 973 } } },
  },
};
const PartDef (&kParts)[6] = kSkinParts[0];   // Maße und Drehpunkte (gleich für beide)

void addBox(std::vector<FigVertex>& v, const PartDef& p, f32 xoff) {
    const glm::vec3 a = p.mn * kU, b = p.mx * kU;
    auto uv = [&](const Rect& r, f32 s, f32 t) {
        const f32 in = 2.f;   // Rand der Felder (Kontur) knapp mitnehmen
        const f32 lo = std::min(r.x0, r.x1), hi = std::max(r.x0, r.x1);
        const f32 u = r.x1 < r.x0 ? hi - in - (hi - lo - 2.f * in) * s    // gespiegeltes Feld
                                  : lo + in + (hi - lo - 2.f * in) * s;
        return glm::vec2((u + xoff) / kTex, (r.y0 + in + (r.y1 - r.y0 - 2.f * in) * t) / kTex);
    };
    auto quad = [&](const glm::vec3& n, const Rect& r, glm::vec3 c0, glm::vec3 c1, glm::vec3 c2, glm::vec3 c3) {
        const glm::vec3 cs[4] = { c0, c1, c2, c3 };
        const glm::vec2 ts[4] = { uv(r, 0, 0), uv(r, 1, 0), uv(r, 1, 1), uv(r, 0, 1) };
        for (int k = 0; k < 4; ++k) v.push_back({ cs[k].x, cs[k].y, cs[k].z, n.x, n.y, n.z, ts[k].x, ts[k].y });
    };
    // +x: U entlang −z
    quad({ 1, 0, 0 }, p.face[0], { b.x, b.y, b.z }, { b.x, b.y, a.z }, { b.x, a.y, a.z }, { b.x, a.y, b.z });
    // −x: U entlang +z
    quad({ -1, 0, 0 }, p.face[1], { a.x, b.y, a.z }, { a.x, b.y, b.z }, { a.x, a.y, b.z }, { a.x, a.y, a.z });
    // oben: U +x, V nach vorn (+z)
    quad({ 0, 1, 0 }, p.face[2], { a.x, b.y, a.z }, { b.x, b.y, a.z }, { b.x, b.y, b.z }, { a.x, b.y, b.z });
    // unten: U +x, V nach hinten
    quad({ 0, -1, 0 }, p.face[3], { a.x, a.y, b.z }, { b.x, a.y, b.z }, { b.x, a.y, a.z }, { a.x, a.y, a.z });
    // vorn (+z): U +x
    quad({ 0, 0, 1 }, p.face[4], { a.x, b.y, b.z }, { b.x, b.y, b.z }, { b.x, a.y, b.z }, { a.x, a.y, b.z });
    // hinten (−z): U −x
    quad({ 0, 0, -1 }, p.face[5], { b.x, b.y, a.z }, { a.x, b.y, a.z }, { a.x, a.y, a.z }, { b.x, a.y, a.z });
}

inline glm::mat4 T(const glm::vec3& v) { return glm::translate(glm::mat4(1.f), v); }
inline glm::mat4 Rx(f32 a) { return glm::rotate(glm::mat4(1.f), a, glm::vec3(1, 0, 0)); }
inline glm::mat4 Ry(f32 a) { return glm::rotate(glm::mat4(1.f), a, glm::vec3(0, 1, 0)); }
inline glm::mat4 Rz(f32 a) { return glm::rotate(glm::mat4(1.f), a, glm::vec3(0, 0, 1)); }

} // namespace

BlockFigure::~BlockFigure() { release(); }

void BlockFigure::release() {
    for (auto& vb : m_vb) { if (bgfx::isValid(vb)) bgfx::destroy(vb); vb = BGFX_INVALID_HANDLE; }
    if (bgfx::isValid(m_ib)) bgfx::destroy(m_ib);
    if (bgfx::isValid(m_tex)) bgfx::destroy(m_tex);
    if (bgfx::isValid(m_sampler)) bgfx::destroy(m_sampler);
    m_ib = BGFX_INVALID_HANDLE; m_tex = BGFX_INVALID_HANDLE; m_sampler = BGFX_INVALID_HANDLE;
    m_skin = -1;
}

bool BlockFigure::load(const std::string& skinFile, int skin, bool reloadTexture) {
    if (reloadTexture && bgfx::isValid(m_tex)) { bgfx::destroy(m_tex); m_tex = BGFX_INVALID_HANDLE; }
    if (skin == m_skin && valid()) return true;
    for (auto& vb : m_vb) { if (bgfx::isValid(vb)) bgfx::destroy(vb); vb = BGFX_INVALID_HANDLE; }
    if (!bgfx::isValid(m_tex))
        // heller Hintergrund des Tilesets (zwischen Fingern, an Rändern) mit Hautfarbe der Nachbarn füllen
        m_tex = loadTextureFilled(skinFile, 244, 245, 237, 40, BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
    if (!bgfx::isValid(m_sampler)) m_sampler = bgfx::createUniform("s_skin", bgfx::UniformType::Sampler);
    for (int p = 0; p < Count; ++p) {
        std::vector<FigVertex> v;
        const PartDef& pd = kSkinParts[std::clamp(skin, 0, 1)][p];
        addBox(v, pd, 0.f);
        if (skin == 1 && p == Head) {
            // Gnomin: zwei Zöpfe seitlich am Hinterkopf (Haarfarbe aus dem Feld oben auf dem Kopf)
            const Rect hair = pd.face[2];
            const Rect hairS{ hair.x0 + (hair.x1 - hair.x0) * 0.35f, hair.y0 + (hair.y1 - hair.y0) * 0.1f,
                              hair.x0 + (hair.x1 - hair.x0) * 0.65f, hair.y0 + (hair.y1 - hair.y0) * 0.4f };
            for (const f32 sx : { -1.f, 1.f }) {
                PartDef tail = pd;
                tail.mn = { sx * 4.25f - 0.8f + sx * 0.8f, -3.0f, -3.4f };
                tail.mx = { sx * 4.25f + 0.8f + sx * 0.8f, 6.0f, -1.8f };
                for (Rect& r : tail.face) r = hairS;
                addBox(v, tail, 0.f);
                PartDef band = pd;   // Haarband
                band.mn = { tail.mn.x - 0.2f, 3.0f, tail.mn.z - 0.2f };
                band.mx = { tail.mx.x + 0.2f, 4.0f, tail.mx.z + 0.2f };
                const Rect bandR{ hair.x0 + 2.f, hair.y0 + 2.f, hair.x0 + 8.f, hair.y0 + 8.f };   // dunkle Ecke des Haarfelds
                for (Rect& r : band.face) r = bandR;
                addBox(v, band, 0.f);
            }
        }
        m_quads[p] = (u32)(v.size() / 4);
        m_vb[p] = bgfx::createVertexBuffer(bgfx::copy(v.data(), (u32)(v.size() * sizeof(FigVertex))), FigVertex::layout);
    }
    if (!bgfx::isValid(m_ib)) {
        std::vector<u16> idx;
        for (u16 f = 0; f < 6 * 5; ++f) for (u16 k : { 0, 1, 2, 0, 2, 3 }) idx.push_back((u16)(f * 4 + k));
        m_ib = bgfx::createIndexBuffer(bgfx::copy(idx.data(), (u32)(idx.size() * sizeof(u16))));
    }
    m_skin = skin;
    return valid();
}

void BlockFigure::update(f32 dt, f32 fwd, f32 side, f32 runSpeed, bool airborne, bool swimming) {
    m_time += dt;
    const f32 speed = std::sqrt(fwd * fwd + side * side);
    const f32 dir = fwd < -0.2f ? -1.f : 1.f;   // rückwärts: Beine andersherum
    // Schrittlänge ~0,55 m je halbem Takt (kleine Figur)
    m_phase += dt * speed / 0.55f * 1.5708f * dir;
    const f32 target = std::clamp(speed / std::max(runSpeed, 0.1f), 0.f, 1.3f);
    m_amp += (target - m_amp) * (1.f - std::exp(-dt * 10.f));
    m_run += (std::clamp((speed - runSpeed * 0.9f) / (runSpeed * 0.5f), 0.f, 1.f) - m_run) * (1.f - std::exp(-dt * 6.f));
    m_air += ((airborne ? 1.f : 0.f) - m_air) * (1.f - std::exp(-dt * 12.f));
    m_swim += ((swimming ? 1.f : 0.f) - m_swim) * (1.f - std::exp(-dt * 5.f));
    m_swingT += dt;
}

glm::mat4 BlockFigure::partMatrix(int p) const {
    const f32 s = std::sin(m_phase), amp = std::min(m_amp, 1.f) * (0.75f + 0.25f * m_run);
    const f32 breathe = std::sin(m_time * 1.8f) * 0.008f * (1.f - std::min(m_amp, 1.f));
    const f32 lean = 0.16f * m_run + 0.95f * m_swim;
    const glm::vec3 hip(0.f, 11.f * kU, 0.f);
    // Oberkörper: wippt und neigt sich beim Rennen/Schwimmen um die Hüfte
    // kein Wippen: die Figur bleibt beim Gehen auf derselben Höhe wie im Stehen
    const glm::mat4 upper = T(hip) * Rx(lean) * T(-hip);
    const glm::mat4 lower(1.f);
    const PartDef& d = kParts[p];
    const glm::vec3 pv = d.pivot * kU;
    const f32 swimT = m_time * 4.2f;
    switch (p) {
    case Head: {
        const f32 look = std::sin(m_time * 0.45f) * 0.10f * (1.f - std::min(m_amp, 1.f));
        return upper * T(pv + glm::vec3(0.f, breathe, 0.f)) * Ry(look) * Rx(-lean * 0.7f - 0.05f * m_run);
    }
    case Body:
        return upper * T(pv + glm::vec3(0.f, breathe * 0.5f, 0.f));
    case ArmR: case ArmL: {
        const f32 sg = p == ArmR ? 1.f : -1.f;   // rechter Arm schwingt mit dem linken Bein
        f32 ax = sg * s * amp * 0.95f;
        f32 az = -sg * (0.05f + 0.03f * std::sin(m_time * 1.8f));   // leicht vom Körper ab
        // Sprung: Arme gehen nach vorn und außen
        ax = ax * (1.f - m_air) + (-0.55f) * m_air;
        az = az * (1.f - m_air) - sg * 0.45f * m_air;
        // Schwimmen: Brustzüge
        ax = ax * (1.f - m_swim) + (-2.3f + 0.6f * std::sin(swimT)) * m_swim;
        az = az * (1.f - m_swim) - sg * (0.35f + 0.45f * std::sin(swimT)) * m_swim;
        // Abbauen / Setzen: rechter Arm schlägt nach vorn
        if (p == ArmR && m_swingT < 0.32f) ax += -1.9f * std::sin(3.14159f * m_swingT / 0.32f);
        return upper * T(pv) * Rz(az) * Rx(ax);
    }
    case LegR: case LegL: {
        const f32 sg = p == LegR ? -1.f : 1.f;
        f32 lx = sg * s * amp * 0.85f;
        lx = lx * (1.f - m_air) + (p == LegR ? -0.45f : 0.25f) * m_air;
        lx = lx * (1.f - m_swim) + (0.95f + 0.35f * std::sin(m_time * 9.f) * sg) * m_swim;
        return (p == LegR || p == LegL ? lower : upper) * T(pv) * Rx(lx);
    }
    }
    return glm::mat4(1.f);
}

void BlockFigure::submit(bgfx::ViewId view, bgfx::ProgramHandle prog, const glm::mat4& world, u64 state) const {
    if (!valid() || !bgfx::isValid(prog)) return;
    for (int p = 0; p < Count; ++p) {
        const glm::mat4 m = world * partMatrix(p);
        bgfx::setTransform(&m[0][0]);
        bgfx::setVertexBuffer(0, m_vb[p]);
        bgfx::setIndexBuffer(m_ib, 0, m_quads[p] * 6);
        bgfx::setTexture(0, m_sampler, m_tex);
        bindShadowTexture();   // Schatten der Umgebung auf der Figur
        Clouds::bindOro();
        bgfx::setState(state);
        bgfx::submit(view, prog);
    }
}

void BlockFigure::draw(bgfx::ViewId view, bgfx::ProgramHandle prog, const glm::mat4& world) const {
    submit(view, prog, world, BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_WRITE_Z
                              | BGFX_STATE_DEPTH_TEST_LESS | BGFX_STATE_MSAA);
}

void BlockFigure::drawDepth(bgfx::ViewId view, bgfx::ProgramHandle prog, const glm::mat4& world) const {
    submit(view, prog, world, BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS);
}

} // namespace wg
