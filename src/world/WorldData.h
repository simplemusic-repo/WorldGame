#pragma once
#include <cmath>
#include <algorithm>
#include "core/Types.h"

#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

// ─────────────────────────────────────────────────────────────
//  WorldData.h  –  liest world_*.bin (Format: tools/world_baker/bake.py)
//
//  Die ganze Datei liegt komprimiert im Speicher (~31 MB). Chunks
//  (4° × 4°) werden bei Bedarf entpackt und in einem kleinen LRU-Cache
//  gehalten. Alle öffentlichen Methoden sind thread-sicher.
// ─────────────────────────────────────────────────────────────

namespace wg {

// Natürliche Vegetation (siehe bake.py, Erweiterung "VEGE")
enum class Vegetation : u8 {
    Water = 0, Ice, Tundra, Conifer, Mixed, Deciduous, TemperateRainforest,
    Mediterranean, Grassland, Savanna, DryScrub, Desert, TropicalRainforest,
    TropicalDryForest, OpenWoodland, Count
};

struct WorldInfo {
    u32 width = 0, height = 0;      // Zellen
    u32 chunk = 0;                  // Zellen pro Chunk-Kante
    u32 chunksX = 0, chunksY = 0;
    f64 cellDeg = 0.0;              // Zellgröße in Grad
    u32 climateW = 0, climateH = 0;
    u32 vegW = 0, vegH = 0;         // 0 = keine Vegetationsdaten (alte Welt-Datei)
};

// Fantasy-Klimazonen (siehe bake.py)
enum class Climate : u8 {
    Ocean = 0, Ice, Tundra, Boreal, Temperate,
    Mediterranean, Steppe, Desert, Savanna, Rainforest, Count
};

class WorldData {
public:
    bool load(const std::string& path);
    [[nodiscard]] bool loaded() const { return !m_file.empty(); }
    [[nodiscard]] const WorldInfo& info() const { return m_info; }

    // Höhe in Metern und Wasser-Flag einer Zelle.
    // row wird an den Polen geklemmt, col um die Erde herum gewickelt.
    void sample(i64 row, i64 col, f32& heightM, bool& water);

    // Klimazone an einem Klima-Rasterpunkt (row/col geklemmt bzw. gewickelt)
    [[nodiscard]] Climate climateCell(i64 row, i64 col) const;

    // Vegetation an einem Vegetations-Rasterpunkt (nur wenn hasVegetation())
    [[nodiscard]] bool hasVegetation() const { return !m_veg.empty(); }
    // Meerestiefe an einer Zelle (m, 0 = kein Meer / keine Daten)
    [[nodiscard]] f32 oceanDepth(i64 row, i64 col) const;
    [[nodiscard]] bool hasOceanDepth() const { return !m_depth.empty(); }
    // echte Wälder (falls in der Welt-Datei): Bedeckung 0…1 und Anteil Nadelbäume 0…1
    bool treeCover(f64 lat, f64 lon, f32& cover, f32& needle) const;
    [[nodiscard]] bool hasTrees() const { return !m_trees.empty(); }
    // Rohdaten der Meerestiefe (für eine Textur im Wasser-Shader)
    [[nodiscard]] const std::vector<u8>& oceanDepthRaw() const { return m_depth; }
    [[nodiscard]] u32 oceanDepthW() const { return m_depthW; }
    [[nodiscard]] u32 oceanDepthH() const { return m_depthH; }
    [[nodiscard]] Vegetation vegetationCell(i64 row, i64 col) const;

    // Hilfen für Koordinaten
    [[nodiscard]] f64 cellLat(i64 row) const { return 90.0 - (row + 0.5) * m_info.cellDeg; }
    [[nodiscard]] f64 cellLon(i64 col) const { return -180.0 + (col + 0.5) * m_info.cellDeg; }

    // ── Gebirge überhöhen (Fantasy-Maßstab) ───────────────────
    // Flachland bleibt, je höher, desto stärker überhöht:
    // 1.000 m → ~1.200, 4.000 m → ~6.300, 8.848 m → ~16.700 (vor heightScale)
    static f32 exaggerate(f32 m) {
        const f32 e = m > kExagBase ? m - kExagBase : 0.f;
        return m + kExagA * std::pow(e, kExagP);
    }
    // Umkehrung: aus der überhöhten Höhe wieder echte Meter (für Schneegrenze usw.)
    static f32 realHeight(f32 v) {
        if (v <= kExagBase) return v;
        f32 x = v;
        for (int i = 0; i < 8; ++i) {   // Newton
            const f32 e = std::max(x - kExagBase, 0.f);
            const f32 f = x + kExagA * std::pow(e, kExagP) - v;
            const f32 d = 1.f + kExagA * kExagP * std::pow(std::max(e, 1e-3f), kExagP - 1.f);
            x -= f / d;
        }
        return x;
    }

private:
    static constexpr f32 kExagBase = 400.f, kExagA = 0.0189f, kExagP = 1.43f;

    struct Chunk {
        std::vector<i16> height;   // Meter (Gebirge überhöht und mit Graten, siehe decodeChunk)
        std::vector<u8>  water;    // 0/1
    };
    using ChunkPtr = std::shared_ptr<const Chunk>;

    ChunkPtr getChunk(u32 cx, u32 cy);
    ChunkPtr decodeChunk(u32 cx, u32 cy) const;

    std::vector<u8>  m_file;
    WorldInfo        m_info;
    std::vector<u32> m_offset, m_size;   // Chunk-Tabelle
    std::vector<u8>  m_climate;
    std::vector<u8>  m_veg;
    std::vector<u8>  m_depth;   // Meerestiefe (Wurzel-Code)
    u32 m_depthW = 0, m_depthH = 0;
    std::vector<u8>  m_trees;   // echte Wälder (Bedeckung, Nadelanteil)
    u32 m_treesW = 0, m_treesH = 0;
    std::vector<i16> m_codeToMeters;
    ChunkPtr         m_oceanChunk;

    std::mutex m_mutex;
    std::list<u32> m_lru;
    std::unordered_map<u32, std::pair<ChunkPtr, std::list<u32>::iterator>> m_cache;
    static constexpr size_t kCacheChunks = 96;
};

} // namespace wg
