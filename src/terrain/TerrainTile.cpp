#include "TerrainTile.h"
#include "core/Log.h"
#include <glm/gtc/type_ptr.hpp>
#include <algorithm>
#include <cmath>

namespace wg {

TerrainTile::TerrainTile(TileCoord coord) : m_coord(coord) {}

TerrainTile::~TerrainTile() { evict(); }

// ── Worker thread ─────────────────────────────────────────────

bool TerrainTile::loadHeightmap(HeightmapFetcher& fetcher) {
    m_state.store(TileState::Loading);
    if (!fetcher.fetch(m_coord, m_heightmap)) {
        m_state.store(TileState::Failed);
        return false;
    }
    buildMesh();
    // State stays Loading until uploadToGPU() is called on main thread
    return true;
}

// ── Mesh building (worker thread) ────────────────────────────

void TerrainTile::buildMesh() {
    const int N    = TILE_SIZE_VERTS;
    const float WS = TILE_WORLD_SIZE;

    // Tile origin in world space
    glm::vec3 origin{
        m_coord.x * WS,
        0.f,
        m_coord.y * WS
    };

    m_vertices.clear();
    m_vertices.reserve(N * N);
    m_indices.clear();
    m_indices.reserve((N-1) * (N-1) * 6);

    m_minH =  1e9f;
    m_maxH = -1e9f;

    // Build vertices
    for (int z = 0; z < N; ++z) {
        for (int x = 0; x < N; ++x) {
            float u = (float)x / (N - 1);
            float v = (float)z / (N - 1);
            float h = m_heightmap.sample(u, v);

            m_minH = std::min(m_minH, h);
            m_maxH = std::max(m_maxH, h);

            glm::vec3 normal = computeNormal(x, z);

            TerrainVertex vert{};
            vert.x = origin.x + u * WS;
            vert.y = h;
            vert.z = origin.z + v * WS;
            vert.nx = normal.x;
            vert.ny = normal.y;
            vert.nz = normal.z;
            vert.u  = u;
            vert.v  = v;
            vert.height = h;
            m_vertices.push_back(vert);
        }
    }

    // Build indices (two triangles per quad)
    for (int z = 0; z < N-1; ++z) {
        for (int x = 0; x < N-1; ++x) {
            u32 i00 =  z    * N + x;
            u32 i10 =  z    * N + (x+1);
            u32 i01 = (z+1) * N + x;
            u32 i11 = (z+1) * N + (x+1);
            m_indices.push_back(i00); m_indices.push_back(i01); m_indices.push_back(i10);
            m_indices.push_back(i10); m_indices.push_back(i01); m_indices.push_back(i11);
        }
    }

    // Bounding box
    bbMin = { origin.x,       m_minH, origin.z       };
    bbMax = { origin.x + WS,  m_maxH, origin.z + WS  };
    m_center = (bbMin + bbMax) * 0.5f;
}

glm::vec3 TerrainTile::computeNormal(int x, int z) const {
    const int N = TILE_SIZE_VERTS;
    const float WS = TILE_WORLD_SIZE;
    float stepU = 1.f / (N - 1);
    float stepV = 1.f / (N - 1);

    // Central differences with clamped neighbours
    int x0 = std::max(x-1, 0);
    int x1 = std::min(x+1, N-1);
    int z0 = std::max(z-1, 0);
    int z1 = std::min(z+1, N-1);

    float hL = m_heightmap.sample(x0 * stepU, z  * stepV);
    float hR = m_heightmap.sample(x1 * stepU, z  * stepV);
    float hD = m_heightmap.sample(x  * stepU, z0 * stepV);
    float hU = m_heightmap.sample(x  * stepU, z1 * stepV);

    float dx = WS * stepU * 2.f;
    float dz = WS * stepV * 2.f;

    return glm::normalize(glm::vec3{
        -(hR - hL) / dx,
        1.f,
        -(hU - hD) / dz
    });
}

// ── Main/Render thread ────────────────────────────────────────

bool TerrainTile::uploadToGPU(bgfx::VertexLayout& layout) {
    if (m_vertices.empty() || m_indices.empty()) return false;

    const bgfx::Memory* vMem = bgfx::copy(
        m_vertices.data(),
        (u32)(m_vertices.size() * sizeof(TerrainVertex)));

    const bgfx::Memory* iMem = bgfx::copy(
        m_indices.data(),
        (u32)(m_indices.size() * sizeof(u32)));

    m_vbh = bgfx::createVertexBuffer(vMem, layout);
    m_ibh = bgfx::createIndexBuffer(iMem, BGFX_BUFFER_INDEX32);

    if (!bgfx::isValid(m_vbh) || !bgfx::isValid(m_ibh)) {
        WG_LOG_ERROR("GPU upload failed for tile %s", m_coord.toString().c_str());
        m_state.store(TileState::Failed);
        return false;
    }

    // Free CPU copy
    m_vertices.clear(); m_vertices.shrink_to_fit();
    m_indices.clear();  m_indices.shrink_to_fit();
    m_heightmap.heights.clear(); m_heightmap.heights.shrink_to_fit();

    m_state.store(TileState::Ready);
    WG_LOG_DEBUG("Tile %s uploaded to GPU  h=[%.0f..%.0f]m",
                 m_coord.toString().c_str(), m_minH, m_maxH);
    return true;
}

void TerrainTile::draw(bgfx::ProgramHandle shader, u16 viewId) {
    if (m_state.load() != TileState::Ready) return;

    bgfx::setVertexBuffer(0, m_vbh);
    bgfx::setIndexBuffer(m_ibh);
    bgfx::setState(BGFX_STATE_DEFAULT);
    bgfx::submit(viewId, shader);
}

void TerrainTile::evict() {
    if (bgfx::isValid(m_vbh)) { bgfx::destroy(m_vbh); m_vbh = BGFX_INVALID_HANDLE; }
    if (bgfx::isValid(m_ibh)) { bgfx::destroy(m_ibh); m_ibh = BGFX_INVALID_HANDLE; }
    m_state.store(TileState::Evicted);
}

} // namespace wg
