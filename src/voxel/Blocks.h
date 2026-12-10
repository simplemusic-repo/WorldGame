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
    // aus den Tilesets des Spielers
    BStoneMoss, BStoneMoss2, BBrickCracked, BBrickBroken, BStonebrickLight, BGearBrass,
    BGearBroken, BGearRune, BCopper, BCopperPatina, BCopperPatina2, BSteelFrame,
    BSteelPlate, BCopperPipe, BCopperPipe2, BCrate, BCrateX, BTimberPlaster,
    BPlanksFloor, BPlanksV, BIvyStone, BIvyStone2, BMossStone, BMossBrick,
    BPipeWall, BGrate, BPlasterBroken, BSandstoneBrick, BShingleOrange, BShingleBlue,
    BShingleGreen, BShingleWood, BRoofTileOrange, BThatch, BRubble, BConcrete,
    BLog, BFurnace, BGauge, BWindowGear, BWindowBars, BPorthole,
    BCobbleTile, BFlagstone, BGravelPath, BDirtPath, BSteppingStones, BGravelDirt,
    BRoadDash, BRoadDashEw, BRoadYellow, BRoadYellowEw, BBikeRed, BAsphaltCracked,
    BRailStraight, BRailStraightEw, BRailDiag, BRailDiagEw, BRailCurve, BFencePicket,
    BFenceLattice, BFenceRail,
    // Halbblöcke für sanfte Steigungen der Fahrbahn
    BAsphaltSlab, BAsphaltCrackedSlab,
    BGuardRail,   // Leitplanke (Autobahn)
    BGravelDirtSlab,   // Schotterbett halb (Gleis an Steigungen)
    // Rampen (abgeschrägte Blöcke) unter Straßen und Gleisen an Stufen: je Belag vier Richtungen (+x, −x, +z, −z)
    BRampAsphalt, BRampAsphalt2, BRampAsphalt3, BRampAsphalt4,
    BRampCracked, BRampCracked2, BRampCracked3, BRampCracked4,
    BRampGravel, BRampGravel2, BRampGravel3, BRampGravel4,
    // Bahnübergang: Andreaskreuz (dünne Tafel quer zur Straße: Ebene entlang x bzw. z)
    BSignAndreasX, BSignAndreasZ,
    BBridgeStone,   // Brückenpfeiler und -widerlager
    BFlowerA, BFlowerB, BFlowerC, BFlowerD,   // Blumen (gekreuzte Tafeln)
    BLava,   // Lava in großen Höhlen (glüht, eigene Kachel tiles/lava.png)
    BCount
};

