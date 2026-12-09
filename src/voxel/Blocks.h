#pragma once
#include "core/Types.h"

// ─────────────────────────────────────────────────────────────
//  Blocks.h  –  Blockarten der Blockwelt (1 Block = 1 m)
//
//  Jede Blockart hat je eine Texturebene oben, seitlich und unten
//  (Ebenen der Block-Texturliste, siehe kBlockLayerFiles) und ein
//  paar Eigenschaften (fest, Wasser, Laub, Grasrand an der Seite …).
//  Alle Texturen stammen aus den Tilesets des Spiels.
// ─────────────────────────────────────────────────────────────

namespace wg {

enum Block : u8 {
    BAir = 0, BGrass, BForest, BDirt, BStone, BSand, BSnow, BGravel, BScree, BCobble,
    BLogOak, BLogBirch, BLogSpruce, BLogMoss,
    BLeafOak, BLeafBirch, BLeafSpruce, BLeafAutumn, BLeafJungle,
    BDryEarth, BIce, BPath, BWater, BCount
};

// Texturebenen (Reihenfolge = Dateien in kBlockLayerFiles)
enum Layer : u8 {
    LGrass = 0, LForest, LDirt, LStone, LSand, LSnow, LGravel, LScree, LSlabs,
    LBarkBrown, LBarkLight, LBarkGrey, LBarkMoss, LCracked, LWater, LLeaves, LCount
};
inline constexpr const char* kBlockLayerFiles[LCount] = {
    "grass.jpg", "forest_floor.jpg", "mountain.jpg", "rock.jpg", "sand.jpg", "snow.jpg", "gravel.jpg",
    "scree.jpg", "slabs.jpg", "bark_brown.jpg", "bark_light.jpg", "bark_grey.jpg", "bark_moss.jpg",
    "cracked.jpg", "water.jpg", "leaves.jpg"   // leaves.jpg ist freiwillig (fehlt sie: Gras)
};

// Eigenschaften für den Shader (Bits im Ecken-Format)
enum BlockFlag : u8 {
    FGrassSide = 1,   // Seite: Erde mit Grasrand oben
    FLeaf      = 2,   // Laub: gefleckt, Lücken zwischen den Blattbüscheln
    FLogTop    = 4,   // Stamm-Stirnseite: Jahresringe
    FTint      = 8,   // Farbe aus dem Biom (Gras, Laub)
    FPath      = 16,  // Trampelpfad-Karte anwenden
    FIce       = 32,
};

struct BlockInfo {
    u8 top, side, bottom;
    u8 flags;       // BlockFlag für die Oberseite
    u8 sideFlags;   // BlockFlag für die Seiten
    bool solid;     // fest (Kollision, verdeckt Nachbarflächen)
    const char* name;
};

inline constexpr BlockInfo kBlocks[BCount] = {
    /* Air    */ { 0, 0, 0, 0, 0, false, "Luft" },
    /* Grass  */ { LGrass, LDirt, LDirt, FTint | FPath, FGrassSide | FTint, true, "Gras" },
    /* Forest */ { LForest, LDirt, LDirt, FTint | FPath, FGrassSide | FTint, true, "Waldboden" },
    /* Dirt   */ { LDirt, LDirt, LDirt, FPath, 0, true, "Erde" },
    /* Stone  */ { LStone, LStone, LStone, 0, 0, true, "Stein" },
    /* Sand   */ { LSand, LSand, LSand, 0, 0, true, "Sand" },
    /* Snow   */ { LSnow, LSnow, LSnow, 0, 0, true, "Schnee" },
    /* Gravel */ { LGravel, LGravel, LGravel, 0, 0, true, "Kies" },
    /* Scree  */ { LScree, LScree, LScree, 0, 0, true, "Geröll" },
    /* Cobble */ { LSlabs, LSlabs, LSlabs, 0, 0, true, "Steinplatten" },
    /* LogOak */ { LBarkBrown, LBarkBrown, LBarkBrown, FLogTop, 0, true, "Eichenstamm" },
    /* LogBir */ { LBarkLight, LBarkLight, LBarkLight, FLogTop, 0, true, "Birkenstamm" },
    /* LogSpr */ { LBarkGrey, LBarkGrey, LBarkGrey, FLogTop, 0, true, "Fichtenstamm" },
    /* LogMos */ { LBarkMoss, LBarkMoss, LBarkMoss, FLogTop, 0, true, "Moosstamm" },
    /* LeafOk */ { LLeaves, LLeaves, LLeaves, FLeaf | FTint, FLeaf | FTint, true, "Eichenlaub" },
    /* LeafBi */ { LLeaves, LLeaves, LLeaves, FLeaf | FTint, FLeaf | FTint, true, "Birkenlaub" },
    /* LeafSp */ { LLeaves, LLeaves, LLeaves, FLeaf | FTint, FLeaf | FTint, true, "Fichtennadeln" },
    /* LeafAu */ { LLeaves, LLeaves, LLeaves, FLeaf | FTint, FLeaf | FTint, true, "Herbstlaub" },
    /* LeafJu */ { LLeaves, LLeaves, LLeaves, FLeaf | FTint, FLeaf | FTint, true, "Dschungellaub" },
    /* DryEar */ { LCracked, LDirt, LDirt, 0, 0, true, "Trockene Erde" },
    /* Ice    */ { LWater, LWater, LWater, FIce, FIce, true, "Eis" },
    /* Path   */ { LDirt, LDirt, LDirt, 0, 0, true, "Pfad" },
    /* Water  */ { LWater, LWater, LWater, 0, 0, false, "Wasser" },
};

inline bool isSolid(u8 b) { return b < BCount && kBlocks[b].solid; }
inline bool isLeaf(u8 b)  { return b >= BLeafOak && b <= BLeafJungle; }
inline bool isLog(u8 b)   { return b >= BLogOak && b <= BLogMoss; }

// Blöcke, die man im Schnellwahl-Balken (Tasten 1–9) setzen kann
inline constexpr u8 kHotbar[9] = { BGrass, BDirt, BStone, BCobble, BSand, BLogOak, BLeafOak, BGravel, BSnow };

} // namespace wg
