#include "character/BlockFigure.h"
#include "sky/Clouds.h"
#include "renderer/Texture.h"
#include "renderer/Shaders.h"
#include "game/Gear.h"

#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <vector>
#include <string>
#include <unordered_map>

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
    m_loaded = false;
}

namespace {
// gefülltes Tileset im RAM (für jedes Aussehen wird eine bemalte Kopie hochgeladen)
struct SkinImage { std::vector<u8> rgba; int w = 0, h = 0; };
std::unordered_map<std::string, SkinImage> g_skins;

// Quader mit einem Farbfeld auf allen Seiten (Einheiten relativ zum Gelenk des Teils)
void addPatchBox(std::vector<FigVertex>& v, const PartDef& part, glm::vec3 a, glm::vec3 b, const looks::Patch& pt) {
    PartDef d = part;
    d.mn = glm::min(a, b);
    d.mx = glm::max(a, b);
    for (Rect& r : d.face) r = { pt.x0, pt.y0, pt.x1, pt.y1 };
    addBox(v, d, 0.f);
}

// angelegte Ausrüstung als Quader am jeweiligen Körperteil (Form je Stil, Farben aus den Farbfeldern des Platzes)
// Einheiten: Kopf x ±4,25, y 0…10, z ±4,25 · Rumpf x ±5,25, y 0…11, z ±3 · Arme x ±1,75, y −10,5…0,5 · Beine x ±2,5, y −11…0
void addGearParts(std::vector<FigVertex>& v, const PartDef& pd, int part, const Look& lk) {
    using namespace looks;
    auto box = [&](int slot, int k, glm::vec3 a, glm::vec3 b) { addPatchBox(v, pd, a, b, gearPatch(slot, k)); };
    auto style = [&](int slot) -> int { const GearDef* d = gearDef(lk.gear[(size_t)slot]); return d ? d->style : -1; };
    const int head = style(GHead), sh = style(GShoulders), back = style(GBack), chest = style(GChest);
    const int hands = style(GHands), waist = style(GWaist), legs = style(GLegs), feet = style(GFeet);
    switch (part) {
    case 0:   // Kopf
        switch (head) {
        case HCap:
            box(GHead, 0, { -4.55f, 7.6f, -4.55f }, { 4.55f, 10.7f, 4.55f });
            box(GHead, 0, { -4.65f, 7.6f, 4.3f }, { 4.65f, 8.3f, 5.4f });     // Schirm
            box(GHead, 2, { -0.8f, 10.7f, -0.8f }, { 0.8f, 11.5f, 0.8f });   // Knopf
            break;
        case HBeanie:
            box(GHead, 0, { -4.55f, 7.4f, -4.55f }, { 4.55f, 11.0f, 4.55f });
            box(GHead, 1, { -4.75f, 6.9f, -4.75f }, { 4.75f, 8.1f, 4.75f });   // Umschlag
            box(GHead, 2, { -1.1f, 11.0f, -1.1f }, { 1.1f, 13.0f, 1.1f });     // Bommel
            break;
        case HHood:
            box(GHead, 0, { -4.85f, 10.0f, -4.85f }, { 4.85f, 11.0f, 4.6f });             // oben
            box(GHead, 0, { -4.85f, 0.5f, -4.95f }, { 4.85f, 10.0f, -4.25f });            // hinten
            for (const f32 sx : { -1.f, 1.f })
                box(GHead, 0, { sx > 0 ? 4.25f : -4.85f, 0.5f, -4.85f }, { sx > 0 ? 4.85f : -4.25f, 10.0f, 4.6f });   // Seiten
            box(GHead, 0, { -4.95f, 9.3f, 4.3f }, { 4.95f, 11.1f, 4.95f });               // Rand vorn oben
            for (const f32 sx : { -1.f, 1.f })
                box(GHead, 0, { sx > 0 ? 3.7f : -4.95f, 0.5f, 4.3f }, { sx > 0 ? 4.95f : -3.7f, 9.3f, 4.95f });
            box(GHead, 1, { -3.7f, 9.3f, 4.9f }, { 3.7f, 9.7f, 5.0f });                   // Ledersaum innen
            box(GHead, 0, { -1.4f, 9.0f, -6.4f }, { 1.4f, 10.4f, -4.9f });               // Zipfel hinten
            break;
        case HWizard: {
            box(GHead, 0, { -6.8f, 7.4f, -6.8f }, { 6.8f, 8.1f, 6.8f });                 // breite Krempe
            box(GHead, 0, { -4.5f, 8.1f, -4.5f }, { 4.5f, 10.8f, 4.5f });
            box(GHead, 1, { -4.6f, 8.1f, -4.6f }, { 4.6f, 9.1f, 4.6f });                 // goldenes Band
            box(GHead, 0, { -3.4f, 10.8f, -3.7f }, { 3.4f, 13.2f, 3.1f });
            box(GHead, 0, { -2.3f, 13.2f, -3.2f }, { 2.3f, 15.4f, 1.4f });
            box(GHead, 0, { -1.3f, 15.4f, -3.6f }, { 1.3f, 17.2f, -0.6f });              // Spitze knickt nach hinten
            box(GHead, 2, { -0.7f, 16.4f, -5.0f }, { 0.7f, 17.6f, -3.4f });
            box(GHead, 2, { 1.0f, 10.0f, 4.5f }, { 2.2f, 11.2f, 4.8f });                 // Sterne vorn
            box(GHead, 2, { -1.9f, 12.0f, 3.1f }, { -1.0f, 12.9f, 3.4f });
            break;
        }
        case HHelmet:
            box(GHead, 0, { -4.75f, 6.6f, -4.75f }, { 4.75f, 11.0f, 4.75f });
            box(GHead, 1, { -4.95f, 6.2f, -4.95f }, { 4.95f, 7.2f, 4.95f });             // Rand
            for (const f32 sx : { -1.f, 1.f })                                            // Wangenschutz
                box(GHead, 0, { sx > 0 ? 4.25f : -4.9f, 2.8f, -1.5f }, { sx > 0 ? 4.9f : -4.25f, 6.6f, 4.75f });
            box(GHead, 1, { -0.5f, 3.6f, 4.25f }, { 0.5f, 7.0f, 5.05f });               // Nasenschutz
            box(GHead, 2, { -0.7f, 11.0f, -5.2f }, { 0.7f, 12.6f, 4.4f });              // roter Kamm
            break;
        case HCirclet:
            box(GHead, 0, { -4.5f, 7.3f, 4.25f }, { 4.5f, 8.1f, 4.55f });
            box(GHead, 0, { -4.5f, 7.3f, -4.55f }, { 4.5f, 8.1f, -4.25f });
            box(GHead, 0, { 4.25f, 7.3f, -4.5f }, { 4.55f, 8.1f, 4.5f });
            box(GHead, 0, { -4.55f, 7.3f, -4.5f }, { -4.25f, 8.1f, 4.5f });
            box(GHead, 1, { -1.0f, 7.0f, 4.45f }, { 1.0f, 8.4f, 4.8f });                // Fassung
            box(GHead, 2, { -0.6f, 7.2f, 4.7f }, { 0.6f, 8.8f, 5.25f });                // leuchtender Stein
            break;
        case HBandana:
            box(GHead, 0, { -4.5f, 7.2f, -4.55f }, { 4.5f, 10.7f, 4.55f });
            box(GHead, 1, { -4.6f, 7.0f, -4.65f }, { 4.6f, 7.7f, 4.65f });               // Saum
            box(GHead, 0, { -1.0f, 6.4f, -5.4f }, { 1.0f, 8.0f, -4.55f });              // Knoten
            box(GHead, 0, { 0.2f, 4.0f, -5.2f }, { 1.4f, 6.4f, -4.7f });                // Zipfel
            box(GHead, 0, { -1.5f, 4.6f, -5.2f }, { -0.3f, 6.4f, -4.7f });
            break;
        case HGoggles:
            box(GHead, 0, { -4.5f, 8.6f, -4.5f }, { 4.5f, 10.8f, 4.5f });               // Lederkappe
            box(GHead, 1, { -4.55f, 7.4f, -4.55f }, { 4.55f, 8.4f, 4.55f });            // Band
            for (const f32 sx : { -1.f, 1.f }) {
                const f32 x0 = sx > 0 ? 0.5f : -3.7f, x1 = sx > 0 ? 3.7f : -0.5f;
                box(GHead, 1, { x0, 7.0f, 4.25f }, { x1, 9.6f, 5.5f });                 // Messingfassung
                box(GHead, 2, { x0 + 0.5f, 7.5f, 5.5f }, { x1 - 0.5f, 9.1f, 5.7f });    // Gläser
            }
            break;
        case HStraw:
            box(GHead, 0, { -7.2f, 7.6f, -7.2f }, { 7.2f, 8.2f, 7.2f });                 // Krempe
            box(GHead, 0, { -4.4f, 8.2f, -4.4f }, { 4.4f, 11.4f, 4.4f });
            box(GHead, 1, { -4.5f, 8.2f, -4.5f }, { 4.5f, 9.2f, 4.5f });                // Band
            break;
        default: break;
        }
        break;

    case 1:   // Rumpf
        // Hemd, Wams, Robe, Platte, Mantel, Weste
        switch (chest) {
        case CShirt:
            box(GChest, 0, { -5.45f, 2.0f, -3.2f }, { 5.45f, 11.15f, 3.2f });
            box(GChest, 1, { -2.0f, 10.3f, 3.15f }, { 2.0f, 11.2f, 3.35f });             // Kragen
            break;
        case CVest:
            box(GChest, 0, { -5.5f, 3.0f, -3.25f }, { 5.5f, 11.2f, -1.0f });             // Rücken
            for (const f32 sx : { -1.f, 1.f }) {
                box(GChest, 0, { sx > 0 ? 4.4f : -5.5f, 3.0f, -3.25f }, { sx > 0 ? 5.5f : -4.4f, 11.2f, 3.25f });   // Seiten
                box(GChest, 0, { sx > 0 ? 1.0f : -5.5f, 3.0f, 3.0f }, { sx > 0 ? 5.5f : -1.0f, 11.2f, 3.3f });      // Vorderteile
                box(GChest, 1, { sx > 0 ? 1.0f : -1.6f, 3.0f, 3.25f }, { sx > 0 ? 1.6f : -1.0f, 11.2f, 3.45f });    // Messingkante
                box(GChest, 0, { sx > 0 ? 2.4f : -4.4f, 4.0f, 3.3f }, { sx > 0 ? 4.4f : -2.4f, 6.2f, 3.8f });       // Taschen
            }
            for (int k = 0; k < 3; ++k) box(GChest, 2, { 1.7f, 5.0f + (f32)k * 2.0f, 3.3f }, { 2.4f, 5.7f + (f32)k * 2.0f, 3.6f });
            break;
        case CTunic:
            box(GChest, 0, { -5.5f, -1.4f, -3.25f }, { 5.5f, 11.2f, 3.25f });
            box(GChest, 1, { -5.6f, -1.6f, -3.35f }, { 5.6f, -0.6f, 3.35f });            // Saum
            box(GChest, 1, { -1.8f, 9.0f, 3.2f }, { 1.8f, 11.25f, 3.45f });              // Ausschnitt
            box(GChest, 2, { -0.4f, 8.4f, 3.4f }, { 0.4f, 9.2f, 3.6f });
            break;
        case CRobe:
            box(GChest, 0, { -5.55f, -0.4f, -3.3f }, { 5.55f, 11.2f, 3.3f });
            box(GChest, 1, { -0.9f, -0.4f, 3.25f }, { 0.9f, 11.2f, 3.5f });              // Zierstreifen vorn
            box(GChest, 1, { -5.6f, 10.2f, -3.4f }, { 5.6f, 11.3f, 3.4f });              // Kragen
            box(GChest, 2, { -1.3f, 7.0f, 3.45f }, { 1.3f, 9.4f, 3.7f });                // Brosche
            break;
        case CPlate:
            box(GChest, 0, { -5.75f, 1.4f, -3.5f }, { 5.75f, 11.3f, 3.6f });
            box(GChest, 1, { -5.85f, 1.0f, -3.6f }, { 5.85f, 2.0f, 3.7f });              // unterer Rand
            box(GChest, 1, { -5.85f, 10.6f, -3.6f }, { 5.85f, 11.5f, 3.7f });            // oberer Rand
            box(GChest, 2, { -1.5f, 5.2f, 3.6f }, { 1.5f, 8.6f, 3.95f });               // Wappen
            box(GChest, 1, { -5.6f, -0.2f, -3.4f }, { 5.6f, 1.4f, 3.4f });               // Kettenhemd darunter
            break;
        case CCoat:
            box(GChest, 0, { -5.55f, -0.6f, -3.3f }, { 5.55f, 11.2f, 3.3f });
            for (const f32 sx : { -1.f, 1.f })                                            // Revers
                box(GChest, 0, { sx > 0 ? 0.6f : -3.0f, 7.0f, 3.25f }, { sx > 0 ? 3.0f : -0.6f, 11.2f, 3.55f });
            for (int k = 0; k < 4; ++k) box(GChest, 1, { -2.2f, 1.0f + (f32)k * 1.7f, 3.3f }, { -1.4f, 1.7f + (f32)k * 1.7f, 3.6f });   // Knöpfe
            for (int k = 0; k < 4; ++k) box(GChest, 1, { 1.4f, 1.0f + (f32)k * 1.7f, 3.3f }, { 2.2f, 1.7f + (f32)k * 1.7f, 3.6f });
            box(GChest, 0, { -5.3f, -6.5f, -3.4f }, { 5.3f, -0.6f, -2.6f });             // Schöße hinten
            break;
        default: break;
        }
        // Hose: Bund am Rumpf
        if (legs == LPants || legs == LGreaves)
            box(GLegs, legs == LGreaves ? 1 : 0, { -5.5f, -0.05f, -3.25f }, { 5.5f, 2.3f, 3.25f });
        // Gürtel
        switch (waist) {
        case WBelt:
            box(GWaist, 0, { -5.6f, 0.5f, -3.4f }, { 5.6f, 1.8f, 3.4f });
            box(GWaist, 2, { -0.9f, 0.3f, 3.35f }, { 0.9f, 2.0f, 3.7f });
            break;
        case WSash:
            box(GWaist, 0, { -5.65f, 0.2f, -3.45f }, { 5.65f, 2.4f, 3.45f });
            box(GWaist, 0, { 3.2f, -3.2f, 3.2f }, { 4.5f, 0.6f, 3.65f });                // herabhängende Enden
            box(GWaist, 1, { 3.0f, -3.9f, 3.15f }, { 4.7f, -3.2f, 3.7f });               // Quaste
            box(GWaist, 2, { 3.4f, 0.6f, 3.3f }, { 4.4f, 2.6f, 3.9f });                  // Knoten
            break;
        case WToolBelt:
            box(GWaist, 0, { -5.6f, 0.5f, -3.4f }, { 5.6f, 1.8f, 3.4f });
            for (const f32 sx : { -1.f, 1.f })                                            // Werkzeugtaschen
                box(GWaist, 1, { sx > 0 ? 3.0f : -5.2f, -1.6f, 2.4f }, { sx > 0 ? 5.2f : -3.0f, 1.9f, 3.9f });
            box(GWaist, 2, { -1.2f, 0.0f, 3.35f }, { 1.2f, 2.3f, 3.75f });               // Zahnradschnalle
            break;
        default: break;
        }
        // Rücken
        switch (back) {
        case BCloak:
            box(GBack, 0, { -5.1f, -2.0f, -3.8f }, { 5.1f, 11.0f, -3.0f });
            box(GBack, 0, { -5.45f, 10.2f, -3.9f }, { 5.45f, 11.2f, -2.2f });            // Kragen über den Schultern
            for (const f32 sx : { -1.f, 1.f })
                box(GBack, 2, { sx * 3.6f - 0.5f, 10.0f, -4.0f }, { sx * 3.6f + 0.5f, 11.0f, -3.7f });   // Spangen
            break;
        case BLongCloak:
            box(GBack, 0, { -5.3f, -9.0f, -4.0f }, { 5.3f, 11.0f, -3.1f });
            box(GBack, 1, { -5.4f, -9.4f, -4.1f }, { 5.4f, -8.0f, -3.05f });            // Saum
            box(GBack, 0, { -5.6f, 10.0f, -4.1f }, { 5.6f, 11.3f, -2.0f });             // Kragen
            for (const f32 sx : { -1.f, 1.f })
                box(GBack, 2, { sx * 3.6f - 0.5f, 10.0f, -4.2f }, { sx * 3.6f + 0.5f, 11.1f, -3.9f });
            break;
        case BPack:
            box(GBack, 0, { -3.6f, 2.4f, -6.6f }, { 3.6f, 10.2f, -3.0f });              // Tornister
            box(GBack, 1, { -3.8f, 7.8f, -6.8f }, { 3.8f, 10.5f, -3.0f });              // Klappe
            box(GBack, 2, { -0.8f, 6.6f, -6.9f }, { 0.8f, 8.2f, -6.5f });               // Schloss
            for (const f32 sx : { -1.f, 1.f }) {
                box(GBack, 1, { sx * 3.0f - 0.5f, 2.0f, -3.25f }, { sx * 3.0f + 0.5f, 11.2f, 3.3f });   // Riemen
                box(GBack, 2, { sx * 4.0f - 0.9f, 8.0f, -6.0f }, { sx * 4.0f + 0.9f, 9.8f, -4.0f });     // Rädchen an der Seite
            }
            break;
        default: break;
        }
        break;

    case 2: case 3: {   // Arme
        const f32 out = part == 2 ? -1.f : 1.f;   // nach außen
        switch (chest) {
        case CShirt: case CVest:
            if (chest == CShirt) box(GChest, 0, { -1.95f, -3.6f, -1.95f }, { 1.95f, 0.7f, 1.95f });   // kurze Ärmel
            break;
        case CTunic: case CCoat:
            box(GChest, 0, { -1.95f, -7.4f, -1.95f }, { 1.95f, 0.7f, 1.95f });
            box(GChest, 1, { -2.05f, -7.6f, -2.05f }, { 2.05f, -6.6f, 2.05f });
            break;
        case CRobe:   // weite Ärmel
            box(GChest, 0, { -1.95f, -6.0f, -1.95f }, { 1.95f, 0.7f, 1.95f });
            box(GChest, 0, { -2.4f, -8.6f, -2.4f }, { 2.4f, -6.0f, 2.4f });
            box(GChest, 1, { -2.5f, -8.9f, -2.5f }, { 2.5f, -8.1f, 2.5f });
            break;
        case CPlate:
            box(GChest, 1, { -1.95f, -4.0f, -1.95f }, { 1.95f, 0.7f, 1.95f });           // Kettenärmel
            break;
        default: break;
        }
        switch (sh) {
        case SPlate: case SCrystal:
            box(GShoulders, 0, { -2.3f + out * 0.35f, -2.4f, -2.3f }, { 2.3f + out * 0.35f, 1.4f, 2.3f });
            box(GShoulders, 0, { -1.2f + out * 0.35f, 1.4f, -1.8f }, { 1.2f + out * 0.35f, 2.1f, 1.8f });
            box(GShoulders, 1, { -2.4f + out * 0.35f, -2.6f, -2.4f }, { 2.4f + out * 0.35f, -2.1f, 2.4f });
            if (sh == SCrystal) {   // Kristalle wachsen heraus
                box(GShoulders, 2, { -0.5f + out * 0.8f, 2.1f, -0.5f }, { 0.5f + out * 0.8f, 4.6f, 0.5f });
                box(GShoulders, 2, { -0.4f + out * 1.5f, 1.4f, 0.6f }, { 0.4f + out * 1.5f, 3.3f, 1.4f });
                box(GShoulders, 2, { -0.4f + out * 0.2f, 1.6f, -1.5f }, { 0.4f + out * 0.2f, 3.2f, -0.7f });
            }
            break;
        case SLeather:
            box(GShoulders, 0, { -2.2f + out * 0.3f, -1.6f, -2.2f }, { 2.2f + out * 0.3f, 1.0f, 2.2f });
            box(GShoulders, 1, { -2.3f + out * 0.3f, -1.9f, -2.3f }, { 2.3f + out * 0.3f, -1.4f, 2.3f });
            break;
        case SFur:
            box(GShoulders, 0, { -2.7f + out * 0.4f, -1.8f, -2.6f }, { 2.7f + out * 0.4f, 2.0f, 2.6f });
            box(GShoulders, 0, { -1.8f + out * 0.6f, 2.0f, -1.9f }, { 1.8f + out * 0.6f, 2.8f, 1.9f });
            box(GShoulders, 1, { -2.3f + out * 0.3f, -2.1f, 2.4f }, { 2.3f + out * 0.3f, -1.5f, 2.8f });   // Lederriemen
            break;
        default: break;
        }
        switch (hands) {
        case GGloves:
            box(GHands, 0, { -1.95f, -10.7f, -1.95f }, { 1.95f, -7.8f, 1.95f });
            box(GHands, 1, { -2.1f, -8.2f, -2.1f }, { 2.1f, -7.1f, 2.1f });             // Stulpe
            break;
        case GGauntlets:
            box(GHands, 0, { -2.1f, -10.8f, -2.1f }, { 2.1f, -6.8f, 2.1f });
            box(GHands, 0, { -2.4f, -7.2f, -2.4f }, { 2.4f, -5.6f, 2.4f });             // weite Stulpe
            box(GHands, 2, { -1.6f, -10.3f, 2.05f }, { 1.6f, -9.3f, 2.4f });            // Knöchel
            break;
        default: break;
        }
        break;
    }

    case 4: case 5:   // Beine
        if (chest == CRobe)   // Robe fällt bis zu den Knöcheln
            box(GChest, 0, { -2.85f, -9.4f, -2.85f }, { 2.85f, 0.1f, 2.85f });
        if (chest == CCoat)   // Mantelschöße vorn
            box(GChest, 0, { -2.7f, -5.6f, 2.3f }, { 2.7f, 0.1f, 2.8f });
        if (legs == LPants)
            box(GLegs, 0, { -2.65f, -8.4f, -2.65f }, { 2.65f, 0.1f, 2.65f });
        if (legs == LGreaves) {
            box(GLegs, 1, { -2.65f, -8.4f, -2.65f }, { 2.65f, 0.1f, 2.65f });            // Hose darunter
            box(GLegs, 0, { -2.4f, -8.2f, 2.5f }, { 2.4f, -1.0f, 3.1f });               // Schienen vorn
            box(GLegs, 0, { -2.9f, -8.2f, -2.4f }, { 2.9f, -6.6f, 2.4f });              // Ring unten
            box(GLegs, 2, { -1.0f, -5.4f, 3.0f }, { 1.0f, -3.6f, 3.5f });               // Kniebuckel
        }
        switch (feet) {
        case FShoes:
            box(GFeet, 0, { -2.7f, -10.4f, -2.7f }, { 2.7f, -8.2f, 3.3f });
            box(GFeet, 1, { -2.75f, -11.05f, -2.75f }, { 2.75f, -10.4f, 3.4f });        // Sohle
            break;
        case FBoots:
            box(GFeet, 0, { -2.75f, -10.4f, -2.75f }, { 2.75f, -5.0f, 3.3f });
            box(GFeet, 1, { -2.95f, -5.6f, -2.95f }, { 2.95f, -4.5f, 2.95f });          // Stulpe
            box(GFeet, 1, { -2.8f, -11.05f, -2.8f }, { 2.8f, -10.4f, 3.45f });          // Sohle
            box(GFeet, 2, { -0.8f, -8.0f, 3.25f }, { 0.8f, -7.0f, 3.55f });             // Schnalle
            break;
        case FSabatons:
            box(GFeet, 0, { -2.85f, -10.5f, -2.85f }, { 2.85f, -7.0f, 3.6f });
            box(GFeet, 0, { -2.2f, -10.5f, 3.6f }, { 2.2f, -8.8f, 4.4f });              // Stahlkappe
            box(GFeet, 1, { -2.9f, -11.05f, -2.9f }, { 2.9f, -10.5f, 4.5f });
            box(GFeet, 2, { -0.6f, -9.0f, 4.3f }, { 0.6f, -8.2f, 4.55f });
            break;
        case FCurly:
            box(GFeet, 0, { -2.6f, -10.5f, -2.6f }, { 2.6f, -8.6f, 3.6f });
            box(GFeet, 0, { -1.4f, -10.5f, 3.6f }, { 1.4f, -9.4f, 5.0f });              // Spitze …
            box(GFeet, 0, { -1.0f, -9.4f, 4.4f }, { 1.0f, -8.0f, 5.4f });               // … rollt sich ein
            box(GFeet, 2, { -0.6f, -8.0f, 4.0f }, { 0.6f, -7.2f, 5.0f });               // Quaste
            box(GFeet, 1, { -2.65f, -11.05f, -2.65f }, { 2.65f, -10.5f, 5.0f });
            break;
        default: break;
        }
        break;
    default: break;
    }
}

// Frisur und Bart als zusätzliche Quader am Kopf (Einheiten relativ zum Halsgelenk:
// Kopf x ±4,25, y 0…10, z ±4,25, Gesicht vorn bei +z)
void addLookParts(std::vector<FigVertex>& v, const PartDef& head, const Look& lkIn) {
    using looks::Patch;
    Look lk = lkIn;
    const bool helmet = gearHidesHair(lk.gear[GHead]);
    if (helmet) {   // Kopfbedeckung verdeckt die Frisur; bei Frauen bleiben Zöpfe sichtbar
        if (lk.hasBeard()) lk.hair = 10;
        else if (lk.hair == 3 || lk.hair == 4 || lk.hair == 7) lk.hair = 1;
    }
    auto box = [&](glm::vec3 a, glm::vec3 b, const Patch& pt) {
        PartDef d = head;
        d.mn = glm::min(a, b);
        d.mx = glm::max(a, b);
        for (Rect& r : d.face) r = { pt.x0, pt.y0, pt.x1, pt.y1 };
        addBox(v, d, 0.f);
    };
    const Patch& H = looks::kHairPatch;
    const Patch& B = looks::kBeardPatch;
    const Patch& T = looks::kTiePatch;
    // Zopf/Strähne mit Band; x0..x1, y0..y1, z0..z1
    auto tail = [&](f32 x0, f32 x1, f32 y0, f32 y1, f32 z0, f32 z1, f32 bandY) {
        box({ x0, y0, z0 }, { x1, y1, z1 }, H);
        if (bandY > -90.f) box({ x0 - 0.2f, bandY, z0 - 0.2f }, { x1 + 0.2f, bandY + 0.9f, z1 + 0.2f }, T);
    };
    // ── Ohren als 3D-Teile (Hautfarbe): Gnome groß und spitz, Zwerge kleiner und rund ──
    {
        const Patch& S = looks::kSkinPatch;
        for (const f32 sx : { -1.f, 1.f }) {
            if (lk.dwarf()) {
                box({ sx * 4.2f, 3.0f, 0.4f }, { sx * 4.85f, 5.1f, 1.7f }, S);
                box({ sx * 4.2f, 3.4f, 0.2f }, { sx * 4.6f, 4.7f, 0.4f }, S);
            } else {
                box({ sx * 4.2f, 2.8f, 0.3f }, { sx * 5.05f, 5.6f, 1.9f }, S);        // Ohrmuschel
                box({ sx * 4.2f, 5.6f, 0.0f }, { sx * 4.85f, 6.5f, 1.2f }, S);        // Spitze nach oben hinten
                box({ sx * 4.2f, 6.5f, -0.3f }, { sx * 4.65f, 7.2f, 0.5f }, S);
            }
        }
    }
    // ── Grundschalen: der Kopf ist kahl gemalt, das Haar sitzt als 3D-Teil darauf ──
    auto capTop = [&] { box({ -4.45f, 9.4f, -4.45f }, { 4.45f, 10.55f, 4.45f }, H); };
    auto sides = [&](f32 y0, f32 y1, f32 zf) { for (const f32 sx : { -1.f, 1.f }) box({ sx * 4.25f, y0, -4.45f }, { sx * 4.62f, y1, zf }, H); };
    auto back = [&](f32 y0, f32 y1) { box({ -4.45f, y0, -4.62f }, { 4.45f, y1, -4.25f }, H); };
    auto fringe = [&](f32 y0) {   // Stirnhaar mit ein paar Strähnen
        box({ -4.45f, y0, 4.25f }, { 4.45f, 10.0f, 4.62f }, H);
        box({ -3.3f, y0 - 0.55f, 4.28f }, { -1.9f, y0, 4.6f }, H);
        box({ 0.2f, y0 - 0.4f, 4.28f }, { 1.5f, y0, 4.6f }, H);
        box({ 2.5f, y0 - 0.65f, 4.28f }, { 3.6f, y0, 4.6f }, H);
    };
    if (lk.hasBeard()) {
        if (lk.hair == 1) { sides(5.2f, 8.0f, 1.4f); back(3.8f, 8.0f); }                          // Haarkranz
        else if (lk.hair != 4 && lk.hair != 10) { capTop(); sides(6.6f, 9.9f, 1.8f); back(3.8f, 9.9f); fringe(8.8f); }
    } else if (!helmet) {
        capTop(); sides(4.2f, 9.9f, 2.4f); back(1.5f, 9.9f); fringe(8.3f);
    }
    // ── Bart als 3D-Teile (Gesicht ist glatt gemalt) ──
    auto mustache = [&] { box({ -2.3f, 3.3f, 4.2f }, { 2.3f, 4.05f, 4.85f }, B); };
    auto mouthSides = [&] { for (const f32 sx : { -1.f, 1.f }) box({ sx * 1.15f, 2.7f, 4.2f }, { sx * 2.4f, 3.3f, 4.85f }, B); };
    auto cheeks = [&] { for (const f32 sx : { -1.f, 1.f }) box({ sx * 2.3f, 1.0f, 1.4f }, { sx * 4.5f, 5.5f, 4.75f }, B); };
    auto chin = [&] { box({ -2.4f, -0.8f, 2.6f }, { 2.4f, 2.75f, 4.9f }, B); mouthSides(); };
    if (lk.hasBeard()) {
        const int bd = lk.beard;
        if (lk.skin == 2) {   // Zwerge: immer reichlich Bart, Backenbart lässt das Kinn frei
            cheeks(); mustache();
            if (bd != 8) chin();
        } else {
            switch (bd) {
            case 0: case 4: case 6: case 9: cheeks(); chin(); mustache(); break;   // Vollbart (und lange Formen)
            case 2:   // Schnurrbart mit hängenden Enden
                mustache();
                for (const f32 sx : { -1.f, 1.f }) box({ sx * 1.9f, 2.5f, 4.2f }, { sx * 2.55f, 3.3f, 4.8f }, B);
                break;
            case 3: mustache(); mouthSides(); box({ -1.1f, -0.3f, 3.6f }, { 1.1f, 2.75f, 4.85f }, B); break;   // Spitzbart
            case 5: mustache(); break;                                   // Zwirbelbart (Spitzen unten)
            case 8: cheeks(); mustache(); break;                         // Backenbart
            default: break;                                              // ohne, Stoppeln (gemalt)
            }
        }
    }
    if (lk.skin == 2) {   // Zwerg: üppiges Haar, Bart immer mit Länge
        switch (lk.hair) {
        case 2:   // Kriegerzopf
            tail(-1.0f, 1.0f, -4.5f, 6.0f, -5.8f, -4.3f, 4.8f);
            box({ -1.2f, -1.6f, -6.0f }, { 1.2f, -0.8f, -4.1f }, T);
            box({ -0.7f, -5.6f, -5.6f }, { 0.7f, -4.5f, -4.6f }, H);
            break;
        case 3:   // Kriegerknoten
            box({ -2.2f, 9.6f, -4.0f }, { 2.2f, 12.8f, -0.4f }, H);
            box({ -2.3f, 9.6f, -4.1f }, { 2.3f, 10.3f, -0.3f }, T);
            break;
        case 4:   // Irokese, breit und hoch
            box({ -1.0f, 9.8f, -4.6f }, { 1.0f, 11.8f, -1.5f }, H);
            box({ -1.0f, 9.8f, -1.5f }, { 1.0f, 12.9f, 1.5f }, H);
            box({ -1.0f, 9.8f, 1.5f }, { 1.0f, 13.6f, 4.6f }, H);
            break;
        case 5:   // lange Mähne
            box({ -4.6f, -5.0f, -4.9f }, { 4.6f, 9.9f, -2.8f }, H);
            for (const f32 sx : { -1.f, 1.f }) box({ sx * 3.9f, -1.0f, -4.6f }, { sx * 4.75f, 9.7f, -0.8f }, H);
            break;
        case 6:   // wilde Mähne
            box({ -5.0f, 4.5f, -5.2f }, { 5.0f, 11.4f, 3.0f }, H);
            box({ -4.6f, 8.4f, 3.6f }, { 4.6f, 10.8f, 4.9f }, H);
            box({ -4.8f, -2.0f, -5.0f }, { 4.8f, 4.5f, -3.0f }, H);
            break;
        case 7:   // Wikingerzöpfe
            for (const f32 sx : { -1.f, 1.f }) {
                const f32 cx = sx * 4.9f;
                tail(cx - 0.7f, cx + 0.7f, -5.0f, 5.5f, 0.9f, 2.3f, -1.4f);
                box({ cx - 0.9f, 2.0f, 0.7f }, { cx + 0.9f, 2.8f, 2.5f }, T);
            }
            break;
        case 8:   // geflochtene Mähne: lang mit zwei Zöpfen auf dem Rücken
            box({ -4.6f, 0.5f, -4.9f }, { 4.6f, 9.9f, -2.8f }, H);
            for (const f32 sx : { -1.f, 1.f }) {
                const f32 cx = sx * 2.2f;
                tail(cx - 0.8f, cx + 0.8f, -6.5f, 1.0f, -5.4f, -4.0f, -1.5f);
                box({ cx - 1.0f, -5.0f, -5.6f }, { cx + 1.0f, -4.2f, -3.8f }, T);
            }
            break;
        case 9:   // Schmiedeknoten: kleiner Knoten oben, kurze Seitenzöpfe
            box({ -1.3f, 10.0f, -1.6f }, { 1.3f, 12.6f, 1.0f }, H);
            box({ -1.4f, 10.0f, -1.7f }, { 1.4f, 10.6f, 1.1f }, T);
            for (const f32 sx : { -1.f, 1.f }) {
                const f32 cx = sx * 4.9f;
                tail(cx - 0.6f, cx + 0.6f, 0.0f, 5.0f, 0.9f, 2.1f, 0.8f);
            }
            break;
        default: break;   // klassisch, Haarkranz (gemalt)
        }
        auto beardBase = [&] { box({ -3.0f, -1.6f, 3.0f }, { 3.0f, 0.5f, 4.8f }, B); };
        switch (lk.beard) {
        case 0:   // Vollbart mit runder Spitze
            beardBase();
            box({ -1.6f, -3.0f, 3.3f }, { 1.6f, -1.6f, 4.6f }, B);
            break;
        case 1:   // langer Bart
            box({ -3.4f, -5.0f, 3.0f }, { 3.4f, 0.5f, 4.9f }, B);
            box({ -2.4f, -7.0f, 3.3f }, { 2.4f, -5.0f, 4.7f }, B);
            box({ -1.2f, -8.2f, 3.6f }, { 1.2f, -7.0f, 4.4f }, B);
            break;
        case 2:   // geflochten mit Goldringen
            beardBase();
            box({ -1.0f, -7.5f, 3.3f }, { 1.0f, -1.6f, 4.6f }, B);
            box({ -1.2f, -3.6f, 3.1f }, { 1.2f, -2.9f, 4.8f }, T);
            box({ -1.2f, -6.0f, 3.1f }, { 1.2f, -5.3f, 4.8f }, T);
            box({ -0.6f, -8.4f, 3.5f }, { 0.6f, -7.5f, 4.4f }, B);
            break;
        case 3:   // zwei Zöpfe
            beardBase();
            for (const f32 sx : { -1.f, 1.f }) {
                box({ sx * 0.5f, -7.0f, 3.3f }, { sx * 2.1f, -1.6f, 4.6f }, B);
                box({ sx * 0.35f, -4.6f, 3.1f }, { sx * 2.25f, -3.9f, 4.8f }, T);
            }
            break;
        case 4:   // Gabelbart
            beardBase();
            for (const f32 sx : { -1.f, 1.f }) {
                box({ sx * 0.3f, -6.0f, 3.2f }, { sx * 2.6f, -1.6f, 4.7f }, B);
                box({ sx * 0.8f, -7.6f, 3.4f }, { sx * 2.2f, -6.0f, 4.5f }, B);
            }
            break;
        case 5:   // Fächerbart
            box({ -4.7f, -3.0f, 2.9f }, { 4.7f, 0.5f, 4.9f }, B);
            box({ -3.6f, -4.4f, 3.1f }, { 3.6f, -3.0f, 4.7f }, B);
            break;
        case 6:   // Gürtelbart
            box({ -3.2f, -6.0f, 3.0f }, { 3.2f, 0.5f, 4.9f }, B);
            box({ -2.4f, -10.0f, 3.2f }, { 2.4f, -6.0f, 4.7f }, B);
            box({ -1.4f, -12.0f, 3.4f }, { 1.4f, -10.0f, 4.5f }, B);
            box({ -2.6f, -9.0f, 3.0f }, { 2.6f, -8.3f, 4.9f }, T);
            break;
        case 9:   // Ringbart: drei Zöpfchen mit Goldringen
            beardBase();
            for (const f32 cx : { -1.9f, 0.f, 1.9f }) {
                box({ cx - 0.5f, -5.2f, 3.4f }, { cx + 0.5f, -1.6f, 4.5f }, B);
                box({ cx - 0.65f, -3.8f, 3.25f }, { cx + 0.65f, -3.2f, 4.65f }, T);
                box({ cx - 0.4f, -5.9f, 3.5f }, { cx + 0.4f, -5.2f, 4.4f }, T);
            }
            break;
        default: break;   // kurz gestutzt, Backenbart: nur gemalt
        }
        return;
    }
    if (lk.skin == 0) {
        switch (lk.hair) {
        case 2:   // Zopf
            tail(-0.75f, 0.75f, -2.5f, 5.6f, -5.5f, -4.3f, 4.6f);
            box({ -0.55f, -3.6f, -5.4f }, { 0.55f, -2.5f, -4.6f }, H);
            break;
        case 3:   // Dutt
            box({ -1.9f, 9.6f, -3.6f }, { 1.9f, 12.0f, -0.4f }, H);
            box({ -2.0f, 9.6f, -3.7f }, { 2.0f, 10.2f, -0.3f }, T);
            break;
        case 4:   // Irokese (vorn am höchsten)
            box({ -0.8f, 9.8f, -4.5f }, { 0.8f, 11.4f, -1.5f }, H);
            box({ -0.8f, 9.8f, -1.5f }, { 0.8f, 12.4f, 1.5f }, H);
            box({ -0.8f, 9.8f, 1.5f }, { 0.8f, 13.0f, 4.5f }, H);
            break;
        case 5:   // lange Haare
            box({ -4.55f, -3.5f, -4.8f }, { 4.55f, 9.8f, -3.0f }, H);
            for (const f32 sx : { -1.f, 1.f }) box({ sx * 3.9f, 0.5f, -4.5f }, { sx * 4.65f, 9.6f, -1.0f }, H);
            break;
        case 6: {   // Stachelkopf
            const glm::vec3 sp[6] = { { -2.6f, 2.1f, -2.6f }, { 2.6f, 1.9f, -2.4f }, { 0.f, 2.8f, 0.f },
                                      { -2.6f, 1.7f, 2.3f }, { 2.6f, 2.0f, 2.2f }, { 0.f, 2.2f, -3.2f } };
            for (const glm::vec3& q : sp) box({ q.x - 0.8f, 9.8f, q.z - 0.8f }, { q.x + 0.8f, 10.f + q.y, q.z + 0.8f }, H);
            break;
        }
        case 7:   // Wikingerzöpfe vor den Ohren
            for (const f32 sx : { -1.f, 1.f }) {
                const f32 cx = sx * 4.85f;
                tail(cx - 0.65f, cx + 0.65f, -4.5f, 5.5f, 0.9f, 2.2f, -1.2f);
                box({ cx - 0.85f, 2.0f, 0.7f }, { cx + 0.85f, 2.8f, 2.4f }, T);
            }
            break;
        case 8:   // Wuschelkopf
            box({ -4.8f, 6.0f, -4.8f }, { 4.8f, 11.2f, 3.4f }, H);
            box({ -4.5f, 8.2f, 3.6f }, { 4.5f, 10.6f, 4.85f }, H);
            break;
        case 9:   // Tolle
            box({ -3.4f, 9.7f, 0.0f }, { 3.4f, 11.4f, 5.0f }, H);
            box({ -2.8f, 11.4f, 1.5f }, { 2.8f, 12.4f, 5.4f }, H);
            break;
        default: break;   // 0 klassisch, 1 Haarkranz (nur gemalt)
        }
        switch (lk.beard) {
        case 3:   // Spitzbart
            box({ -1.0f, -1.6f, 3.5f }, { 1.0f, 0.4f, 4.6f }, B);
            box({ -0.6f, -2.6f, 3.7f }, { 0.6f, -1.6f, 4.4f }, B);
            break;
        case 4:   // langer Bart
            box({ -3.4f, -4.5f, 3.0f }, { 3.4f, 0.6f, 4.9f }, B);
            box({ -2.4f, -6.5f, 3.3f }, { 2.4f, -4.5f, 4.7f }, B);
            box({ -1.2f, -7.8f, 3.6f }, { 1.2f, -6.5f, 4.4f }, B);
            break;
        case 5:   // Zwirbelbart: Spitzen nach außen und oben
            for (const f32 sx : { -1.f, 1.f }) {
                box({ sx * 2.0f, 3.2f, 4.25f }, { sx * 3.9f, 3.9f, 4.75f }, B);
                box({ sx * 3.4f, 3.9f, 4.25f }, { sx * 4.2f, 5.0f, 4.7f }, B);
            }
            break;
        case 6:   // geflochtener Bart mit Ringen
            box({ -0.9f, -6.5f, 3.4f }, { 0.9f, 0.5f, 4.6f }, B);
            box({ -1.1f, -1.8f, 3.2f }, { 1.1f, -1.1f, 4.8f }, T);
            box({ -1.1f, -4.0f, 3.2f }, { 1.1f, -3.3f, 4.8f }, T);
            box({ -0.6f, -7.4f, 3.6f }, { 0.6f, -6.5f, 4.4f }, B);
            break;
        case 9:   // Zauberbart, gegabelt
            box({ -2.6f, -1.5f, 3.1f }, { 2.6f, 0.6f, 4.8f }, B);
            for (const f32 sx : { -1.f, 1.f }) {
                box({ sx * 0.3f, -6.0f, 3.2f }, { sx * 2.4f, -1.5f, 4.7f }, B);
                box({ sx * 0.7f, -7.8f, 3.4f }, { sx * 2.0f, -6.0f, 4.5f }, B);
            }
            break;
        default: break;   // Vollbart, ohne, Schnurrbart, Stoppeln, Backenbart: nur gemalt
        }
        return;
    }
    // Gnomin und Zwergin
    if (lk.skin == 3 && lk.hair == 5) {   // Zwergin: Zopfkranz rund um den Kopf mit Goldspangen
        box({ -4.6f, 9.0f, 4.0f }, { 4.6f, 10.4f, 4.8f }, H);
        box({ -4.6f, 9.0f, -4.8f }, { 4.6f, 10.4f, -4.0f }, H);
        for (const f32 sx : { -1.f, 1.f }) {
            box({ sx * 4.0f, 9.0f, -4.8f }, { sx * 4.8f, 10.4f, 4.8f }, H);
            box({ sx * 4.1f, 9.2f, 1.6f }, { sx * 4.95f, 10.2f, 2.6f }, T);
        }
        return;
    }
    switch (lk.hair) {
    case 0:   // zwei Zöpfe seitlich am Hinterkopf
        for (const f32 sx : { -1.f, 1.f })
            tail(sx * 4.25f - 0.8f + sx * 0.8f, sx * 4.25f + 0.8f + sx * 0.8f, -3.0f, 6.0f, -3.4f, -1.8f, 3.0f);
        break;
    case 1:   // Pferdeschwanz
        tail(-0.9f, 0.9f, -4.5f, 6.2f, -5.8f, -4.5f, 5.4f);
        box({ -0.6f, -5.6f, -5.6f }, { 0.6f, -4.5f, -4.8f }, H);
        break;
    case 2:   // lang und offen
        box({ -4.55f, -5.5f, -4.8f }, { 4.55f, 9.8f, -2.8f }, H);
        for (const f32 sx : { -1.f, 1.f }) box({ sx * 3.9f, -1.5f, -4.5f }, { sx * 4.7f, 9.5f, -0.8f }, H);
        break;
    case 3:   // Dutt
        box({ -2.0f, 9.6f, -3.8f }, { 2.0f, 12.4f, -0.6f }, H);
        box({ -2.1f, 9.6f, -3.9f }, { 2.1f, 10.2f, -0.5f }, T);
        break;
    case 4:   // zwei Dutts
        for (const f32 sx : { -1.f, 1.f }) {
            box({ sx * 1.4f, 9.4f, -1.8f }, { sx * 4.4f, 12.2f, 1.2f }, H);
            box({ sx * 1.3f, 9.4f, -1.9f }, { sx * 4.5f, 10.0f, 1.3f }, T);
        }
        break;
    case 5:   // Bob
        box({ -4.75f, 3.0f, -4.75f }, { 4.75f, 10.5f, 2.5f }, H);
        box({ -4.4f, 8.0f, 3.6f }, { 4.4f, 10.4f, 4.8f }, H);
        break;
    case 6:   // Seitenzopf über die Schulter nach vorn
        box({ 4.25f, 2.6f, 0.4f }, { 5.4f, 6.6f, 1.9f }, H);
        box({ 3.6f, 0.8f, 1.5f }, { 5.3f, 2.6f, 4.4f }, H);
        tail(3.0f, 4.3f, -5.0f, 0.8f, 3.1f, 4.4f, -1.6f);
        box({ 3.2f, -6.0f, 3.3f }, { 4.1f, -5.0f, 4.2f }, H);
        break;
    case 7:   // hoher Pferdeschwanz
        box({ -1.0f, 9.4f, -4.0f }, { 1.0f, 11.0f, -2.2f }, T);
        box({ -0.9f, 10.2f, -5.6f }, { 0.9f, 11.6f, -3.4f }, H);
        box({ -0.9f, 1.0f, -6.0f }, { 0.9f, 10.6f, -4.6f }, H);
        box({ -0.6f, 0.0f, -5.9f }, { 0.6f, 1.0f, -4.9f }, H);
        break;
    case 8:   // lange Zöpfe mit mehreren Bändern
        for (const f32 sx : { -1.f, 1.f }) {
            const f32 x0 = sx * 4.25f - 0.8f + sx * 0.8f, x1 = sx * 4.25f + 0.8f + sx * 0.8f;
            tail(x0, x1, -9.0f, 6.0f, -3.4f, -1.8f, 3.0f);
            box({ x0 - 0.2f, -2.0f, -3.6f }, { x1 + 0.2f, -1.2f, -1.6f }, T);
            box({ x0 - 0.2f, -7.0f, -3.6f }, { x1 + 0.2f, -6.2f, -1.6f }, T);
        }
        break;
    case 9:   // Lockenmähne
        box({ -5.2f, -1.5f, -5.3f }, { 5.2f, 11.0f, 2.0f }, H);
        box({ -4.6f, 8.2f, 3.6f }, { 4.6f, 11.0f, 4.9f }, H);
        break;
    default: break;
    }
}
} // namespace

