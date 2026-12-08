#pragma once
#include "core/Types.h"

#include <string>

// ─────────────────────────────────────────────────────────────
//  GraphicsSettings.h  –  Grafikeinstellungen (wie in WoW):
//  ein Schieberegler mit 10 Stufen setzt alles auf einmal, danach
//  kann jede Einstellung einzeln angepasst werden („Eigene“).
//  Wird im Benutzerordner gespeichert und beim Start geladen.
// ─────────────────────────────────────────────────────────────

namespace wg {

struct GraphicsSettings {
    // Stufe 1 … 10, 0 = eigene Auswahl
    int preset     = 7;

    int shadows    = 2;   // 0 aus, 1 niedrig, 2 mittel, 3 hoch, 4 sehr hoch
    int grass      = 3;   // 0 aus, 1 licht, 2 mittel, 3 dicht, 4 sehr dicht
    int grassRange = 2;   // 0 nah, 1 mittel, 2 weit
    int terrain    = 2;   // Bodendetails: 0 niedrig, 1 mittel, 2 hoch
    int water      = 2;   // Wasser: 0 einfach, 1 mittel, 2 hoch
    int view       = 2;   // Sichtweite: 0 nah, 1 mittel, 2 weit, 3 sehr weit
    int clouds     = 1;   // 0 aus, 1 an
    int aa         = 1;   // Kantenglättung: 0 aus, 1 2×, 2 4×
    int vsync      = 1;   // 0 aus, 1 an

    // eine Stufe übernehmen (setzt alle Einzelwerte)
    void applyPreset(int p);

    // Einzelwerte für die Programmteile
    [[nodiscard]] u16 shadowMapSize() const;            // 0 = keine Schatten
    [[nodiscard]] f32 grassDensity() const;              // 0 … 1
    [[nodiscard]] int grassRadius() const;               // Stücke je Richtung
    [[nodiscard]] f32 viewDistance() const;              // m
    [[nodiscard]] u32 resetFlags() const;                // bgfx: VSync, Kantenglättung

    bool load();
    void save() const;

    static std::string path();
};

} // namespace wg
