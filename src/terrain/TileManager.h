#pragma once
#include "TerrainTile.h"
#include "HeightmapFetcher.h"
#include "core/Types.h"
#include <glm/glm.hpp>
#include <unordered_map>
#include <queue>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <vector>
#include <memory>

// ─────────────────────────────────────────────────────────────
//  TileManager.h
//  Manages the streaming world:
//  • Determines which tiles are needed based on camera position
//  • Downloads/loads them asynchronously on worker threads
//  • Uploads ready tiles to GPU on main thread
//  • Evicts tiles that are too far away (LRU cache)
// ─────────────────────────────────────────────────────────────

namespace wg {

struct TileManagerConfig {
    int    zoomLevel    = 10;      // OSM zoom (10 ≈ 5km tiles)
    int    loadRadius   = 3;       // tiles around camera to load
    int    maxCached    = 64;      // max tiles in GPU memory
    int    workerCount  = 2;       // background download threads
    std::string cacheDir;          // path to disk cache
};

class TileManager {
public:
    TileManager() = default;
    ~TileManager();

    bool init(const TileManagerConfig& cfg);
    void shutdown();

    // Call each frame with current camera world position
    void update(const glm::vec3& cameraWorldPos);

    // Call on render thread after update(); uploads ready tiles to GPU
    void uploadPendingTiles();

    // Draw all ready tiles
    void drawAll(bgfx::ProgramHandle shader, u16 viewId);

    [[nodiscard]] int tilesReady()   const;
    [[nodiscard]] int tilesLoading() const;
    [[nodiscard]] int tilesPending() const;

private:
    void workerThread();
    void evictDistantTiles(const TileCoord& center);
    TileCoord worldPosToTile(const glm::vec3& pos) const;

    TileManagerConfig m_cfg;

    std::unordered_map<TileCoord, std::shared_ptr<TerrainTile>> m_tiles;
    std::mutex m_tilesMutex;

    // Queue of tiles waiting to be loaded on worker threads
    std::queue<TileCoord>   m_loadQueue;
    std::mutex              m_queueMutex;
    std::condition_variable m_queueCV;

    // Tiles that have been loaded on worker threads and await GPU upload
    std::vector<std::shared_ptr<TerrainTile>> m_uploadQueue;
    std::mutex m_uploadMutex;

    std::vector<std::thread> m_workers;
    std::atomic<bool>        m_running{ false };

    bgfx::VertexLayout m_vertexLayout;
    HeightmapFetcher*  m_fetcher = nullptr;

    TileCoord m_lastCenterTile{ -1, -1, -1 };
};

} // namespace wg