bool BlockFigure::load(const std::string& skinFile, const Look& lookIn, bool reloadTexture) {
    Look look = lookIn;
    look.skin = std::clamp(look.skin, 0, looks::kRaces - 1);
    if (!reloadTexture && m_loaded && look == m_look && valid()) return true;
    if (reloadTexture) g_skins.erase(skinFile);
    SkinImage& g_skin = g_skins[skinFile];
    if (g_skin.rgba.empty())
        // heller Hintergrund des Tilesets (zwischen Fingern, an Rändern) mit Hautfarbe der Nachbarn füllen
        if (!loadImageFilled(skinFile, 244, 245, 237, 40, g_skin.rgba, g_skin.w, g_skin.h)) g_skin.rgba.clear();
    if (bgfx::isValid(m_tex)) { bgfx::destroy(m_tex); m_tex = BGFX_INVALID_HANDLE; }
    if (!g_skin.rgba.empty()) {
        std::vector<u8> img = g_skin.rgba;
        looks::paint(img, g_skin.w, g_skin.h, look);
        m_tex = createTextureRGBA(std::move(img), g_skin.w, g_skin.h, BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
    }
    for (auto& vb : m_vb) { if (bgfx::isValid(vb)) bgfx::destroy(vb); vb = BGFX_INVALID_HANDLE; }
    if (!bgfx::isValid(m_sampler)) m_sampler = bgfx::createUniform("s_skin", bgfx::UniformType::Sampler);
    for (int p = 0; p < Count; ++p) {
        std::vector<FigVertex> v;
        const PartDef& pd = kSkinParts[look.skin % 2][p];
        addBox(v, pd, 0.f);
        if (p == Head) addLookParts(v, pd, look);
        addGearParts(v, pd, p, look);
        m_quads[p] = (u32)(v.size() / 4);
        m_vb[p] = bgfx::createVertexBuffer(bgfx::copy(v.data(), (u32)(v.size() * sizeof(FigVertex))), FigVertex::layout);
    }
    if (!bgfx::isValid(m_ib)) {
        std::vector<u16> idx;
        for (u16 f = 0; f < 6 * 128; ++f) for (u16 k : { 0, 1, 2, 0, 2, 3 }) idx.push_back((u16)(f * 4 + k));
        m_ib = bgfx::createIndexBuffer(bgfx::copy(idx.data(), (u32)(idx.size() * sizeof(u16))));
    }
    m_look = look;
    m_loaded = true;
    // Zwerge: ein klein wenig größer und deutlich stämmiger
    m_scale = look.dwarf() ? glm::vec3(1.2f, 1.1f, 1.2f) : glm::vec3(1.f);
    return valid();
}

bool BlockFigure::loadCreature(const std::string& skinFile, bool female, int ears, bool glowEyes, f32 scale) {
    std::vector<u8> img; int w = 0, h = 0;
    if (!loadImageFilled(skinFile, 244, 245, 239, 40, img, w, h) || w != 1024 || h != 1024) return false;
    const int ox = female ? 512 : 0;
    if (glowEyes)   // gelb-orange Augen im Gesicht: Alpha 0 = leuchtet (Figuren-Shader ohne Licht)
        for (int y = 225; y < 290; ++y)
            for (int x = 195 + ox; x < 318 + ox; ++x) {
                u8* q = &img[((size_t)y * w + x) * 4];
                if (q[0] > 165 && q[1] > 105 && q[2] < 90 && q[0] > q[1] + 30) {
                    q[0] = 255; q[1] = (u8)std::min(255, q[1] + 60); q[2] = 70; q[3] = 0;
                }
            }
    if (bgfx::isValid(m_tex)) bgfx::destroy(m_tex);
    m_tex = createTextureRGBA(std::move(img), w, h, BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
    for (auto& vb : m_vb) { if (bgfx::isValid(vb)) bgfx::destroy(vb); vb = BGFX_INVALID_HANDLE; }
    if (!bgfx::isValid(m_sampler)) m_sampler = bgfx::createUniform("s_skin", bgfx::UniformType::Sampler);
    for (int p = 0; p < Count; ++p) {
        std::vector<FigVertex> v;
        const PartDef& pd = kSkinParts[female ? 1 : 0][p];
        addBox(v, pd, 0.f);
        if (p == Head && ears > 0) {
            // Ohren als 3D-Teile, bemalt mit dem gemalten Ohr von der Kopfseite
            const Rect er = { 80.f + (f32)ox, 212.f, 180.f + (f32)ox, 300.f };
            auto box = [&](glm::vec3 a, glm::vec3 b) {
                PartDef d = pd; d.mn = glm::min(a, b); d.mx = glm::max(a, b);
                for (Rect& r : d.face) r = er;
                addBox(v, d, 0.f);
            };
            for (const f32 sx : { -1.f, 1.f }) {
                if (ears == 1) {   // Goblin: groß, spitz, fast waagerecht nach außen und leicht nach oben
                    box({ sx * 4.2f, 3.2f, -0.6f }, { sx * 5.9f, 7.0f, 1.6f });
                    box({ sx * 5.9f, 3.9f, -0.4f }, { sx * 7.6f, 6.7f, 1.2f });
                    box({ sx * 7.6f, 4.7f, -0.2f }, { sx * 9.1f, 6.6f, 0.8f });
                    box({ sx * 9.1f, 5.5f, 0.0f }, { sx * 10.2f, 6.6f, 0.5f });
                } else {           // Monster: runde Ohren
                    box({ sx * 4.2f, 4.0f, -0.4f }, { sx * 5.5f, 7.2f, 1.6f });
                    box({ sx * 5.5f, 4.5f, -0.2f }, { sx * 6.3f, 6.7f, 1.2f });
                }
            }
        }
        m_quads[p] = (u32)(v.size() / 4);
        m_vb[p] = bgfx::createVertexBuffer(bgfx::copy(v.data(), (u32)(v.size() * sizeof(FigVertex))), FigVertex::layout);
    }
    if (!bgfx::isValid(m_ib)) {
        std::vector<u16> idx;
        for (u16 f = 0; f < 6 * 128; ++f) for (u16 k : { 0, 1, 2, 0, 2, 3 }) idx.push_back((u16)(f * 4 + k));
        m_ib = bgfx::createIndexBuffer(bgfx::copy(idx.data(), (u32)(idx.size() * sizeof(u16))));
    }
    m_look = Look{ -2 };
    m_loaded = true;
    m_scale = glm::vec3(scale);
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
    m_roll += ((m_rollOn ? 1.f : 0.f) - m_roll) * (1.f - std::exp(-dt * 8.f));
    m_torch += ((m_torchOn ? 1.f : 0.f) - m_torch) * (1.f - std::exp(-dt * 6.f));
}

glm::mat4 BlockFigure::partMatrix(int p) const {
    const f32 s = std::sin(m_phase), amp = std::min(m_amp, 1.f) * (0.75f + 0.25f * m_run);
    // kein Auf und Ab im Stand: schon Millimeter lassen die Kopfkante zwischen Pixelzeilen springen (Zittern);
    // lebendig bleibt die Figur durch langsames Umschauen und leicht schwingende Arme
    const f32 breathe = 0.f;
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
        return upper * T(pv + glm::vec3(0.f, breathe, 0.f)) * Ry(look) * Rx(-lean * 0.7f - 0.05f * m_run + 0.28f * m_roll);   // beim Öffnen auf die Hände schauen
    }
    case Body:
        return upper * T(pv + glm::vec3(0.f, breathe * 0.5f, 0.f));
    case ArmR: case ArmL: {
        const f32 sg = p == ArmR ? 1.f : -1.f;   // rechter Arm schwingt mit dem linken Bein
        f32 ax = sg * s * amp * 0.95f;
        f32 az = -sg * (0.05f + 0.03f * std::sin(m_time * 1.8f));   // leicht vom Körper ab
        // Sprung: Arme schwingen nach oben (Schwung holen)
        ax = ax * (1.f - m_air) + (-2.7f) * m_air;
        az = az * (1.f - m_air) - sg * 0.30f * m_air;
        // Schwimmen: Brustzüge
        ax = ax * (1.f - m_swim) + (-2.3f + 0.6f * std::sin(swimT)) * m_swim;
        az = az * (1.f - m_swim) - sg * (0.35f + 0.45f * std::sin(swimT)) * m_swim;
        // Abbauen / Setzen: rechter Arm schlägt nach vorn
        if (p == ArmR && m_swingT < 0.32f) ax += -1.9f * std::sin(3.14159f * m_swingT / 0.32f);
        // Fackel: der linke Arm hält sie vorn, leicht angehoben (beim Laufen nur ein wenig Wippen)
        if (p == ArmL && m_torch > 0.001f) {
            const f32 k = m_torch * (1.f - m_swim);
            ax = ax * (1.f - k) + (-0.95f + 0.06f * s * amp) * k;
            az = az * (1.f - k) + 0.10f * k;
        }
        // Kiste öffnen: Hände vorn zusammen, sie kreisen gegeneinander (wie einen Schneeball rollen)
        if (m_roll > 0.001f) {
            const f32 w = m_time * 7.5f + sg * 1.5708f;
            const f32 rx = -1.05f + 0.24f * std::sin(w), rz = sg * (0.34f + 0.10f * std::cos(w));
            ax = ax * (1.f - m_roll) + rx * m_roll;
            az = az * (1.f - m_roll) + rz * m_roll;
        }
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
        const glm::mat4 m = world * glm::scale(glm::mat4(1.f), m_scale) * partMatrix(p);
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

glm::vec3 BlockFigure::handPoint(const glm::mat4& world) const {
    const glm::vec4 h = world * glm::scale(glm::mat4(1.f), m_scale) * partMatrix(ArmL) * glm::vec4(0.f, -9.5f * kU, 0.f, 1.f);
    return glm::vec3(h);
}

void BlockFigure::draw(bgfx::ViewId view, bgfx::ProgramHandle prog, const glm::mat4& world) const {
    submit(view, prog, world, BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_WRITE_Z
                              | BGFX_STATE_DEPTH_TEST_LESS | BGFX_STATE_MSAA);
}

void BlockFigure::drawDepth(bgfx::ViewId view, bgfx::ProgramHandle prog, const glm::mat4& world) const {
    submit(view, prog, world, BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS);
}

} // namespace wg
