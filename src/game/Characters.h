#pragma once
#include "core/Types.h"

#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────
//  Characters.h  –  Charaktere des Kontos (wie in WoW, bis zu 7)
//
//  Gespeichert im Benutzerordner (charaktere.txt), eine Zeile je Figur:
//    Name|Haut|Stufe|Breite|Länge|Blickrichtung|hatOrt
//  Später liegt die Liste auf dem Server; das Format bleibt einfach.
// ─────────────────────────────────────────────────────────────

namespace wg {

struct CharInfo {
    std::string name;
    int  skin = 0;          // 0 Gnom, 1 Gnomin (Hälften des Skin-Tilesets)
    int  level = 1;
    f64  lat = 0.0, lon = 0.0;
    f32  heading = 0.f;
    bool hasPos = false;    // noch nie in der Welt: Startort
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
    bool add(const std::string& name, int skin);
    void remove(int i);
    // gültiger Name: 2–16 Zeichen, nicht doppelt
    [[nodiscard]] bool nameOk(const std::string& name) const;
};

} // namespace wg
