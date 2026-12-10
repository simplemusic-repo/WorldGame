#pragma once
#include "core/Types.h"
#include "character/Look.h"

#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────
//  Characters.h  –  Charaktere des Kontos (wie in WoW, bis zu 7)
//
//  Gespeichert im Benutzerordner (charaktere.txt), eine Zeile je Figur:
//    Name|Haut|Stufe|Breite|Länge|Blickrichtung|hatOrt|Frisur|Haarfarbe|Bart|Bartfarbe|Ausrüstung (hex)
//  Später liegt die Liste auf dem Server; das Format bleibt einfach.
// ─────────────────────────────────────────────────────────────

namespace wg {

struct CharInfo {
    std::string name;
    int  skin = 0;          // Volk: 0 Gnom, 1 Gnomin, 2 Zwerg, 3 Zwergin
    int  level = 1;
    f64  lat = 0.0, lon = 0.0;
    f32  heading = 0.f;
    bool hasPos = false;    // noch nie in der Welt: Startort
    int  hair = 0, hairCol = 0, beard = 0, beardCol = 0, tone = 0;   // Aussehen (Look)
    u32  money = 5000;   // Geld in Kupfer (100 Kupfer = 1 Silber, 100 Silber = 1 Gold); neu: 50 Silber zum Ausprobieren
    std::array<u8, GearSlots> gear{};                      // angelegte Ausrüstung

    [[nodiscard]] Look look() const { Look l{ skin, hair, hairCol, beard, beardCol, tone }; l.gear = gear; return l; }
    void setLook(const Look& l) { skin = l.skin; hair = l.hair; hairCol = l.hairCol; beard = l.beard; beardCol = l.beardCol; tone = l.tone; gear = l.gear; }
};

class Characters {
public:
    static constexpr int kMax = 7;

    void load();
    void save() const;

    std::vector<CharInfo> list;
    int selected = 0;        // zuletzt gewählter Charakter

    [[nodiscard]] bool full() const { return (int)list.size() >= kMax; }
    [[nodiscard]] CharInfo* current() { return list.empty() ? nullptr : &list[(size_t)std::min(selected, (int)list.size() - 1)]; }
    bool add(const std::string& name, const Look& look);
    void remove(int i);
    // gültiger Name: 2–16 Zeichen, nicht doppelt
    [[nodiscard]] bool nameOk(const std::string& name) const;
};

} // namespace wg