// Texturebenen (Reihenfolge = Dateien in kBlockLayerFiles)
enum Layer : u8 {
    LGrass = 0, LForest, LDirt, LStone, LSand, LSnow, LGravel, LScree, LSlabs,
    LBarkBrown, LBarkLight, LBarkGrey, LBarkMoss, LCracked, LWater, LLeaves,
    LPlanks, LPlaster, LStoneBrick, LRoofRed, LRoofSlate, LWindow, LDoorBottom, LDoorTop, LNeedles, LCanyon, LAsphalt, LSteel,
    // Kacheln aus den Tilesets des Spielers (assets/textures/tiles, tools/cut_tilesets.py)
    TStoneMoss, TStoneMoss2, TBrickCracked, TBrickBroken, TStonebrickLight, TStonebrickGrey, TGearBrass, TGearBroken, TGearRune, TCopper, TCopperPatina, TCopperPatina2, TSteelFrame, TSteelPlate, TCopperPipe, TCopperPipe2, TCrate, TPlanksH, TCrateX, TTimberPlaster, TPlanksFloor, TPlanksV, TShingleOrange, TShingleRed, TShingleBlue, TShingleGreen, TSlateMixed, TShingleWood, TWindowGear, TWindowBars, TPorthole, TFurnace, TGauge, TIvyStone, TIvyStone2, TMossStone, TMossBrick, TPipeWall, TGrate, TPlaster, TPlasterBroken, TSandstoneBrick, TLogBark, TLogEnd, TRoofTileOrange, TThatch, TCobble, TFlagstone, TGravelPath, TDirtPath, TSteppingStones, TRailStraight, TRailStraightEw, TRailCurve, TRailDiag, TRailDiagEw, TFencePicket, TFenceLattice, TFenceRail, TAsphaltCracked, TRoadDash, TRoadDashEw, TRoadYellow, TRoadYellowEw, TCliff, TCliff2, TCliff3, TCliffMoss, TRubble, TBikeRed, TConcrete, TGravelDirt,
    LGuardRail, TAsphaltSmooth, LPothole,
    // Bahnübergänge und Brückenbau (Tilesets bahnuebergaenge.jpg, brueckenbau.jpg)
    TBarrierBar, TBarrierPost, TAndreaskreuz, TAndreaskreuzLight, TCrossingRubber, TCrossingSteel, TCrossingEdge, TBarrierFence,
    TBridgeStone, TBridgeStoneLight, TBridgeStoneDark, TBridgeArch, TBridgeSlabs, TBridgeSteelPlate, TBridgeIBeam, TBridgeTruss,
    TBridgeBaluster, TBridgeIronRail, TBridgeTrussX, TBridgePier,
    TFlowerA, TFlowerB, TFlowerC, TFlowerD,   // Blumen (aus plants.png, für Beete und Verkehrsinseln)
    TLava,   // Lava (selbst gemalt: tools/textures_make_lava.py)
    LCount
};
inline constexpr const char* kBlockLayerFiles[LCount] = {
    "grass.jpg", "forest_floor.jpg", "mountain.jpg", "rock.jpg", "sand.jpg", "snow.jpg", "gravel.jpg",
    "scree.jpg", "slabs.jpg", "bark_brown.jpg", "bark_light.jpg", "bark_grey.jpg", "bark_moss.jpg",
    "cracked.jpg", "water.jpg", "leaves.png",   // Laub: einzelne Blätter (Alpha = Blatt/Lücke)
    "tiles/planks_h.png", "tiles/plaster.png", "tiles/stonebrick_grey.png", "tiles/shingle_red.png", "tiles/slate_mixed.png",
    "tiles/window_wood.png", "tiles/door_planks_bottom.png", "tiles/door_planks_top.png", "needles.png", "canyon.jpg",
    "tiles/asphalt.png", "steel.jpg",
    "tiles/stone_moss.png", "tiles/stone_moss2.png", "tiles/brick_cracked.png", "tiles/brick_broken.png", "tiles/stonebrick_light.png",
    "tiles/stonebrick_grey.png", "tiles/gear_brass.png", "tiles/gear_broken.png", "tiles/gear_rune.png", "tiles/copper.png",
    "tiles/copper_patina.png", "tiles/copper_patina2.png", "tiles/steel_frame.png", "tiles/steel_plate.png", "tiles/copper_pipe.png",
    "tiles/copper_pipe2.png", "tiles/crate.png", "tiles/planks_h.png", "tiles/crate_x.png", "tiles/timber_plaster.png",
    "tiles/planks_floor.png", "tiles/planks_v.png", "tiles/shingle_orange.png", "tiles/shingle_red.png", "tiles/shingle_blue.png",
    "tiles/shingle_green.png", "tiles/slate_mixed.png", "tiles/shingle_wood.png", "tiles/window_gear.png", "tiles/window_bars.png",
    "tiles/porthole.png", "tiles/furnace.png", "tiles/gauge.png", "tiles/ivy_stone.png", "tiles/ivy_stone2.png",
    "tiles/moss_stone.png", "tiles/moss_brick.png", "tiles/pipe_wall.png", "tiles/grate.png", "tiles/plaster.png",
    "tiles/plaster_broken.png", "tiles/sandstone_brick.png", "tiles/log_bark.png", "tiles/log_end.png", "tiles/roof_tile_orange.png",
    "tiles/thatch.png", "tiles/cobble.png", "tiles/flagstone.png", "tiles/gravel_path.png", "tiles/dirt_path.png",
    "tiles/stepping_stones.png", "tiles/rail_straight.png", "tiles/rail_straight_ew.png", "tiles/rail_curve.png", "tiles/rail_diag.png",
    "tiles/rail_diag_ew.png", "tiles/fence_picket.png", "tiles/fence_lattice.png", "tiles/fence_rail.png", "tiles/asphalt_cracked.png",
    "tiles/road_dash.png", "tiles/road_dash_ew.png", "tiles/road_yellow.png", "tiles/road_yellow_ew.png", "tiles/cliff.png",
    "tiles/cliff2.png", "tiles/cliff3.png", "tiles/cliff_moss.png", "tiles/rubble.png", "tiles/bike_red.png",
    "tiles/concrete.png", "tiles/gravel_dirt.png",
    "guardrail.png",   // Platzhalter (selbst gemalt), austauschbar
    "tiles/asphalt_smooth.png",   // glatter Ausschnitt aus asphalt.png (tools: siehe Commit)
    "pothole.png",   // Schlagloch (Platzhalter, selbst gemalt; Alpha = Form)
    "tiles/barrier_bar.png", "tiles/barrier_post.png", "tiles/andreaskreuz.png", "tiles/andreaskreuz_light.png",
    "tiles/crossing_rubber.png", "tiles/crossing_steel.png", "tiles/crossing_edge.png", "tiles/barrier_fence.png",
    "tiles/bridge_stone.png", "tiles/bridge_stone_light.png", "tiles/bridge_stone_dark.png", "tiles/bridge_arch.png",
    "tiles/bridge_slabs.png", "tiles/bridge_steel_plate.png", "tiles/bridge_ibeam.png", "tiles/bridge_truss.png",
    "tiles/bridge_baluster.png", "tiles/bridge_iron_rail.png", "tiles/bridge_truss_x.png", "tiles/bridge_pier.png",
    "tiles/flower_a.png", "tiles/flower_b.png", "tiles/flower_c.png", "tiles/flower_d.png",
    "tiles/lava.png"
};

