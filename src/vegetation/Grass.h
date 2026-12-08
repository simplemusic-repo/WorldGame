#pragma once
#include "core/Types.h"
#include "terrain/TerrainTile.h"

#include <bgfx/bgfx.h>
#include <glm/glm.hpp>
#include <unordered_map>

// ─────────────────────────────────────────────────────────────
//  Grass.h  –  wogendes Gras rund um die Spielfigur
//
//  Das Gras wird in Stücken (12 × 12 m) um die Figur erzeugt. Dichte,
//  Höhe und Farbe richten sich nach der natürlichen Vegetation
//  (üppig im Grasland, spärlich in Steppe/Nadelwald, nichts in Wüste,
//  Eis oder Wasser). Position und Form jedes Halms ergeben sich nur aus
//  dem Ort → derselbe Ort sieht immer gleich aus, 0 Byte Speicher.
//  Der Wind wird im Shader berechnet (vs_grass.sc).
// ─────────────────────────────────────────────────────────────

namespace wg {

class WorldData;

struct GrassVertex {
    f32 bx, by, bz;      // Fußpunkt des Halms
    f32 ox, oy, oz;      // Versatz dieses Punkts
    u32 abgr;
    f32 tip, seed;

    static bgfx::VertexLayout layout;
    static void initLayout();
};

class GrassField {
public:
    static constexpr f32 kChunk  = 12.f;   // m
    static constexpr i32 kRadius = 3;      // Stücke in jede Richtung (±42 m)

    ~GrassField();
    void release();   // vor dem Abschalten der Grafik / beim Ortswechsel

    void update(const glm::vec3& focus, WorldData& world, const WorldOrigin& origin);
    void draw(bgfx::ViewId view, bgfx::ProgramHandle program) const;

    [[nodiscard]] i32 chunkCount() const { return (i32)m_chunks.size(); }
    [[nodiscard]] u32 bladeCount() const { return m_blades; }

private:
    struct Chunk {
        bgfx::VertexBufferHandle vb = BGFX_INVALID_HANDLE;
        bgfx::IndexBufferHandle  ib = BGFX_INVALID_HANDLE;
        u32 blades = 0;
    };
    static i64 key(i32 cx, i32 cz) { return ((i64)cx << 32) ^ (u32)cz; }
    Chunk build(i32 cx, i32 cz, WorldData& world, const WorldOrigin& origin) const;

    std::unordered_map<i64, Chunk> m_chunks;
    u32 m_blades = 0;
};

} // namespace wg
