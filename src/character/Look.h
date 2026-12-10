#pragma once
#include "core/Types.h"

#include <glm/glm.hpp>
#include <array>
#include <vector>

// ─────────────────────────────────────────────────────────────
//  Look.h  –  Aussehen einer Blockfigur: Frisur, Haarfarbe,
//  Bart und Bartfarbe (je 10 Varianten, Bart nur bei Gnom und Zwerg).
//  Völker: 0 Gnom, 1 Gnomin (gnome_skins.jpg), 2 Zwerg, 3 Zwergin
//  (dwarf_skins.jpg) – je Tileset links der Mann, rechts die Frau.
//
//  Farben und Bart werden ins Haut-Tileset gemalt (Haare und Bart
//  umgefärbt, Schattierung bleibt), Frisuren und lange Bärte sind
//  zusätzliche Quader am Kopf (BlockFigure). Dafür legt paint()
//  kleine Farbfelder in die freie Fläche zwischen den beiden Hälften
//  des Tilesets (Haar, Bart, Haarband, Haut).
// ─────────────────────────────────────────────────────────────

namespace wg {

// Ausrüstungsplätze (wie in WoW)
enum GearSlot : int { GHead, GShoulders, GBack, GChest, GHands, GWaist, GLegs, GFeet, GMainHand, GOffHand, GearSlots };

struct Look {
    int skin = 0;       // 0 Gnom, 1 Gnomin, 2 Zwerg, 3 Zwergin (−1 = keine Figur)
    int hair = 0;       // Frisur 0–9 (Männer 0–10, 10 = Glatze)
    int hairCol = 0;    // Haarfarbe 0–9
    int beard = 0;      // Bart 0–9 (nur Gnom und Zwerg)
    int beardCol = 0;   // Bartfarbe 0–9
    int tone = 0;       // Hautfarbe 0–5 (0 = wie gemalt)
    std::array<u8, GearSlots> gear{};   // angelegte Ausrüstung (Gegenstands-Nr., 0 = leer)

    static Look defaults(int skin) {
        Look l;
        l.skin = skin;
        l.hairCol = l.beardCol = nativeColor(skin);   // wie gemalt
        return l;
    }
    // Haarfarbe im Tileset: Gnom eisblau, Gnomin rosa, Zwerge kastanienbraun
    static int nativeColor(int skin) { return skin >= 2 ? 4 : skin == 1 ? 1 : 0; }
    [[nodiscard]] bool female() const { return skin % 2 == 1; }
    [[nodiscard]] bool dwarf() const { return skin >= 2; }
    [[nodiscard]] bool hasBeard() const { return skin == 0 || skin == 2; }
    bool operator==(const Look& o) const {
        return skin == o.skin && hair == o.hair && hairCol == o.hairCol && beard == o.beard && beardCol == o.beardCol && tone == o.tone && gear == o.gear;
    }
    bool operator!=(const Look& o) const { return !(*this == o); }
};

namespace looks {

constexpr int kCount = 10;   // Varianten je Kategorie
constexpr int kRaces = 4;

const char* raceName(int skin);
const char* skinFile(int skin);   // Tileset im Theme (skins/…)
int hairCount(int skin);           // Frisuren (Männer 11: mit Glatze)
const char* hairName(int skin, int i);
const char* beardName(int skin, int i);
const char* colorName(int i);
glm::vec3 color(int i);      // 0..1
constexpr int kTones = 6;    // Hautfarben
glm::vec3 toneColor(int skin, int i);   // 0..1 (für die Farbfelder)
const char* toneName(int i);

// Farbfelder im Tileset (Pixel bei 1024 × 1024)
struct Patch { f32 x0, y0, x1, y1; };
constexpr Patch kHairPatch  { 478.f,   6.f, 538.f,  66.f };
constexpr Patch kBeardPatch { 478.f,  74.f, 538.f, 134.f };
constexpr Patch kTiePatch   { 478.f, 142.f, 538.f, 202.f };   // Haarband (golden; beim Gnom dunkles Leder)
constexpr Patch kSkinPatch  { 478.f, 210.f, 538.f, 270.f };
constexpr Patch kLeatherPatch { 478.f, 278.f, 538.f, 338.f };   // Ausrüstung: Leder
constexpr Patch kClothPatch   { 478.f, 346.f, 538.f, 406.f };   // Ausrüstung: Stoff (Umhang)
constexpr Patch kCopperPatch  { 478.f, 414.f, 538.f, 474.f };   // Ausrüstung: Kupfer
// freie Fläche unten zwischen den Beinen der beiden Figuren
constexpr Patch kLinenPatch   { 448.f, 712.f, 508.f, 772.f };   // Leinenhemd
constexpr Patch kPantsPatch   { 448.f, 784.f, 508.f, 844.f };   // Wanderhose
constexpr Patch kSolePatch    { 448.f, 856.f, 508.f, 916.f };   // Schuhsohle (dunkles Leder)

// Farbfelder der Ausrüstung: je Platz Grundfarbe (0), Besatz (1), Schmuck (2) – oben links im Tileset (frei)
inline Patch gearPatch(int slot, int k) {
    const int i = slot * 3 + k, cx = i % 5, cy = i / 5;
    const f32 x0 = 6.f + (f32)cx * 34.f, y0 = 4.f + (f32)cy * 34.f;
    return { x0, y0, x0 + 26.f, y0 + 26.f };
}

// Tileset (RGBA8, Hintergrund schon gefüllt) für dieses Aussehen bemalen
void paint(std::vector<u8>& rgba, int w, int h, const Look& look);

} // namespace looks
} // namespace wg
