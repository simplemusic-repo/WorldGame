#pragma once
#include "core/Types.h"
#include "character/Look.h"

#include <glm/glm.hpp>
#include <algorithm>

// ─────────────────────────────────────────────────────────────
//  Gear.h  –  Ausrüstung (wie in WoW): Gegenstände für die Plätze
//  Kopf, Schultern, Rücken, Brust, Hände, Gürtel, Beine, Füße,
//  Waffe und Nebenhand.
//
//  Jedes Stück hat eine Form (Stil, je Platz verschieden), ein
//  Material und drei Farben (Grundfarbe, Besatz, Schmuck). Die Figur
//  malt daraus ihre Farbfelder und setzt die passenden Quader auf.
//  Sets: mehrere Stücke gehören zusammen (später mit Setboni).
//  Seltenheit wie in WoW: 1 gewöhnlich (weiß), 2 ungewöhnlich (grün),
//  3 selten (blau), 4 episch (lila).
//
//  Gegenstände liegen in der Tasche (eigene Nummern ab kFirstGear,
//  nicht stapelbar); man findet sie in Kisten in der ganzen Welt.
// ─────────────────────────────────────────────────────────────

namespace wg {

constexpr u8 kFirstGear = 200;

// Material der Farbfelder (bestimmt das Muster)
enum GMat : u8 { MCloth, MLinen, MLeather, MMetal, MBrass, MFur, MSilk, MCrystal, MStriped, MGem };

// Formen je Platz
enum GearStyle : u8 {
    // Kopf
    HCap, HBeanie, HHood, HWizard, HHelmet, HCirclet, HBandana, HGoggles, HStraw,
    // Schultern
    SPlate, SLeather, SFur, SCrystal,
    // Rücken
    BCloak, BLongCloak, BPack,
    // Brust
    CShirt, CVest, CTunic, CRobe, CPlate, CCoat,
    // Hände
    GGloves, GGauntlets,
    // Gürtel
    WBelt, WSash, WToolBelt,
    // Beine
    LPants, LGreaves,
    // Füße
    FShoes, FBoots, FSabatons, FCurly,
};

// Sets (0 = kein Set)
enum GearSet : u8 { SetNone, SetTinker, SetRanger, SetStar, SetIron, SetTide, SetCrystal, SetCount };

inline const char* gearSetName(int s) {
    static const char* n[SetCount] = { "", "Tüftlerzunft", "Waldläufer", "Sternenweber", "Eisenwacht", "Gezeitenwanderer", "Kristallhüter" };
    return n[s < 0 || s >= SetCount ? 0 : s];
}

enum GearId : u8 {
    // Einstieg und Platzhalter (Nummern bleiben, sie stehen in Spielständen)
    GLeatherCap = kFirstGear, GTravelCloak, GCopperPauldrons, GLinenShirt, GWalkingPants, GLeatherShoes,
    // Tüftlerzunft
    GTinkGoggles, GTinkVest, GTinkGloves, GTinkBelt, GTinkBoots, GTinkPack,
    // Waldläufer
    GRangHood, GRangCloak, GRangTunic, GRangGloves, GRangBoots,
    // Sternenweber
    GStarHat, GStarRobe, GStarSash, GStarShoes, GStarCloak,
    // Eisenwacht
    GIronHelm, GIronShoulders, GIronPlate, GIronGauntlets, GIronGreaves, GIronSabatons,
    // Gezeitenwanderer
    GTideBandana, GTideCoat, GTideSash, GTidePants, GTideBoots,
    // Kristallhüter
    GCrysCirclet, GCrysShoulders, GCrysRobe, GCrysGloves, GCrysBoots,
    // Einzelstücke
    GWoolBeanie, GStrawHat, GFurMantle, GBearCloak, GLeatherGloves, GLeatherBelt, GRedSash, GMountainBoots, GSilkShirt,
    GearEnd
};

struct GearDef {
    u8 id;
    const char* name;
    GearSlot slot;
    u8 style;
    u8 mat;              // Material der Grundfarbe
    u8 trimMat;          // Material des Besatzes
    glm::vec3 color;     // Grundfarbe (auch Symbol)
    glm::vec3 trim;      // Besatz (Säume, Ränder, Riemen)
    glm::vec3 accent;    // Schmuck (Knöpfe, Schnallen, Steine)
    u8 set;
    u8 quality;          // 1 … 4
    const char* info;    // kurze Beschreibung (Tooltip)
};

#define RGB(r, g, b) glm::vec3((r) / 255.f, (g) / 255.f, (b) / 255.f)
inline const glm::vec3 kBrass = glm::vec3(214.f / 255.f, 162.f / 255.f, 72.f / 255.f);
inline const glm::vec3 kCopper = glm::vec3(206.f / 255.f, 118.f / 255.f, 62.f / 255.f);
inline const glm::vec3 kGold = glm::vec3(238.f / 255.f, 194.f / 255.f, 74.f / 255.f);
inline const glm::vec3 kSilver = glm::vec3(206.f / 255.f, 212.f / 255.f, 222.f / 255.f);
inline const glm::vec3 kIron = glm::vec3(132.f / 255.f, 138.f / 255.f, 148.f / 255.f);
inline const glm::vec3 kDarkLeather = glm::vec3(86.f / 255.f, 56.f / 255.f, 34.f / 255.f);

inline const GearDef kGear[] = {
    { GLeatherCap,      "Lederkappe",           GHead,      HCap,      MLeather, MBrass,   RGB(150, 98, 58),   RGB(120, 76, 44),  kCopper,          SetNone, 1, "weiches Leder" },
    { GTravelCloak,     "Wanderumhang",         GBack,      BCloak,    MCloth,   MCloth,   RGB(66, 120, 76),   RGB(52, 96, 60),   kCopper,          SetNone, 1, "grober Stoff" },
    { GCopperPauldrons, "Kupferschulterstücke", GShoulders, SPlate,    MMetal,   MLeather, kCopper,            kDarkLeather,      kBrass,           SetNone, 2, "gehämmertes Kupfer" },
    { GLinenShirt,      "Leinenhemd",           GChest,     CShirt,    MLinen,   MLinen,   RGB(220, 206, 174), RGB(190, 174, 140), RGB(150, 110, 70), SetNone, 1, "grobes Leinen" },
    { GWalkingPants,    "Wanderhose",           GLegs,      LPants,    MCloth,   MCloth,   RGB(100, 114, 74),  RGB(80, 92, 58),   kBrass,           SetNone, 1, "fester Stoff" },
    { GLeatherShoes,    "Lederschuhe",          GFeet,      FShoes,    MLeather, MLeather, RGB(124, 80, 46),   RGB(58, 38, 24),   kBrass,           SetNone, 1, "weiches Leder" },

    // Tüftlerzunft: Leder, Messing und Zahnräder
    { GTinkGoggles, "Tüftlerbrille",         GHead,   HGoggles,  MLeather, MBrass,   RGB(122, 78, 44),  kBrass,            RGB(120, 220, 230), SetTinker, 2, "Messingbrille mit Lederkappe" },
    { GTinkVest,    "Tüftlerweste",          GChest,  CVest,     MLeather, MBrass,   RGB(138, 86, 48),  kBrass,            kCopper,            SetTinker, 2, "Weste mit vielen Taschen" },
    { GTinkGloves,  "Tüftlerhandschuhe",     GHands,  GGloves,   MLeather, MBrass,   RGB(110, 70, 40),  kBrass,            kCopper,            SetTinker, 2, "ölfleckig, aber griffig" },
    { GTinkBelt,    "Zahnradgürtel",         GWaist,  WToolBelt, MLeather, MLeather, RGB(92, 58, 32),   RGB(140, 92, 52),  kBrass,             SetTinker, 2, "Schnalle aus einem Zahnrad" },
    { GTinkBoots,   "Tüftlerstiefel",        GFeet,   FBoots,    MLeather, MBrass,   RGB(104, 66, 38),  kBrass,            kCopper,            SetTinker, 2, "Messingschnallen" },
    { GTinkPack,    "Werkzeugtornister",     GBack,   BPack,     MLeather, MBrass,   RGB(126, 82, 46),  kBrass,            RGB(120, 220, 230), SetTinker, 3, "klappert bei jedem Schritt" },

    // Waldläufer: Grün und Braun, weiches Leder
    { GRangHood,   "Waldläuferkapuze",       GHead,   HHood,      MCloth,   MLeather, RGB(58, 112, 64),  RGB(96, 66, 40),   RGB(206, 176, 92), SetRanger, 2, "tief ins Gesicht gezogen" },
    { GRangCloak,  "Waldläufermantel",       GBack,   BLongCloak, MCloth,   MLeather, RGB(52, 100, 58),  RGB(96, 66, 40),   RGB(206, 176, 92), SetRanger, 3, "Blattmuster am Saum" },
    { GRangTunic,  "Waldläuferwams",         GChest,  CTunic,     MLeather, MCloth,   RGB(112, 84, 50),  RGB(62, 118, 68),  RGB(206, 176, 92), SetRanger, 2, "leise wie das Laub" },
    { GRangGloves, "Waldläuferhandschuhe",   GHands,  GGloves,    MLeather, MCloth,   RGB(96, 70, 44),   RGB(62, 118, 68),  RGB(206, 176, 92), SetRanger, 2, "ohne Fingerkuppen" },
    { GRangBoots,  "Waldläuferstiefel",      GFeet,   FBoots,     MLeather, MCloth,   RGB(88, 62, 38),   RGB(62, 118, 68),  RGB(206, 176, 92), SetRanger, 2, "federnd auf Moos" },

    // Sternenweber: Nachtblau mit goldenen Sternen
    { GStarHat,   "Sternenhut",              GHead,   HWizard,    MSilk,    MSilk,    RGB(40, 52, 120),  kGold,             RGB(255, 236, 140), SetStar, 3, "spitz und voller Sterne" },
    { GStarRobe,  "Sternenrobe",             GChest,  CRobe,      MSilk,    MSilk,    RGB(44, 56, 128),  kGold,             RGB(255, 236, 140), SetStar, 3, "fällt bis zu den Knöcheln" },
    { GStarSash,  "Sternenschärpe",          GWaist,  WSash,      MSilk,    MSilk,    kGold,             RGB(44, 56, 128),  RGB(255, 236, 140), SetStar, 3, "mit goldener Quaste" },
    { GStarShoes, "Sternenschnabelschuhe",   GFeet,   FCurly,     MSilk,    MSilk,    RGB(70, 56, 140),  kGold,             RGB(255, 236, 140), SetStar, 3, "die Spitzen rollen sich ein" },
    { GStarCloak, "Sternenumhang",           GBack,   BLongCloak, MSilk,    MSilk,    RGB(30, 36, 92),   kGold,             RGB(255, 236, 140), SetStar, 4, "glitzert wie der Nachthimmel" },

    // Eisenwacht: schwere Platte
    { GIronHelm,      "Eisenwachthelm",          GHead,      HHelmet,   MMetal, MMetal,   kIron,            RGB(90, 94, 104),  RGB(178, 48, 44), SetIron, 3, "mit rotem Kamm" },
    { GIronShoulders, "Eisenwachtschultern",     GShoulders, SPlate,    MMetal, MLeather, kIron,            kDarkLeather,      RGB(178, 48, 44), SetIron, 3, "breit und schwer" },
    { GIronPlate,     "Eisenwachtbrustplatte",   GChest,     CPlate,    MMetal, MMetal,   kIron,            RGB(90, 94, 104),  RGB(178, 48, 44), SetIron, 3, "Wappen der Wacht" },
    { GIronGauntlets, "Eisenwachtpanzerhandschuhe", GHands,  GGauntlets, MMetal, MLeather, kIron,           kDarkLeather,      RGB(178, 48, 44), SetIron, 3, "klirren beim Zugreifen" },
    { GIronGreaves,   "Eisenwachtbeinschienen",  GLegs,      LGreaves,  MMetal, MCloth,   kIron,            RGB(74, 62, 58),   RGB(178, 48, 44), SetIron, 3, "über fester Hose" },
    { GIronSabatons,  "Eisenwachtstiefel",       GFeet,      FSabatons, MMetal, MLeather, kIron,            kDarkLeather,      RGB(178, 48, 44), SetIron, 3, "Stahlkappen" },

    // Gezeitenwanderer: Meer, Segeltuch und Muscheln
    { GTideBandana, "Gezeitentuch",          GHead,   HBandana, MCloth,   MCloth,   RGB(42, 150, 156), RGB(232, 226, 210), RGB(240, 200, 170), SetTide, 2, "riecht nach Salz" },
    { GTideCoat,    "Gezeitenmantel",        GChest,  CCoat,    MCloth,   MBrass,   RGB(30, 92, 120),  kBrass,             RGB(240, 200, 170), SetTide, 3, "Messingknöpfe in Muschelform" },
    { GTideSash,    "Gezeitenschärpe",       GWaist,  WSash,    MCloth,   MCloth,   RGB(196, 64, 56),  RGB(232, 226, 210), RGB(240, 200, 170), SetTide, 2, "knallrot wie ein Leuchtfeuer" },
    { GTidePants,   "Gezeitenhose",          GLegs,   LPants,   MStriped, MCloth,   RGB(232, 226, 210), RGB(42, 110, 150), kBrass,            SetTide, 2, "gestreiftes Segeltuch" },
    { GTideBoots,   "Gezeitenstiefel",       GFeet,   FBoots,   MLeather, MBrass,   RGB(60, 52, 48),   kBrass,             RGB(42, 150, 156), SetTide, 2, "wasserdicht (fast)" },

    // Kristallhüter: Violett und leuchtendes Türkis
    { GCrysCirclet,   "Kristallreif",          GHead,      HCirclet, MMetal,   MMetal,   kSilver,           RGB(150, 160, 186), RGB(120, 236, 255), SetCrystal, 4, "ein Stein, der von innen leuchtet" },
    { GCrysShoulders, "Kristallschultern",     GShoulders, SCrystal, MMetal,   MMetal,   RGB(84, 66, 130),  kSilver,           RGB(120, 236, 255), SetCrystal, 4, "Kristalle wachsen heraus" },
    { GCrysRobe,      "Kristallrobe",          GChest,     CRobe,    MSilk,    MSilk,    RGB(78, 52, 128),  RGB(120, 236, 255), kSilver,           SetCrystal, 4, "Säume wie Eis" },
    { GCrysGloves,    "Kristallhandschuhe",    GHands,     GGloves,  MSilk,    MMetal,   RGB(78, 52, 128),  kSilver,           RGB(120, 236, 255), SetCrystal, 4, "kühl auf der Haut" },
    { GCrysBoots,     "Kristallstiefel",       GFeet,      FBoots,   MSilk,    MMetal,   RGB(70, 48, 116),  kSilver,           RGB(120, 236, 255), SetCrystal, 4, "hinterlassen Raureif" },

    // Einzelstücke
    { GWoolBeanie,    "Wollmütze",             GHead,      HBeanie,    MCloth,   MCloth,   RGB(196, 60, 52),  RGB(236, 226, 210), RGB(236, 226, 210), SetNone, 1, "mit Bommel" },
    { GStrawHat,      "Strohhut",              GHead,      HStraw,     MStriped, MCloth,   RGB(226, 196, 112), RGB(176, 52, 48), RGB(176, 52, 48),   SetNone, 1, "für lange Sommertage" },
    { GFurMantle,     "Pelzschultern",         GShoulders, SFur,       MFur,     MLeather, RGB(176, 150, 118), kDarkLeather,      kBrass,            SetNone, 2, "warm und zottelig" },
    { GBearCloak,     "Bärenfellumhang",       GBack,      BCloak,     MFur,     MLeather, RGB(110, 76, 50),  kDarkLeather,      RGB(236, 226, 210), SetNone, 2, "mit Krallenspangen" },
    { GLeatherGloves, "Lederhandschuhe",       GHands,     GGloves,    MLeather, MLeather, RGB(132, 86, 50),  RGB(92, 58, 32),   kBrass,            SetNone, 1, "robust genäht" },
    { GLeatherBelt,   "Ledergürtel",           GWaist,     WBelt,      MLeather, MLeather, RGB(96, 62, 36),   RGB(72, 46, 26),   kBrass,            SetNone, 1, "Messingschnalle" },
    { GRedSash,       "Rote Schärpe",          GWaist,     WSash,      MSilk,    MSilk,    RGB(176, 40, 52),  RGB(236, 200, 90), kGold,             SetNone, 2, "aus feiner Seide" },
    { GMountainBoots, "Bergstiefel",           GFeet,      FBoots,     MLeather, MFur,     RGB(98, 70, 46),   RGB(220, 206, 184), kIron,            SetNone, 2, "pelzgefüttert" },
    { GSilkShirt,     "Seidenhemd",            GChest,     CTunic,     MSilk,    MSilk,    RGB(126, 60, 150), RGB(236, 200, 90), kGold,             SetNone, 2, "glänzt im Licht" },
};
#undef RGB

static_assert(sizeof(kGear) / sizeof(kGear[0]) == GearEnd - kFirstGear, "kGear: ein Eintrag je GearId");

inline bool isGear(u8 id) { return id >= kFirstGear && id < GearEnd; }
inline const GearDef* gearDef(u8 id) { return isGear(id) ? &kGear[id - kFirstGear] : nullptr; }

inline const char* gearSlotName(int s) {
    static const char* n[GearSlots] = { "Kopf", "Schultern", "Rücken", "Brust", "Hände",
                                        "Gürtel", "Beine", "Füße", "Waffe", "Nebenhand" };
    return n[s < 0 ? 0 : s >= GearSlots ? GearSlots - 1 : s];
}
inline const char* qualityName(int q) {
    static const char* n[5] = { "", "Gewöhnlich", "Ungewöhnlich", "Selten", "Episch" };
    return n[q < 0 ? 0 : q > 4 ? 4 : q];
}
inline glm::vec3 qualityColor(int q) {   // wie in WoW
    switch (q) {
    case 2: return { 0.35f, 0.92f, 0.35f };
    case 3: return { 0.30f, 0.62f, 1.00f };
    case 4: return { 0.74f, 0.44f, 1.00f };
    default: return { 0.94f, 0.94f, 0.94f };
    }
}
// Preise in Kupfer (100 Kupfer = 1 Silber, 100 Silber = 1 Gold): Verkauf an Händler nach Seltenheit und Platz,
// Kaufen kostet das Vierfache
inline u32 gearSellPrice(const GearDef& d) {
    static const u32 kBase[5] = { 0, 35, 240, 1500, 9000 };   // gewöhnlich 35 Kupfer … episch 90 Silber
    u32 slotK = 100;
    switch (d.slot) {
    case GChest: case GLegs: slotK = 130; break;
    case GHead: case GShoulders: case GBack: slotK = 110; break;
    case GWaist: case GHands: slotK = 80; break;
    default: break;
    }
    u32 p = kBase[d.quality < 0 ? 0 : d.quality > 4 ? 4 : d.quality] * slotK / 100;
    if (d.set) p = p * 125 / 100;   // Setteile sind etwas mehr wert
    return std::max<u32>(p, 1);
}
inline u32 gearBuyPrice(const GearDef& d) { return gearSellPrice(d) * 4; }

// verdeckt die Kopfbedeckung die Frisur?
inline bool gearHidesHair(u8 headId) {
    const GearDef* d = gearDef(headId);
    return d && d->style != HCirclet && d->style != HGoggles;
}

} // namespace wg