// Eigenschaften für den Shader (Bits im Ecken-Format)
enum BlockFlag : u8 {
    FGrassSide = 1,   // Seite: Erde mit Grasrand oben
    FLeaf      = 2,   // Laub: gefleckt, Lücken zwischen den Blattbüscheln
    FLogTop    = 4,   // Stamm-Stirnseite: Jahresringe
    FTint      = 8,   // Farbe aus dem Biom (Gras, Laub)
    FPath      = 16,  // Trampelpfad-Karte anwenden
    FCutout    = 32,  // durchsichtige Stellen der Textur (Zaun, Gleis) ausschneiden
    FBlockUV   = 64,  // Textur je Block (Fenster, Tür) statt über 2 × 2 Blöcke
    FGlow      = 128, // leuchtet nachts warm (Fenster)
};

// Form: 0 Würfel, 1 Zaun (dünner Pfosten mit Latten), 2 Tür (dünne Platte, begehbar)
enum BlockShape : u8 { SCube = 0, SFence = 1, SDoor = 2, SRail = 3, SPanel = 4, SSlab = 5,
                       SRampPX = 6, SRampNX = 7, SRampPZ = 8, SRampNZ = 9,
                       SSignX = 10, SSignZ = 11, SPlant = 12 };   // SPlant: zwei gekreuzte Tafeln (Blume)   // Schild: dünne Tafel in der x- bzw. z-Ebene   // Rampe: steigt zur genannten Seite an   // SSlab: Halbblock (untere Hälfte)   // SPanel: Zaunfeld (dünne Platte)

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
    /* Stone  */ { LStone, TCliff2, LStone, 0, 0, true, "Stein" },   // Felswand: Kachel aus dem Tileset (senkrechte Klüfte)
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
    /* Ice    */ { LWater, LWater, LWater, 0, 0, true, "Eis" },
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
    /* StoneM */ { TStoneMoss, TStoneMoss, TStoneMoss, FBlockUV, FBlockUV, true, "Bemooster Stein" },
    /* StoneM */ { TStoneMoss2, TStoneMoss2, TStoneMoss2, FBlockUV, FBlockUV, true, "Bemooster Stein" },
    /* BrickC */ { TBrickCracked, TBrickCracked, TBrickCracked, FBlockUV, FBlockUV, true, "Rissiges Mauerwerk" },
    /* BrickB */ { TBrickBroken, TBrickBroken, TBrickBroken, FBlockUV, FBlockUV, true, "Bröckelndes Mauerwerk" },
    /* Stoneb */ { TStonebrickLight, TStonebrickLight, TStonebrickLight, FBlockUV, FBlockUV, true, "Heller Mauerstein" },
    /* GearBr */ { TGearBrass, TGearBrass, TGearBrass, FBlockUV, FBlockUV, true, "Zahnradplatte" },
    /* GearBr */ { TGearBroken, TGearBroken, TGearBroken, FBlockUV, FBlockUV, true, "Zerbrochenes Zahnrad" },
    /* GearRu */ { TGearRune, TGearRune, TGearRune, FBlockUV, FBlockUV, true, "Runenzahnrad" },
    /* Copper */ { TCopper, TCopper, TCopper, FBlockUV, FBlockUV, true, "Kupferblech" },
    /* Copper */ { TCopperPatina, TCopperPatina, TCopperPatina, FBlockUV, FBlockUV, true, "Kupfer mit Patina" },
    /* Copper */ { TCopperPatina2, TCopperPatina2, TCopperPatina2, FBlockUV, FBlockUV, true, "Kupfer mit Patina" },
    /* SteelF */ { TSteelFrame, TSteelFrame, TSteelFrame, FBlockUV, FBlockUV, true, "Stahlrahmen" },
    /* SteelP */ { TSteelPlate, TSteelPlate, TSteelPlate, FBlockUV, FBlockUV, true, "Stahlplatte" },
    /* Copper */ { TCopperPipe, TCopperPipe, TCopperPipe, FBlockUV, FBlockUV, true, "Kupferrohr" },
    /* Copper */ { TCopperPipe2, TCopperPipe2, TCopperPipe2, FBlockUV, FBlockUV, true, "Kupferrohr" },
    /* Crate  */ { TCrate, TCrate, TCrate, FBlockUV, FBlockUV, true, "Kiste" },
    /* CrateX */ { TCrateX, TCrateX, TCrateX, FBlockUV, FBlockUV, true, "Kiste" },
    /* Timber */ { TTimberPlaster, TTimberPlaster, TTimberPlaster, FBlockUV, FBlockUV, true, "Fachwerk" },
    /* Planks */ { TPlanksFloor, TPlanksFloor, TPlanksFloor, FBlockUV, FBlockUV, true, "Dielen" },
    /* Planks */ { TPlanksV, TPlanksV, TPlanksV, FBlockUV, FBlockUV, true, "Bretter" },
    /* IvySto */ { TIvyStone, TIvyStone, TIvyStone, FBlockUV, FBlockUV, true, "Stein mit Efeu" },
    /* IvySto */ { TIvyStone2, TIvyStone2, TIvyStone2, FBlockUV, FBlockUV, true, "Stein mit Efeu" },
    /* MossSt */ { TMossStone, TMossStone, TMossStone, FBlockUV, FBlockUV, true, "Moosstein" },
    /* MossBr */ { TMossBrick, TMossBrick, TMossBrick, FBlockUV, FBlockUV, true, "Moosmauer" },
    /* PipeWa */ { TPipeWall, TPipeWall, TPipeWall, FBlockUV, FBlockUV, true, "Mauer mit Rohren" },
    /* Grate  */ { TGrate, TGrate, TGrate, FBlockUV, FBlockUV, true, "Gitter" },
    /* Plaste */ { TPlasterBroken, TPlasterBroken, TPlasterBroken, FBlockUV, FBlockUV, true, "Bröckelnder Putz" },
    /* Sandst */ { TSandstoneBrick, TSandstoneBrick, TSandstoneBrick, FBlockUV, FBlockUV, true, "Sandsteinmauer" },
    /* Shingl */ { TShingleOrange, TShingleOrange, TShingleOrange, FBlockUV, FBlockUV, true, "Schindeln" },
    /* Shingl */ { TShingleBlue, TShingleBlue, TShingleBlue, FBlockUV, FBlockUV, true, "Schindeln" },
    /* Shingl */ { TShingleGreen, TShingleGreen, TShingleGreen, FBlockUV, FBlockUV, true, "Schindeln" },
    /* Shingl */ { TShingleWood, TShingleWood, TShingleWood, FBlockUV, FBlockUV, true, "Holzschindeln" },
    /* RoofTi */ { TRoofTileOrange, TRoofTileOrange, TRoofTileOrange, FBlockUV, FBlockUV, true, "Dachziegel" },
    /* Thatch */ { TThatch, TThatch, TThatch, FBlockUV, FBlockUV, true, "Stroh" },
    /* Rubble */ { TRubble, TRubble, TRubble, FBlockUV, FBlockUV, true, "Geröll" },
    /* Concre */ { TConcrete, TConcrete, TConcrete, FBlockUV, FBlockUV, true, "Beton" },
    /* Log    */ { TLogEnd, TLogBark, TLogEnd, FBlockUV, FBlockUV, true, "Balken" },
    /* Furnac */ { TStonebrickGrey, TFurnace, TStonebrickGrey, FBlockUV, FBlockUV | FGlow, true, "Ofen" },
    /* Gauge  */ { TCopper, TGauge, TCopper, FBlockUV, FBlockUV, true, "Druckmesser" },
    /* Window */ { TCopper, TWindowGear, TCopper, FBlockUV, FBlockUV | FGlow, true, "Zahnradfenster" },
    /* Window */ { TPlanksH, TWindowBars, TPlanksH, FBlockUV, FBlockUV | FGlow, true, "Gitterfenster" },
    /* Portho */ { TCopper, TPorthole, TCopper, FBlockUV, FBlockUV | FGlow, true, "Bullauge" },
    /* Cobble */ { TCobble, LDirt, LDirt, FBlockUV, 0, true, "Kopfsteinpflaster" },
    /* Flagst */ { TFlagstone, LDirt, LDirt, FBlockUV, 0, true, "Steinplatten" },
    /* Gravel */ { TGravelPath, LDirt, LDirt, FBlockUV, 0, true, "Kiesweg" },
    /* DirtPa */ { TDirtPath, LDirt, LDirt, FBlockUV, 0, true, "Erdweg" },
    /* Steppi */ { TSteppingStones, LDirt, LDirt, FBlockUV, 0, true, "Trittsteine" },
    /* Gravel */ { TGravelDirt, LDirt, LDirt, FBlockUV, 0, true, "Schotterweg" },
    /* RoadDa */ { TRoadDash, LGravel, LGravel, FBlockUV, 0, true, "Mittellinie" },
    /* RoadDa */ { TRoadDashEw, LGravel, LGravel, FBlockUV, 0, true, "Mittellinie" },
    /* RoadYe */ { TRoadYellow, LGravel, LGravel, FBlockUV, 0, true, "Gelbe Linie" },
    /* RoadYe */ { TRoadYellowEw, LGravel, LGravel, FBlockUV, 0, true, "Gelbe Linie" },
    /* BikeRe */ { TBikeRed, LGravel, LGravel, 0, 0, true, "Radweg" },
    /* Asphal */ { TAsphaltCracked, LGravel, LGravel, 0, 0, true, "Asphalt" },
    /* RailSt */ { TRailStraight, TRailStraight, TRailStraight, FBlockUV | FCutout, FBlockUV | FCutout, false, "Gleis", false, SRail },
    /* RailSt */ { TRailStraightEw, TRailStraightEw, TRailStraightEw, FBlockUV | FCutout, FBlockUV | FCutout, false, "Gleis", false, SRail },
    /* RailDi */ { TRailDiag, TRailDiag, TRailDiag, FBlockUV | FCutout, FBlockUV | FCutout, false, "Gleis", false, SRail },
    /* RailDi */ { TRailDiagEw, TRailDiagEw, TRailDiagEw, FBlockUV | FCutout, FBlockUV | FCutout, false, "Gleis", false, SRail },
    /* RailCu */ { TRailCurve, TRailCurve, TRailCurve, FBlockUV | FCutout, FBlockUV | FCutout, false, "Gleis", false, SRail },
    /* FenceP */ { TFencePicket, TFencePicket, TFencePicket, FBlockUV | FCutout, FBlockUV | FCutout, true, "Lattenzaun", false, SPanel },
    /* FenceL */ { TFenceLattice, TFenceLattice, TFenceLattice, FBlockUV | FCutout, FBlockUV | FCutout, true, "Gitterzaun", false, SPanel },
    /* FenceR */ { TFenceRail, TFenceRail, TFenceRail, FBlockUV | FCutout, FBlockUV | FCutout, true, "Holzgeländer", false, SPanel },
    /* AsphSl */ { LAsphalt, LGravel, LGravel, 0, 0, true, "Asphalt (halb)", false, SSlab },
    /* AsCrSl */ { TAsphaltCracked, LGravel, LGravel, 0, 0, true, "Asphalt (halb)", false, SSlab },
    /* Guard  */ { LGuardRail, LGuardRail, LGuardRail, FBlockUV | FCutout, FBlockUV | FCutout, true, "Leitplanke", false, SPanel },
    /* GrvSl  */ { TGravelDirt, LDirt, LDirt, FBlockUV, 0, true, "Schotter (halb)", false, SSlab },
    /* Ramp   */ { LAsphalt, LGravel, LGravel, 0, 0, true, "Asphalt (Rampe)", false, SRampPX },
    /* Ramp   */ { LAsphalt, LGravel, LGravel, 0, 0, true, "Asphalt (Rampe)", false, SRampNX },
    /* Ramp   */ { LAsphalt, LGravel, LGravel, 0, 0, true, "Asphalt (Rampe)", false, SRampPZ },
    /* Ramp   */ { LAsphalt, LGravel, LGravel, 0, 0, true, "Asphalt (Rampe)", false, SRampNZ },
    /* Ramp   */ { TAsphaltCracked, LGravel, LGravel, 0, 0, true, "Asphalt (Rampe)", false, SRampPX },
    /* Ramp   */ { TAsphaltCracked, LGravel, LGravel, 0, 0, true, "Asphalt (Rampe)", false, SRampNX },
    /* Ramp   */ { TAsphaltCracked, LGravel, LGravel, 0, 0, true, "Asphalt (Rampe)", false, SRampPZ },
    /* Ramp   */ { TAsphaltCracked, LGravel, LGravel, 0, 0, true, "Asphalt (Rampe)", false, SRampNZ },
    /* Ramp   */ { TGravelDirt, LDirt, LDirt, FBlockUV, 0, true, "Schotter (Rampe)", false, SRampPX },
    /* Ramp   */ { TGravelDirt, LDirt, LDirt, FBlockUV, 0, true, "Schotter (Rampe)", false, SRampNX },
    /* Ramp   */ { TGravelDirt, LDirt, LDirt, FBlockUV, 0, true, "Schotter (Rampe)", false, SRampPZ },
    /* Ramp   */ { TGravelDirt, LDirt, LDirt, FBlockUV, 0, true, "Schotter (Rampe)", false, SRampNZ },
    /* SignX  */ { TAndreaskreuz, TAndreaskreuz, TAndreaskreuz, FBlockUV | FCutout, FBlockUV | FCutout, false, "Andreaskreuz", false, SSignX },
    /* SignZ  */ { TAndreaskreuz, TAndreaskreuz, TAndreaskreuz, FBlockUV | FCutout, FBlockUV | FCutout, false, "Andreaskreuz", false, SSignZ },
    /* BrStn  */ { TBridgeStoneLight, TBridgeStone, TBridgeStone, 0, 0, true, "Brückenstein" },
    /* FlwA   */ { TFlowerA, TFlowerA, TFlowerA, FBlockUV | FCutout, FBlockUV | FCutout, false, "Blume", false, SPlant },
    /* FlwB   */ { TFlowerB, TFlowerB, TFlowerB, FBlockUV | FCutout, FBlockUV | FCutout, false, "Blume", false, SPlant },
    /* FlwC   */ { TFlowerC, TFlowerC, TFlowerC, FBlockUV | FCutout, FBlockUV | FCutout, false, "Blume", false, SPlant },
    /* FlwD   */ { TFlowerD, TFlowerD, TFlowerD, FBlockUV | FCutout, FBlockUV | FCutout, false, "Blume", false, SPlant },
    /* Lava   */ { TLava, TLava, TLava, 0, 0, false, "Lava" },
};

