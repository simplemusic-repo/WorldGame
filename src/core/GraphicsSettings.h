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
    int aa         = 2;   // Kantenglättung: 0 aus, 1 weich (FXAA), 2 weich + 2×, 3 weich + 4× (MSAA)
    int look       = 1;   // Farbstimmung (Kontrast, Glanz, Tiefenwirkung): 0 aus, 1 an
    int scale      = 0;   // Auflösung: 0 auto, 1 50 %, 2 67 %, 3 75 %, 4 85 %, 5 100 %
    int vsync      = 1;   // 0 aus, 1 an
    int theme      = 0;   // Theme (Index in Theme::names())
    int firstPerson = 0;  // Ansicht: 0 hinter der Figur, 1 Ich-Sicht (F3)
    int fog        = 0;   // Nebel: 0 aus, 1 leicht (4 km), 2 mittel (1,5 km), 3 dicht (600 m)
    int haze       = 1;   // Dunst und Unschärfe in der Ferne: 0 nah, 1 mittel, 2 weit, 3 sehr weit, 4 ganz weg
    [[nodiscard]] f32 hazeScale() const { static const f32 k[5] = { 0.6f, 1.f, 1.8f, 3.f, 0.f }; return k[haze < 0 ? 0 : haze > 4 ? 4 : haze]; }
    std::string themeName = "Standard";

    // eine Stufe übernehmen (setzt alle Einzelwerte)
    void applyPreset(int p);

    // Einzelwerte für die Programmteile
    [[nodiscard]] u16 shadowMapSize() const;            // 0 = keine Schatten
    [[nodiscard]] f32 grassDensity() const;              // 0 … 1
    [[nodiscard]] int grassRadius() const;               // Stücke je Richtung
    [[nodiscard]] f32 viewDistance() const;              // m
    [[nodiscard]] u32 resetFlags() const;                // bgfx: VSync (Bildschirm ohne MSAA)
    [[nodiscard]] u64 msaaTextureFlags() const;          // MSAA für das Szenenbild
    [[nodiscard]] bool fxaa() const { return aa >= 1; }
    // Anteil der Bildschirmauflösung, in der die Szene gerechnet wird
    [[nodiscard]] f32 renderScale(u32 w, u32 h) const;

    bool load();
    void save() const;

    static std::string path();
};

} // namespace wg
