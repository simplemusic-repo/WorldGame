#pragma once
#include "core/Types.h"

#include <bgfx/bgfx.h>
#include <glm/glm.hpp>
#include <cmath>
#include <functional>
#include <vector>

// ─────────────────────────────────────────────────────────────
//  TerrainTile.h  –  ein 1° × 1° großes Geländestück aus WorldData
//
//  Koordinaten: lokale Ebene um einen Ursprung (lat0/lon0).
//    x = Osten (m), y = Höhe (m, überzeichnet), z = Süden (m)
//  → Norden ist -z, passend zur Kamera (Blickrichtung -z).
// ─────────────────────────────────────────────────────────────

namespace wg {

class WorldData;

struct TerrainVertex {
    f32 x, y, z;
    f32 nx, ny, nz;
    u32 abgr;          // Klimafarbe (RGB) + Wasser (A = 255)
    f32 heightM;       // echte Höhe in Metern (für Schnee/Fels im Shader)
    f32 latDeg;        // Breitengrad (für Schneegrenze)
    f32 forest = 0.f;  // Waldboden (0 … 1): wenig Gras, Laub/Nadeln
    f32 needle = 0.f;  // Anteil Nadelwald (Nadelstreu statt Laub)

    static bgfx::VertexLayout layout;
    static void initLayout();
};

// Wasseroberfläche: Position + Wassertiefe an dieser Stelle (für die Farbe)
struct WaterVertex {
    f32 x, y, z;
    f32 depth, pad;
    f32 fx, fz;          // Fließrichtung × Tempo (m/s), 0 bei Seen und Meer

    static bgfx::VertexLayout layout;
    static void initLayout();
};

// Wasserzellen bekommen einen Grund unter dem Wasserspiegel → das Ufer
// entsteht dort, wo das Gelände die Wasserfläche schneidet (weich, unregelmäßig)
constexpr f32 kWaterDepth = 8.f;
constexpr f32 kRiverDepth = 24.f;   // Bett von Flüssen und Seen (m)   // m
constexpr f32 kNoWater    = -1e9f;

struct TileKey {
    i32 ty = 0, tx = 0;   // Kachelzeile (ab Nordpol), Kachelspalte (ab -180°), ungewickelt
    bool operator==(const TileKey& o) const { return ty == o.ty && tx == o.tx; }
};

struct TileKeyHash {
    size_t operator()(const TileKey& k) const {
        return std::hash<i64>()(((i64)k.ty << 32) ^ (u32)k.tx);
    }
};

struct WorldOrigin {
    f64 lat0 = 0.0, lon0 = 0.0;
    f64 metersPerDegLat = 111320.0;
    f64 metersPerDegLon = 111320.0;   // * cos(lat0)
    f32 heightScale     = 1.5f;       // leicht überzeichnet (Fantasy)

    void set(f64 lat, f64 lon) {
        lat0 = lat; lon0 = lon;
        metersPerDegLon = 111320.0 * std::cos(lat * 3.14159265358979 / 180.0);
    }
    [[nodiscard]] glm::vec3 toLocal(f64 lat, f64 lon, f64 hM) const {
        return { (f32)((lon - lon0) * metersPerDegLon),
                 (f32)(hM * heightScale),
                 (f32)(-(lat - lat0) * metersPerDegLat) };
    }
    void toLatLon(const glm::vec3& p, f64& lat, f64& lon) const {
        lat = lat0 - p.z / metersPerDegLat;
        lon = lon0 + p.x / metersPerDegLon;
    }
};

// Boden einer Zelle: Höhe des Grundes (unter Wasser abgesenkt) und Wasserspiegel
void sampleGround(WorldData& world, i64 row, i64 col, f32& ground, f32& level, bool& water);

// Bodenhöhe (Meter) exakt so, wie das Gelände-Mesh sie zeichnet
// (gleiche Dreiecksaufteilung), damit die Figur nicht schwebt/einsinkt.
// Unter Wasser: Höhe des Grundes.
f32 terrainHeightAt(WorldData& world, f64 lat, f64 lon, bool* water = nullptr);

// Wasserspiegel (Meter) in der Nähe dieses Punkts, kNoWater wenn kein Wasser
// Strömung eines Flusses an dieser Stelle: talwärts entlang des Wasserspiegels
// (also immer Richtung Meer), x = Osten, y = Süden; (0,0) bei Seen und Meer
glm::vec2 waterFlowAt(WorldData& world, f64 lat, f64 lon);
// Strömung aus 3 × 3 Wasserspiegeln (Mitte = [1][1], kNoWater = Land)
glm::vec2 flowFromLevels(const f32 l[3][3]);

// Grobe Höhe (Dreiecke über Zellmitten) – schnell, z. B. für die Weltkarte
f32 cellHeightAt(WorldData& world, f64 lat, f64 lon, bool* water = nullptr);
// Weiche Höhe an einer gebrochenen Zellkoordinate (Catmull-Rom)
f32 smoothCellHeight(WorldData& world, f64 fr, f64 fc);

// Ufer-Kennung für den Gelände-Shader (Alpha-Byte): 0.5 + Tiefe/4 m
u32 shoreAlpha(f32 depthM);
f32 waterLevelAt(WorldData& world, f64 lat, f64 lon);

// Vegetation am Ort (nächster Rasterpunkt; ohne Vegetationsdaten aus dem Klima abgeleitet)
enum class Vegetation : u8;
Vegetation vegetationAt(const WorldData& world, f64 lat, f64 lon);

// Bodenfarbe (RGB 0..255) aus Vegetation/Klima, weich überblendet
glm::vec3 terrainColorAt(const WorldData& world, f64 lat, f64 lon);

class TerrainTile {
public:
    static constexpr i32 kCells = 60;          // Zellen pro Kante (1° bei 1')
    static constexpr i32 kSub   = 2;           // Unterteilung je Zelle (weiche Hügel)

    explicit TerrainTile(TileKey key) : m_key(key) {}
    ~TerrainTile();

    // Worker-Thread: Mesh-Daten auf der CPU erzeugen
    void build(WorldData& world, const WorldOrigin& origin);
    // Main-Thread: auf die GPU laden
    void upload();

    [[nodiscard]] bool built()    const { return m_built; }
    [[nodiscard]] bool uploaded() const { return bgfx::isValid(m_vbh); }
    [[nodiscard]] TileKey key()   const { return m_key; }
    [[nodiscard]] bgfx::VertexBufferHandle vbh() const { return m_vbh; }
    [[nodiscard]] bgfx::VertexBufferHandle waterVbh() const { return m_waterVbh; }
    // Umriss (für das Weglassen außerhalb des Bildes)
    glm::vec3 boundsMin{ 0.f }, boundsMax{ 0.f };

    static bgfx::IndexBufferHandle sharedIndexBuffer();
    static void destroyShared();

private:
    TileKey m_key;
    std::vector<TerrainVertex> m_verts;
    std::vector<WaterVertex>   m_waterVerts;
    bool m_built = false;
    bgfx::VertexBufferHandle m_vbh = BGFX_INVALID_HANDLE;
    bgfx::VertexBufferHandle m_waterVbh = BGFX_INVALID_HANDLE;
};

} // namespace wg
