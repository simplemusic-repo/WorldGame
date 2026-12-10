#pragma once
#include "core/Types.h"
#include "character/Look.h"

#include <glm/glm.hpp>
#include <string>

// ─────────────────────────────────────────────────────────────
//  CharWindow.h  –  Charakterfenster (Taste C) wie in WoW
//
//  Links Kopf, Schultern, Rücken, Brust, rechts Hände, Gürtel,
//  Beine, Füße, unten Waffe und Nebenhand; in der Mitte die Figur
//  (dreht sich langsam, gezeichnet in main.cpp in figureRect()).
//  Gegenstände wechselt man per Ziehen und Ablegen zwischen Tasche
//  und Plätzen (oder Rechtsklick). Stil wie das Spielmenü.
// ─────────────────────────────────────────────────────────────

namespace wg {

class UiRenderer;
class GameMenu;
class Font;

class CharWindow {
public:
    bool open = false;

    struct Layout {
        glm::vec4 panel, figure;
        glm::vec4 slot[GearSlots];
        f32 slotSz = 0.f;
    };
    [[nodiscard]] Layout layout(u32 sw, u32 sh) const;
    // Platz unter der Maus (−1 = keiner)
    [[nodiscard]] int slotAt(f32 mx, f32 my, u32 sw, u32 sh) const;

    void draw(UiRenderer& ui, GameMenu& menu, Font& font, u32 sw, u32 sh, const std::string& name,
              const std::string& sub, const Look& look, int hoverSlot, int badSlot, f32 time) const;

    // Symbol eines Ausrüstungsgegenstands (auch in der Tasche)
    static void drawGearIcon(UiRenderer& ui, f32 x, f32 y, f32 sz, u8 id);
};

} // namespace wg
