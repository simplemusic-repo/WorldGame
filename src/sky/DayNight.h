#pragma once
#include "core/Types.h"

#include <glm/glm.hpp>

// ─────────────────────────────────────────────────────────────
//  DayNight.h  –  Tageszeit: Sonne, Mond, Licht- und Himmelsfarben
//
//  Eine Stunde Spielzeit = ein ganzer Tag. Alle Farben gleiten weich
//  ineinander (Morgenrot, Mittag, Abendrot, Nacht). Nachts bleibt es
//  vorerst bewusst nicht ganz dunkel (Mondlicht + Grundhelligkeit).
// ─────────────────────────────────────────────────────────────

namespace wg {

class DayNight {
public:
    f32 dayLength = 3600.f;   // Sekunden pro Tag
    f32 time = 0.36f;         // 0 = Mitternacht, 0.25 = Sonnenaufgang, 0.5 = Mittag
    f64 latitude = 47.75;     // Breitengrad des Beobachters (Sonnenbahn, Sterne, Mond)

    void update(f32 dt);

    // Ergebnisse (nach update)
    glm::vec3 sunDir{ 0, 1, 0 }, moonDir{ 0, -1, 0 };   // zur Sonne / zum Mond (Einheitsvektoren)
    glm::vec3 lightDir{ 0, -1, 0 };                     // Richtung, in die das Licht fällt
    glm::vec3 lightColor{ 1.f };                        // Farbe × Stärke des direkten Lichts
    f32 ambient = 0.55f;                                // Grundhelligkeit
    glm::vec3 skyZenith{ 0.4f, 0.7f, 0.95f }, skyHorizon{ 0.62f, 0.83f, 0.96f };
    f32 sunVisible = 1.f, moonVisible = 0.f, stars = 0.f, sunset = 0.f;
    f32 shadowStrength = 0.6f;
    // Himmelskugel: Richtung zum Himmelsnordpol und Sternzeit (Drehwinkel des Himmels)
    glm::vec3 celestialPole{ 0, 0.74f, -0.67f };
    f32 siderealAngle = 0.f;   // rad

    [[nodiscard]] f32 hours() const { return time * 24.f; }
};

} // namespace wg
