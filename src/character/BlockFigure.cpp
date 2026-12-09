#include "character/BlockFigure.h"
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

constexpr f32 kUnits = 29.f;                          // Figur: 11 Beine + 10 Rumpf + 8 Kopf
constexpr f32 kU = BlockFigure::kHeight / kUnits;     // Meter je Einheit
constexpr f32 kTex = 1024.f;                          // Größe des Haut-Tilesets

struct Rect { f32 x0, y0, x1, y1; };
// Flächen in der Reihenfolge +x, −x, +y, −y, +z (vorn), −z (hinten)
struct PartDef {
    glm::vec3 pivot;      // Drehpunkt (Einheiten, Füße bei y = 0, Blick nach +z)
    glm::vec3 mn, mx;     // Quader relativ zum Drehpunkt (Einheiten)
    Rect face[6];
};

// Felder im Tileset (linke Hälfte = Gnom; Gnomin +512 px)
const PartDef kParts[6] = {
    // Kopf
    { { 0, 21, 0 }, { -4, 0, -4 }, { 4, 8, 4 },
      { { 256, 139, 370, 256 }, { 25, 139, 139, 256 }, { 139, 25, 256, 139 }, { 139, 256, 256, 370 },
        { 139, 139, 256, 256 }, { 370, 139, 486, 256 } } },
    // Rumpf
    { { 0, 11, 0 }, { -4, 0, -2 }, { 4, 10, 2 },
      { { 256, 435, 306, 575 }, { 88, 435, 139, 575 }, { 139, 383, 256, 435 }, { 150, 585, 245, 600 },
        { 139, 435, 256, 601 }, { 306, 435, 424, 575 } } },
    // rechter Arm (−x): Vorderansicht aus dem linken Arm-Kreuz, Rücken aus der Rückansicht (gespiegelt)
    { { -5.75f, 20.5f, 0 }, { -1.75f, -9.f, -1.75f }, { 1.75f, 0.5f, 1.75f },
      { { 127, 639, 178, 765 }, { 25, 639, 76, 765 }, { 76, 589, 127, 639 }, { 80, 750, 123, 764 },
        { 76, 639, 127, 765 }, { 461, 639, 410, 765 } } },
    // linker Arm (+x): Spiegelbild des rechten (x0 > x1 = gespiegelt), Rücken aus der Rückansicht
    { { 5.75f, 20.5f, 0 }, { -1.75f, -9.f, -1.75f }, { 1.75f, 0.5f, 1.75f },
      { { 76, 639, 25, 765 }, { 178, 639, 127, 765 }, { 127, 589, 76, 639 }, { 123, 750, 80, 764 },
        { 127, 639, 76, 765 }, { 410, 639, 461, 765 } } },
    // rechtes Bein (−x): vorn aus der Vorderansicht, hinten aus der Rückansicht
    { { -2, 11, 0 }, { -2, -11, -2 }, { 2, 0, 2 },
      { { 410, 833, 461, 997 }, { 25, 833, 76, 997 }, { 76, 782, 127, 833 }, { 80, 985, 123, 996 },
        { 76, 833, 127, 997 }, { 359, 833, 410, 997 } } },
    // linkes Bein (+x)
    { { 2, 11, 0 }, { -2, -11, -2 }, { 2, 0, 2 },
      { { 178, 833, 229, 997 }, { 257, 833, 308, 997 }, { 308, 782, 359, 833 }, { 312, 985, 355, 996 },
        { 127, 833, 178, 997 }, { 308, 833, 359, 997 } } },
};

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
    const f32 xoff = skin == 1 ? 512.f : 0.f;
    for (int p = 0; p < Count; ++p) {
        std::vector<FigVertex> v;
        addBox(v, kParts[p], xoff);
        m_vb[p] = bgfx::createVertexBuffer(bgfx::copy(v.data(), (u32)(v.size() * sizeof(FigVertex))), FigVertex::layout);
    }
    if (!bgfx::isValid(m_ib)) {
        std::vector<u16> idx;
        for (u16 f = 0; f < 6; ++f) for (u16 k : { 0, 1, 2, 0, 2, 3 }) idx.push_back((u16)(f * 4 + k));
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
    const f32 bob = std::abs(std::cos(m_phase)) * 0.035f * std::min(m_amp, 1.f) * (1.f - m_swim);
    const f32 breathe = std::sin(m_time * 1.8f) * 0.008f * (1.f - std::min(m_amp, 1.f));
    const f32 lean = 0.16f * m_run + 0.95f * m_swim;
    const glm::vec3 hip(0.f, 11.f * kU, 0.f);
    // Oberkörper: wippt und neigt sich beim Rennen/Schwimmen um die Hüfte
    const glm::mat4 upper = T(glm::vec3(0.f, bob, 0.f)) * T(hip) * Rx(lean) * T(-hip);
    const glm::mat4 lower = T(glm::vec3(0.f, bob, 0.f));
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
        bgfx::setIndexBuffer(m_ib);
        bgfx::setTexture(0, m_sampler, m_tex);
        bindShadowTexture();   // Schatten der Umgebung auf der Figur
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
