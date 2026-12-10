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
    f32 time = 0.45f;         // ORTSZEIT des Spielers: 0 = Mitternacht, 0.5 = Mittag (Startwert = Ortszeit beim Start)
    f64 latitude = 47.75;     // Breitengrad des Beobachters (Sonnenbahn, Sterne, Mond)
    f64 longitude = 9.6;      // Längengrad: die Ortszeit folgt der Weltzeit (Philippinen ≈ 8 h vor Deutschland)
    bool placed = false;      // Spieler steht in der Welt (erst dann Ortszeit → Weltzeit festlegen)
    f64 dayOfYear = -1.0;     // Jahrestag (Jahreszeit: Tageslänge, Sonnenhöhe); < 0 = heutiges Datum
    bool realTime = true;     // echte Uhrzeit: Weltzeit von der Systemuhr (Nacht in Berlin = Nacht im Spiel)
    // Uhrzeit am Ort (Zonenzeit ≈ Längengrad / 15 h, ganze Stunden): Stunden 0…24
    [[nodiscard]] f64 clockHours() const;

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
    [[nodiscard]] f64 utcDays() const { return m_utc; }

private:
    f64  m_utc = 0.0;      // Weltzeit in Tagen seit Spielstart (Mitternacht am Nullmeridian = ganze Zahl)
    bool m_init = false;
};

} // namespace wg
