#pragma once
#include "core/Types.h"
#include "terrain/TerrainTile.h"
#include "vegetation/Grass.h"   // GrassVertex (gleiches Ecken-Format)

#include <bgfx/bgfx.h>
#include <glm/glm.hpp>
#include <unordered_map>

// ─────────────────────────────────────────────────────────────
//  Plants.h  –  gemalte Blumen, Kräuter und Grasbüschel
//
//  Bilder aus dem Tileset des Nutzers (assets/textures/plants.png,
//  8×8 Felder): je nach Landschaft Wiesenblumen und Kräuter, trockene
//  Büschel in Wüste/Steppe, Winterpflanzen im Schnee. Jede Pflanze sind
//  zwei gekreuzte Karten, die sanft im Wind schwingen. Verteilung in
//  Gruppen (hier eine Blumenwiese, dort fast nichts) – nie gleichmäßig.
// ─────────────────────────────────────────────────────────────

namespace wg {

class WorldData;

class PlantField {
public:
    static constexpr f32 kChunk  = 24.f;   // m
    static constexpr i32 kRadius = 3;      // ±72 m
    static constexpr f32 fadeEnd() { return kRadius * kChunk - 4.f; }

    ~PlantField();
    void release();
    void update(const glm::vec3& focus, WorldData& world, const WorldOrigin& origin);
    void draw(bgfx::ViewId view, bgfx::ProgramHandle program, bgfx::UniformHandle sampler, bgfx::TextureHandle atlas) const;
    f32 density = 1.f;   // Grafikeinstellung

private:
    struct Chunk {
        bgfx::VertexBufferHandle vb = BGFX_INVALID_HANDLE;
        bgfx::IndexBufferHandle  ib = BGFX_INVALID_HANDLE;
        glm::vec3 mn{ 0.f }, mx{ 0.f };
    };
    static i64 key(i32 cx, i32 cz) { return ((i64)cx << 32) ^ (u32)cz; }
    Chunk build(i32 cx, i32 cz, WorldData& world, const WorldOrigin& origin) const;
    void destroy(Chunk& c);
    std::unordered_map<i64, Chunk> m_chunks;
};

// Wasserflächen der kleinen Tümpel (siehe pondInCell): flache Scheiben mit
// dem normalen Wasser-Shader, der Rand verschwindet unter dem Ufer
class PondWater {
public:
    ~PondWater();
    void release();
    void update(const glm::vec3& focus, WorldData& world, const WorldOrigin& origin);
    void draw(bgfx::ViewId view, bgfx::ProgramHandle program) const;
private:
    struct Mesh { bgfx::VertexBufferHandle vb = BGFX_INVALID_HANDLE; bgfx::IndexBufferHandle ib = BGFX_INVALID_HANDLE; };
    std::unordered_map<i64, Mesh> m_ponds;   // je Zelle (leer = kein Tümpel)
    f64 m_lat0 = 1e9, m_lon0 = 1e9;
};

} // namespace wg
