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
    BDryEarth, BIce, BPath, BWater,
    // Häuser
    BPlanks, BPlaster, BStoneBrick, BRoofRed, BRoofSlate, BWindow, BDoorBottom, BDoorTop, BFence, BSandstone,
    // Straßen und Gleise
    BAsphalt, BRailNS, BRailEW, BSteel,
    BCount
};

// Texturebenen (Reihenfolge = Dateien in kBlockLayerFiles)
enum Layer : u8 {
    LGrass = 0, LForest, LDirt, LStone, LSand, LSnow, LGravel, LScree, LSlabs,
    LBarkBrown, LBarkLight, LBarkGrey, LBarkMoss, LCracked, LWater, LLeaves,
    LPlanks, LPlaster, LStoneBrick, LRoofRed, LRoofSlate, LWindow, LDoorBottom, LDoorTop, LNeedles, LCanyon, LAsphalt, LSteel, LCount
};
inline constexpr const char* kBlockLayerFiles[LCount] = {
    "grass.jpg", "forest_floor.jpg", "mountain.jpg", "rock.jpg", "sand.jpg", "snow.jpg", "gravel.jpg",
    "scree.jpg", "slabs.jpg", "bark_brown.jpg", "bark_light.jpg", "bark_grey.jpg", "bark_moss.jpg",
    "cracked.jpg", "water.jpg", "leaves.png",   // Laub: einzelne Blätter (Alpha = Blatt/Lücke)
    "planks.jpg", "plaster.jpg", "stonebrick.jpg", "roof_red.jpg", "roof_slate.jpg",
    "window.png", "door_bottom.png", "door_top.png", "needles.png", "canyon.jpg",
    "asphalt.jpg", "steel.jpg"
};

// Eigenschaften für den Shader (Bits im Ecken-Format)
enum BlockFlag : u8 {
    FGrassSide = 1,   // Seite: Erde mit Grasrand oben
    FLeaf      = 2,   // Laub: gefleckt, Lücken zwischen den Blattbüscheln
    FLogTop    = 4,   // Stamm-Stirnseite: Jahresringe
    FTint      = 8,   // Farbe aus dem Biom (Gras, Laub)
    FPath      = 16,  // Trampelpfad-Karte anwenden
    FIce       = 32,
    FBlockUV   = 64,  // Textur je Block (Fenster, Tür) statt über 2 × 2 Blöcke
    FGlow      = 128, // leuchtet nachts warm (Fenster)
};

// Form: 0 Würfel, 1 Zaun (dünner Pfosten mit Latten), 2 Tür (dünne Platte, begehbar)
enum BlockShape : u8 { SCube = 0, SFence = 1, SDoor = 2, SRail = 3 };

struct BlockInfo {
    u8 top, side, bottom;
    u8 flags;       // BlockFlag für die Oberseite
    u8 sideFlags;   // BlockFlag für die Seiten
    bool solid;     // fest (Kollision)
    const char* name;
    bool opaque = true;   // verdeckt die Flächen der Nachbarn
    u8 shape = SCube;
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
    /* LeafSp */ { LNeedles, LNeedles, LNeedles, FLeaf | FTint, FLeaf | FTint, true, "Fichtennadeln" },
    /* LeafAu */ { LLeaves, LLeaves, LLeaves, FLeaf | FTint, FLeaf | FTint, true, "Herbstlaub" },
    /* LeafJu */ { LLeaves, LLeaves, LLeaves, FLeaf | FTint, FLeaf | FTint, true, "Dschungellaub" },
    /* DryEar */ { LCracked, LDirt, LDirt, 0, 0, true, "Trockene Erde" },
    /* Ice    */ { LWater, LWater, LWater, FIce, FIce, true, "Eis" },
    /* Path   */ { LDirt, LDirt, LDirt, 0, 0, true, "Pfad" },
    /* Water  */ { LWater, LWater, LWater, 0, 0, false, "Wasser" },
    /* Planks */ { LPlanks, LPlanks, LPlanks, 0, 0, true, "Holzbretter" },
    /* Plast. */ { LPlaster, LPlaster, LPlaster, 0, 0, true, "Putz" },
    /* SBrick */ { LStoneBrick, LStoneBrick, LStoneBrick, 0, 0, true, "Mauerstein" },
    /* RoofR  */ { LRoofRed, LRoofRed, LRoofRed, 0, 0, true, "Dachziegel" },
    /* RoofS  */ { LRoofSlate, LRoofSlate, LRoofSlate, 0, 0, true, "Schiefer" },
    /* Window */ { LPlanks, LWindow, LPlanks, 0, FBlockUV | FGlow, true, "Fenster" },
    /* DoorB  */ { LPlanks, LDoorBottom, LPlanks, 0, FBlockUV, false, "Tür", false, SDoor },
    /* DoorT  */ { LPlanks, LDoorTop, LPlanks, 0, FBlockUV | FGlow, false, "Tür", false, SDoor },
    /* Fence  */ { LPlanks, LPlanks, LPlanks, 0, 0, true, "Zaun", false, SFence },
    /* SandSt */ { LCanyon, LCanyon, LCanyon, 0, 0, true, "Sandstein" },
    /* Asph.  */ { LAsphalt, LGravel, LGravel, 0, 0, true, "Asphalt" },
    /* RailNS */ { LSteel, LSteel, LSteel, 0, 0, false, "Gleis", false, SRail },   // Gleis in z-Richtung
    /* RailEW */ { LSteel, LSteel, LSteel, 0, 0, false, "Gleis", false, SRail },   // Gleis in x-Richtung
    /* Steel  */ { LSteel, LSteel, LSteel, 0, 0, true, "Stahl" },
};

inline bool isSolid(u8 b) { return b < BCount && kBlocks[b].solid; }
inline bool isOpaque(u8 b) { return b < BCount && kBlocks[b].solid && kBlocks[b].opaque; }
inline bool isLeaf(u8 b)  { return b >= BLeafOak && b <= BLeafJungle; }
inline bool isLog(u8 b)   { return b >= BLogOak && b <= BLogMoss; }

// Blöcke, die man im Schnellwahl-Balken (Tasten 1–9) setzen kann
inline constexpr u8 kHotbar[9] = { BGrass, BDirt, BStone, BCobble, BSand, BLogOak, BLeafOak, BGravel, BSnow };

} // namespace wg
