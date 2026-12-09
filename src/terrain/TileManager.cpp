#include "renderer/Shaders.h"
#include "TileManager.h"
#include "renderer/Frustum.h"
#include "world/WorldData.h"
#include "core/Log.h"

#include <algorithm>
#include <cmath>

namespace wg {

TileManager::~TileManager() { shutdown(); }

bool TileManager::init(const TileManagerConfig& cfg, WorldData* world, const WorldOrigin& origin) {
    m_cfg = cfg;
    m_world = world;
    m_origin = origin;
    m_running = true;
    for (i32 i = 0; i < std::max(1, cfg.workerCount); ++i)
        m_workers.emplace_back([this] { workerLoop(); });
    return true;
}

void TileManager::shutdown() {
    if (!m_running.exchange(false)) return;
    m_qCv.notify_all();
    for (auto& t : m_workers) t.join();
    m_workers.clear();
    m_queue.clear();
    m_done.clear();
    m_tiles.clear();
    TerrainTile::destroyShared();
}

void TileManager::workerLoop() {
    while (true) {
        std::shared_ptr<TerrainTile> tile;
        {
            std::unique_lock<std::mutex> lk(m_qMutex);
            m_qCv.wait(lk, [this] { return !m_running || !m_queue.empty(); });
            if (!m_running) return;
            tile = m_queue.front();
            m_queue.pop_front();
            if (!m_wanted.count(tile->key())) continue;   // inzwischen unnötig
            ++m_inFlight;
        }
        tile->build(*m_world, m_origin);
        {
            std::lock_guard<std::mutex> lk(m_qMutex);
            m_done.push_back(tile);
            --m_inFlight;
        }
    }
}

void TileManager::update(f64 camLat, f64 camLon) {
    const f64 tileDeg = TerrainTile::kCells * m_world->info().cellDeg;
    const i32 cy = (i32)std::floor((90.0 - camLat) / tileDeg);
    const i32 cx = (i32)std::floor((camLon + 180.0) / tileDeg);
    const i32 maxTy = (i32)std::lround(180.0 / tileDeg) - 1;
    const i32 R = m_cfg.radius;

    // Gewünschte Kacheln, nach Entfernung sortiert (nah zuerst)
    std::vector<std::pair<i32, TileKey>> want;
    for (i32 dy = -R; dy <= R; ++dy)
        for (i32 dx = -R; dx <= R; ++dx) {
            const i32 ty = cy + dy;
            if (ty < 0 || ty > maxTy) continue;
            want.push_back({ dx * dx + dy * dy, TileKey{ ty, cx + dx } });
        }
    std::sort(want.begin(), want.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });

    std::lock_guard<std::mutex> lk(m_qMutex);
    m_wanted.clear();
    for (auto& w : want) m_wanted.insert(w.second);

    // Zu weit entfernte Kacheln freigeben
    for (auto it = m_tiles.begin(); it != m_tiles.end();) {
        if (!m_wanted.count(it->first)) it = m_tiles.erase(it);
        else ++it;
    }

    // Fehlende einreihen
    bool added = false;
    for (auto& w : want) {
        if (m_tiles.count(w.second)) continue;
        auto t = std::make_shared<TerrainTile>(w.second);
        m_tiles[w.second] = t;
        m_queue.push_back(t);
        added = true;
    }
    if (added) {
        // Warteschlange nach aktueller Entfernung ordnen
        std::stable_sort(m_queue.begin(), m_queue.end(), [&](const auto& a, const auto& b) {
            auto d = [&](const TileKey& k) {
                return (k.ty - cy) * (k.ty - cy) + (k.tx - cx) * (k.tx - cx);
            };
            return d(a->key()) < d(b->key());
        });
        m_qCv.notify_all();
    }
}

void TileManager::uploadPending() {
    std::vector<std::shared_ptr<TerrainTile>> ready;
    {
        std::lock_guard<std::mutex> lk(m_qMutex);
        const size_t n = std::min(m_done.size(), (size_t)m_cfg.uploadsPerFrame);
        ready.assign(m_done.begin(), m_done.begin() + (std::ptrdiff_t)n);
        m_done.erase(m_done.begin(), m_done.begin() + (std::ptrdiff_t)n);
    }
    for (auto& t : ready) {
        auto it = m_tiles.find(t->key());
        if (it != m_tiles.end() && it->second == t) t->upload();
    }
}

