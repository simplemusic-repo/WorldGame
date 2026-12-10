#pragma once
#include "core/Types.h"
#include "character/Look.h"

#include <glm/glm.hpp>

// ─────────────────────────────────────────────────────────────
//  Gear.h  –  Ausrüstung (wie in WoW): Gegenstände für die Plätze
//  Kopf, Schultern, Rücken, Brust, Hände, Gürtel, Beine, Füße,
//  Waffe und Nebenhand.
//
//  Ausrüstung liegt wie Blöcke in der Tasche (eigene Nummern ab
//  kFirstGear, nicht stapelbar) und wird im Charakterfenster (C)
//  per Ziehen und Ablegen angelegt. Angelegtes gehört zum Charakter
//  (Look::gear) und ist an der Figur zu sehen.
//  Später findet oder verdient man sie; jetzt gibt es Platzhalter.
// ─────────────────────────────────────────────────────────────

namespace wg {

constexpr u8 kFirstGear = 200;

enum GearId : u8 { GLeatherCap = kFirstGear, GTravelCloak, GCopperPauldrons, GLinenShirt, GWalkingPants, GLeatherShoes, GearEnd };

struct GearDef {
    u8 id;
    const char* name;
    GearSlot slot;
    glm::vec3 color;     // Farbe des Symbols
    const char* info;    // kurze Beschreibung (Tooltip)
};

inline constexpr GearDef kGear[] = {
    { GLeatherCap,      "Lederkappe",            GHead,      { 0.58f, 0.38f, 0.22f }, "Platzhalter – weiches Leder" },
    { GTravelCloak,     "Wanderumhang",          GBack,      { 0.26f, 0.48f, 0.30f }, "Platzhalter – grober Stoff" },
    { GCopperPauldrons, "Kupferschulterstücke",  GShoulders, { 0.85f, 0.50f, 0.26f }, "Platzhalter – gehämmertes Kupfer" },
    { GLinenShirt,      "Leinenhemd",            GChest,     { 0.86f, 0.80f, 0.66f }, "Einstiegskleidung – grobes Leinen" },
    { GWalkingPants,    "Wanderhose",            GLegs,      { 0.40f, 0.45f, 0.30f }, "Einstiegskleidung – fester Stoff" },
    { GLeatherShoes,    "Lederschuhe",           GFeet,      { 0.48f, 0.30f, 0.17f }, "Einstiegskleidung – weiches Leder" },
};

inline bool isGear(u8 id) { return id >= kFirstGear && id < GearEnd; }
inline const GearDef* gearDef(u8 id) { return isGear(id) ? &kGear[id - kFirstGear] : nullptr; }

inline const char* gearSlotName(int s) {
    static const char* n[GearSlots] = { "Kopf", "Schultern", "Rücken", "Brust", "Hände",
                                        "Gürtel", "Beine", "Füße", "Waffe", "Nebenhand" };
    return n[s < 0 ? 0 : s >= GearSlots ? GearSlots - 1 : s];
}

} // namespace wg
