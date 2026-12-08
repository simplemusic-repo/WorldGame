#include "TileManager.h"
#include "core/Log.h"
#include <algorithm>
#include <cmath>

namespace wg {

// ── Init / Shutdown ───────────────────────────────────────────

bool TileManager::init(const TileManagerConfig& cfg) {
    m_cfg = cfg;

    m_fetcher = new HeightmapFetcher(cfg.cacheDir + "/heightmaps");

    // Define vertex layout (must match TerrainVertex struct)
    m_vertexLayout.begin()
        .add(bgfx::Attrib::Position,  3, bgfx::AttribType::Float)
        .add(bgfx::Attrib::Normal,    3, bgfx::AttribType::Float)
        .add(bgfx::Attrib::TexCoord0, 2, bgfx::AttribType::Float)
        .add(bgfx::Attrib::TexCoord1, 1, bgfx::AttribType::Float)  // height
    .end();

    m_running.store(true);
    for (int i = 0; i < cfg.workerCount; ++i)
        m_workers.emplace_back(&TileManager::workerThread, this);

    WG_LOG_INFO("TileManager started  zoom=%d  radius=%d  workers=%d",
                cfg.zoomLevel, cfg.loadRadius, cfg.workerCount);
    return true;
}

void TileManager::shutdown() {
    m_running.store(false);
    m_queueCV.notify_all();
    for (auto& t : m_workers) if (t.joinable()) t.join();
    m_workers.clear();

    std::lock_guard<std::mutex> lk(m_tilesMutex);
    m_tiles.clear();

    delete m_fetcher;
    m_fetcher = nullptr;
    WG_LOG_INFO("TileManager shutdown");
}

TileManager::~TileManager() { shutdown(); }

// ── Per-frame update ──────────────────────────────────────────

TileCoord TileManager::worldPosToTile(const glm::vec3& pos) const {
    // Convert world-space metres to tile coord
    // TileCoord origin = tile(0,0) at world (0,0)
    int tx = (int)std::floor(pos.x / TerrainTile::TILE_WORLD_SIZE);
    int tz = (int)std::floor(pos.z / TerrainTile::TILE_WORLD_SIZE);
    return { m_cfg.zoomLevel, tx, tz };
}

void TileManager::update(const glm::vec3& cameraPos) {
    TileCoord center = worldPosToTile(cameraPos);

    // Only recalculate needed tiles when camera moves to a new tile
    if (center == m_lastCenterTile) return;
    m_lastCenterTile = center;

    int R = m_cfg.loadRadius;
    std::vector<TileCoord> needed;
    needed.reserve((2*R+1) * (2*R+1));

    for (int dz = -R; dz <= R; ++dz)
        for (int dx = -R; dx <= R; ++dx)
            needed.push_back({ center.zoom, center.x + dx, center.y + dz });

    // Queue tiles that aren't loaded or loading yet
    {
        std::lock_guard<std::mutex> lk(m_tilesMutex);
        std::lock_guard<std::mutex> qlk(m_queueMutex);

        for (const auto& tc : needed) {
            if (m_tiles.count(tc) == 0) {
                auto tile = std::make_shared<TerrainTile>(tc);
                m_tiles[tc] = tile;
                m_loadQueue.push(tc);
            }
        }
    }

    m_queueCV.notify_all();
    evictDistantTiles(center);
}

void TileManager::evictDistantTiles(const TileCoord& center) {
    std::lock_guard<std::mutex> lk(m_tilesMutex);

    int evictRadius = m_cfg.loadRadius + 2;
    std::vector<TileCoord> toEvict;

    for (auto& [tc, tile] : m_tiles) {
        int dx = std::abs(tc.x - center.x);
        int dz = std::abs(tc.y - center.y);
        if (dx > evictRadius || dz > evictRadius)
            toEvict.push_back(tc);
    }

    // Keep tile count under limit (evict furthest first)
    for (auto& tc : toEvict) {
        m_tiles[tc]->evict();
        m_tiles.erase(tc);
    }

    if (!toEvict.empty())
        WG_LOG_DEBUG("Evicted %zu tiles", toEvict.size());
}

// ── Worker thread (downloads + builds mesh) ───────────────────

void TileManager::workerThread() {
    while (m_running.load()) {
        TileCoord tc;
        {
            std::unique_lock<std::mutex> lk(m_queueMutex);
            m_queueCV.wait(lk, [this]{
                return !m_loadQueue.empty() || !m_running.load();
            });
            if (!m_running.load()) break;
            tc = m_loadQueue.front();
            m_loadQueue.pop();
        }

        // Find the tile object
        std::shared_ptr<TerrainTile> tile;
        {
            std::lock_guard<std::mutex> lk(m_tilesMutex);
            auto it = m_tiles.find(tc);
            if (it == m_tiles.end()) continue;
            tile = it->second;
        }

        if (tile->loadHeightmap(*m_fetcher)) {
            std::lock_guard<std::mutex> lk(m_uploadMutex);
            m_uploadQueue.push_back(tile);
        }
    }
}

// ── Main thread: GPU upload ───────────────────────────────────

void TileManager::uploadPendingTiles() {
    std::lock_guard<std::mutex> lk(m_uploadMutex);
    for (auto& tile : m_uploadQueue)
        tile->uploadToGPU(m_vertexLayout);
    m_uploadQueue.clear();
}

// ── Draw ──────────────────────────────────────────────────────

void TileManager::drawAll(bgfx::ProgramHandle shader, u16 viewId) {
    std::lock_guard<std::mutex> lk(m_tilesMutex);
    for (auto& [tc, tile] : m_tiles)
        tile->draw(shader, viewId);
}

// ── Stats ─────────────────────────────────────────────────────

int TileManager::tilesReady() const {
    std::lock_guard<std::mutex> lk(const_cast<std::mutex&>(m_tilesMutex));
    int n = 0;
    for (auto& [tc, t] : m_tiles)
        if (t->state() == TileState::Ready) ++n;
    return n;
}

int TileManager::tilesLoading() const {
    std::lock_guard<std::mutex> lk(const_cast<std::mutex&>(m_tilesMutex));
    int n = 0;
    for (auto& [tc, t] : m_tiles)
        if (t->state() == TileState::Loading) ++n;
    return n;
}

int TileManager::tilesPending() const {
    std::lock_guard<std::mutex> lk(const_cast<std::mutex&>(m_queueMutex));
    return (int)m_loadQueue.size();
}

} // namespace wg