void TileManager::drawAll(bgfx::ProgramHandle program, bgfx::ViewId view) {
    const bgfx::IndexBufferHandle ibh = TerrainTile::sharedIndexBuffer();
    const u64 state = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_WRITE_Z
                    | BGFX_STATE_DEPTH_TEST_LESS | BGFX_STATE_MSAA;
    for (auto& [key, tile] : m_tiles) {
        if (!tile->uploaded()) continue;
        if (!cullFrustum().visible(tile->boundsMin, tile->boundsMax, 50.f)) continue;   // nicht im Bild
        bgfx::setVertexBuffer(0, tile->vbh());
        bgfx::setIndexBuffer(ibh);
        bgfx::setState(state);
        bindShadowMap();
        bindForestFloor();
        bgfx::submit(view, program);
    }
}

void TileManager::drawNear(bgfx::ProgramHandle program, bgfx::ViewId view, f64 camLat, f64 camLon) {
    const f64 tileDeg = TerrainTile::kCells * m_world->info().cellDeg;
    const i32 cy = (i32)std::floor((90.0 - camLat) / tileDeg);
    const i32 cx = (i32)std::floor((camLon + 180.0) / tileDeg);
    const bgfx::IndexBufferHandle ibh = TerrainTile::sharedIndexBuffer();
    const u64 state = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_WRITE_Z
                    | BGFX_STATE_DEPTH_TEST_LESS | BGFX_STATE_MSAA;
    for (i32 dy = -1; dy <= 1; ++dy)
        for (i32 dx = -1; dx <= 1; ++dx) {
            auto it = m_tiles.find(TileKey{ cy + dy, cx + dx });
            if (it == m_tiles.end() || !it->second->uploaded()) continue;
            if (!cullFrustum().visible(it->second->boundsMin, it->second->boundsMax, 50.f)) continue;
            bgfx::setVertexBuffer(0, it->second->vbh());
            bgfx::setIndexBuffer(ibh);
            bgfx::setState(state);
            bindShadowMap();
            bindForestFloor();
        bgfx::submit(view, program);
        }
}

namespace {
constexpr u64 kWaterState = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_DEPTH_TEST_LESS
                          | BGFX_STATE_BLEND_ALPHA | BGFX_STATE_MSAA;
}

void TileManager::drawWaterAll(bgfx::ProgramHandle program, bgfx::ViewId view) {
    const bgfx::IndexBufferHandle ibh = TerrainTile::sharedIndexBuffer();
    for (auto& [key, tile] : m_tiles) {
        if (!tile->uploaded() || !bgfx::isValid(tile->waterVbh())) continue;
        if (!cullFrustum().visible(tile->boundsMin, tile->boundsMax, 50.f)) continue;
        bgfx::setVertexBuffer(0, tile->waterVbh());
        bgfx::setIndexBuffer(ibh);
        bgfx::setState(kWaterState);
        bindShadowMap();
        bgfx::submit(view, program);
    }
}

void TileManager::drawWaterNear(bgfx::ProgramHandle program, bgfx::ViewId view, f64 camLat, f64 camLon) {
    const f64 tileDeg = TerrainTile::kCells * m_world->info().cellDeg;
    const i32 cy = (i32)std::floor((90.0 - camLat) / tileDeg);
    const i32 cx = (i32)std::floor((camLon + 180.0) / tileDeg);
    const bgfx::IndexBufferHandle ibh = TerrainTile::sharedIndexBuffer();
    for (i32 dy = -1; dy <= 1; ++dy)
        for (i32 dx = -1; dx <= 1; ++dx) {
            auto it = m_tiles.find(TileKey{ cy + dy, cx + dx });
            if (it == m_tiles.end() || !it->second->uploaded() || !bgfx::isValid(it->second->waterVbh())) continue;
            if (!cullFrustum().visible(it->second->boundsMin, it->second->boundsMax, 50.f)) continue;
            bgfx::setVertexBuffer(0, it->second->waterVbh());
            bgfx::setIndexBuffer(ibh);
            bgfx::setState(kWaterState);
            bindShadowMap();
        bgfx::submit(view, program);
        }
}

i32 TileManager::tilesReady() const {
    i32 n = 0;
    for (auto& [k, t] : m_tiles) n += t->uploaded() ? 1 : 0;
    return n;
}

i32 TileManager::tilesLoading() const {
    return (i32)m_tiles.size() - tilesReady();
}

} // namespace wg
