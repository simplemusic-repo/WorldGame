#pragma once
#include "TileCoord.h"
#include "HeightmapFetcher.h"
#include "core/Types.h"
#include <bgfx/bgfx.h>
#include <glm/glm.hpp>
#include <atomic>

// ─────────────────────────────────────────────────────────────
//  TerrainTile.h
//  One tile = one chunk of the world mesh (e.g. ~5km x 5km)
//  LOD: 0 = highest detail near player, 3 = distant silhouette
// ─────────────────────────────────────────────────────────────

namespace wg {

enum class TileState {
    Pending,    // queued for download
    Loading,    // being fetched on worker thread
    Ready,      // GPU buffers uploaded, ready to draw
    Failed,     // download or GPU upload failed
    Evicted     // removed from GPU memory
};

struct TerrainVertex {
    float x, y, z;         // world position
    float nx, ny, nz;      // normal (for lighting)
    float u, v;            // UV (for biome texture)
    float height;          // raw height in metres (passed to shader)
};

class TerrainTile {
public:
    explicit TerrainTile(TileCoord coord);
    ~TerrainTile();

    // Called on worker thread: downloads/loads heightmap data
    bool loadHeightmap(HeightmapFetcher& fetcher);

    // Called on main/render thread: builds and uploads GPU buffers
    bool uploadToGPU(bgfx::VertexLayout& layout);

    // Called each frame if state == Ready
    void draw(bgfx::ProgramHandle shader, u16 viewId);

    void evict();   // free GPU memory

    [[nodiscard]] TileState          state()    const { return m_state.load(); }
    [[nodiscard]] const TileCoord&   coord()    const { return m_coord; }
    [[nodiscard]] glm::vec3          center()   const { return m_center; }
    [[nodiscard]] float              minHeight()const { return m_minH; }
    [[nodiscard]] float              maxHeight()const { return m_maxH; }

    // World-space bounding box corners (for culling)
    glm::vec3 bbMin, bbMax;

    static constexpr int   TILE_SIZE_VERTS = 65;  // 64 quads per side
    static constexpr float TILE_WORLD_SIZE = 5000.f; // metres per tile

private:
    void buildMesh();
    glm::vec3 computeNormal(int x, int z) const;

    TileCoord             m_coord;
    HeightmapData         m_heightmap;
    std::vector<TerrainVertex> m_vertices;
    std::vector<u32>      m_indices;

    bgfx::VertexBufferHandle m_vbh = BGFX_INVALID_HANDLE;
    bgfx::IndexBufferHandle  m_ibh = BGFX_INVALID_HANDLE;

    glm::vec3   m_center{};
    float       m_minH = 0.f;
    float       m_maxH = 0.f;
    std::atomic<TileState> m_state{ TileState::Pending };
};

} // namespace wg
