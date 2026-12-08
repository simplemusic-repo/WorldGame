#pragma once
#include <cstdint>
#include <cstring>

// ─────────────────────────────────────────────────────────────────
//  world.bin  —  Komprimiertes Welt-Format
//
//  Datei-Layout:
//    [WBHeader]
//    [LandMask]   — 1 bit pro Zelle, 1=Land 0=Ozean  (zstd-komprimiert)
//    [HeightData] — delta-kodierte int16 nur für Landpunkte (zstd)
//    [BiomeData]  — 4 bit pro Landpunkt, gepackt zu uint8  (zstd)
//
//  Koordinaten-System:
//    Zelle (col, row) entspricht Lon/Lat:
//      lon = -180.0 + col * CELL_SIZE_DEG
//      lat =   90.0 - row * CELL_SIZE_DEG
//
//  Biome-IDs (4 bit = 0–15):
//    0  = Ozean (kein Datenpunkt gespeichert)
//    1  = Tiefküste / Schelf
//    2  = Strand / Düne
//    3  = Feuchtgebiet / Sumpf
//    4  = Tundra
//    5  = Borealer Wald (Taiga)
//    6  = Gemäßigter Laubwald
//    7  = Regenwald (tropisch)
//    8  = Savanne / Trockengras
//    9  = Steppe / Grasland
//    10 = Wüste (heiß)
//    11 = Kältewüste / Polar
//    12 = Alpin / Bergwiese
//    13 = Fels / Geröll
//    14 = Gletscher / Eis
//    15 = Vulkan / Lava
// ─────────────────────────────────────────────────────────────────

static constexpr uint32_t WB_MAGIC   = 0x574F524C; // 'WORL'
static constexpr uint32_t WB_VERSION = 1;

// 100 m Auflösung ≈ 0.0009° pro Zelle
static constexpr double CELL_SIZE_DEG = 100.0 / 111320.0; // ~0.000898°

// Weltgitter-Größe bei 100m Auflösung
static constexpr int WORLD_COLS = (int)(360.0 / CELL_SIZE_DEG); // ~400880
static constexpr int WORLD_ROWS = (int)(180.0 / CELL_SIZE_DEG); // ~200440

#pragma pack(push, 1)
struct WBHeader {
    uint32_t magic;           // WB_MAGIC
    uint32_t version;         // WB_VERSION
    uint32_t cols;            // Spalten (Longitude)
    uint32_t rows;            // Zeilen  (Latitude)
    float    cell_size_deg;   // Zellgröße in Grad
    uint32_t land_count;      // Anzahl Landpunkte
    uint64_t mask_offset;     // Byte-Offset LandMask-Block
    uint64_t mask_size;       // Komprimierte Größe LandMask
    uint64_t height_offset;   // Byte-Offset HeightData-Block
    uint64_t height_size;     // Komprimierte Größe HeightData
    uint64_t biome_offset;    // Byte-Offset BiomeData-Block
    uint64_t biome_size;      // Komprimierte Größe BiomeData
    uint8_t  reserved[32];
};
#pragma pack(pop)

static_assert(sizeof(WBHeader) == 96, "WBHeader size mismatch");

// Biome-Namen für Debug-Ausgaben
static constexpr const char* BIOME_NAMES[16] = {
    "Ozean",
    "Küstenschelf",
    "Strand/Düne",
    "Feuchtgebiet",
    "Tundra",
    "Taiga",
    "Laubwald",
    "Regenwald",
    "Savanne",
    "Steppe/Gras",
    "Wüste",
    "Polarwüste",
    "Alpin",
    "Fels/Geröll",
    "Gletscher",
    "Vulkan"
};
