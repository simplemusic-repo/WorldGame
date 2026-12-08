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

    static bgfx::VertexLayout layout;
    static void initLayout();
};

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

// Bodenhöhe (Meter) exakt so, wie das Gelände-Mesh sie zeichnet
// (gleiche Dreiecksaufteilung), damit die Figur nicht schwebt/einsinkt.
f32 terrainHeightAt(WorldData& world, f64 lat, f64 lon, bool* water = nullptr);

// Vegetation am Ort (nächster Rasterpunkt; ohne Vegetationsdaten aus dem Klima abgeleitet)
enum class Vegetation : u8;
Vegetation vegetationAt(const WorldData& world, f64 lat, f64 lon);

// Bodenfarbe (RGB 0..255) aus Vegetation/Klima, weich überblendet
glm::vec3 terrainColorAt(const WorldData& world, f64 lat, f64 lon);

class TerrainTile {
public:
    static constexpr i32 kCells = 60;          // Zellen pro Kante (1° bei 1')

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

    static bgfx::IndexBufferHandle sharedIndexBuffer();
    static void destroyShared();

private:
    TileKey m_key;
    std::vector<TerrainVertex> m_verts;
    bool m_built = false;
    bgfx::VertexBufferHandle m_vbh = BGFX_INVALID_HANDLE;
};

} // namespace wg