inline bool isSolid(u8 b) { return b < BCount && kBlocks[b].solid; }
// Höhe des festen Teils (Halbblock 0,5, sonst 1)
inline f32 solidHeight(u8 b) { return b < BCount && kBlocks[b].shape == SSlab ? 0.5f : 1.f; }
inline bool isRamp(u8 b) { return b < BCount && kBlocks[b].shape >= SRampPX && kBlocks[b].shape <= SRampNZ; }
// Höhe der Oberfläche in einem Block an der Stelle (fx, fz) innerhalb des Blocks (0…1)
inline f32 solidHeightAt(u8 b, f32 fx, f32 fz) {
    if (b >= BCount) return 1.f;
    fx = fx < 0.f ? 0.f : fx > 1.f ? 1.f : fx;
    fz = fz < 0.f ? 0.f : fz > 1.f ? 1.f : fz;
    switch (kBlocks[b].shape) {
    case SSlab:   return 0.5f;
    case SRampPX: return fx;
    case SRampNX: return 1.f - fx;
    case SRampPZ: return fz;
    case SRampNZ: return 1.f - fz;
    default:      return 1.f;
    }
}
inline bool isOpaque(u8 b) { return b < BCount && kBlocks[b].solid && kBlocks[b].opaque; }
inline bool isLeaf(u8 b)  { return b >= BLeafOak && b <= BLeafJungle; }
inline bool isLog(u8 b)   { return b >= BLogOak && b <= BLogMoss; }

// Blöcke, die man im Schnellwahl-Balken (Tasten 1–9) setzen kann
inline constexpr u8 kHotbar[9] = { BGrass, BDirt, BStone, BCobble, BSand, BLogOak, BLeafOak, BGravel, BSnow };

} // namespace wg
