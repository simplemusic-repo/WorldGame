#pragma once
#include "core/Types.h"

#include <string>

// ─────────────────────────────────────────────────────────────
//  Inventory.h  –  Leiste unten (9 Felder) und Tasche (16 Felder)
//
//  Man beginnt mit leeren Händen. Abgebaute Blöcke kommen in die
//  Leiste bzw. Tasche (Stapel bis 64), Setzen verbraucht sie.
//  Gespeichert in tasche.bin (Benutzerordner).
// ─────────────────────────────────────────────────────────────

namespace wg {

struct ItemStack {
    u8 id = 0;       // Blockart oder Ausrüstung (ab kFirstGear, siehe Gear.h; 0 = leer)
    u8 count = 0;
    [[nodiscard]] bool empty() const { return id == 0 || count == 0; }
};

class Inventory {
public:
    static constexpr int kHotbar = 9, kBag = 16, kSlots = kHotbar + kBag, kMaxStack = 64;

    ItemStack slot[kSlots];   // 0 … 8 Leiste, 9 … 24 Tasche
    ItemStack held;           // gerade mit der Maus gehalten (Tasche offen)
    int selected = 0;         // gewähltes Feld der Leiste

    // einen Block aufnehmen: erst passende Stapel (Leiste, dann Tasche), dann freie Felder
    bool add(u8 id, int n = 1);
    // vom gewählten Feld der Leiste einen Block nehmen (0 = nichts da)
    u8 takeSelected();
    [[nodiscard]] u8 selectedId() const { return slot[selected].empty() ? 0 : slot[selected].id; }

    // Klick auf ein Feld (Tasche offen): aufnehmen, ablegen, zusammenlegen, tauschen;
    // quick = Umschalt: direkt zwischen Leiste und Tasche verschieben
    void click(int i, bool quick);
    void returnHeld();   // beim Schließen: Gehaltenes zurücklegen
    [[nodiscard]] bool has(u8 id) const { for (const auto& s : slot) if (!s.empty() && s.id == id) return true; return held.id == id && !held.empty(); }

    void load();
    void save() const;
    mutable bool dirty = false;
};

} // namespace wg
