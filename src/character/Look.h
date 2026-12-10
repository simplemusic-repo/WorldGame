#pragma once
#include "core/Types.h"

#include <glm/glm.hpp>
#include <vector>

// ─────────────────────────────────────────────────────────────
//  Look.h  –  Aussehen einer Blockfigur: Frisur, Haarfarbe,
//  Bart und Bartfarbe (je 10 Varianten, Bart nur beim Gnom).
//
//  Farben und Bart werden ins Haut-Tileset gemalt (Haare und Bart
//  umgefärbt, Schattierung bleibt), Frisuren und lange Bärte sind
//  zusätzliche Quader am Kopf (BlockFigure). Dafür legt paint()
//  kleine Farbfelder in die freie Fläche zwischen den beiden Hälften
//  des Tilesets (Haar, Bart, Haarband, Haut).
// ─────────────────────────────────────────────────────────────

namespace wg {

struct Look {
    int skin = 0;       // 0 Gnom, 1 Gnomin (−1 = keine Figur)
    int hair = 0;       // Frisur 0–9
    int hairCol = 0;    // Haarfarbe 0–9
    int beard = 0;      // Bart 0–9 (nur Gnom)
    int beardCol = 0;   // Bartfarbe 0–9

    static Look defaults(int skin) {
        Look l;
        l.skin = skin;
        l.hairCol = l.beardCol = skin == 1 ? 1 : 0;   // Gnom eisblau, Gnomin rosa (wie gemalt)
        return l;
    }
    bool operator==(const Look& o) const {
        return skin == o.skin && hair == o.hair && hairCol == o.hairCol && beard == o.beard && beardCol == o.beardCol;
    }
    bool operator!=(const Look& o) const { return !(*this == o); }
};

namespace looks {

constexpr int kCount = 10;   // Varianten je Kategorie

const char* hairName(int skin, int i);
const char* beardName(int i);
const char* colorName(int i);
glm::vec3 color(int i);      // 0..1

// Farbfelder im Tileset (Pixel bei 1024 × 1024)
struct Patch { f32 x0, y0, x1, y1; };
constexpr Patch kHairPatch  { 478.f,   6.f, 538.f,  66.f };
constexpr Patch kBeardPatch { 478.f,  74.f, 538.f, 134.f };
constexpr Patch kTiePatch   { 478.f, 142.f, 538.f, 202.f };   // Haarband (Gnomin golden, Gnom dunkles Leder)
constexpr Patch kSkinPatch  { 478.f, 210.f, 538.f, 270.f };

// Tileset (RGBA8, Hintergrund schon gefüllt) für dieses Aussehen bemalen
void paint(std::vector<u8>& rgba, int w, int h, const Look& look);

} // namespace looks
} // namespace wg
