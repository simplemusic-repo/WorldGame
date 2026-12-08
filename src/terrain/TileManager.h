#pragma once
#include "TerrainTile.h"
#include "core/Types.h"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// ─────────────────────────────────────────────────────────────
//  TileManager.h  –  hält die Geländekacheln rund um die Kamera
//  Worker-Threads bauen Meshes, der Main-Thread lädt sie auf die GPU.
// ─────────────────────────────────────────────────────────────

namespace wg {

class WorldData;

struct TileManagerConfig {
    i32 radius      = 5;   // Kacheln (à 1°) in jede Richtung
    i32 workerCount = 2;
    i32 uploadsPerFrame = 6;
};

class TileManager {
public:
    ~TileManager();

    bool init(const TileManagerConfig& cfg, WorldData* world, const WorldOrigin& origin);
    void shutdown();

    // Main-Thread, jedes Frame
    void update(f64 camLat, f64 camLon);
    void uploadPending();
    void drawAll(bgfx::ProgramHandle program, bgfx::ViewId view);
    // nur Kacheln direkt um die Kamera (für die Nahbereichs-Ansicht)
    void drawNear(bgfx::ProgramHandle program, bgfx::ViewId view, f64 camLat, f64 camLon);
    // Wasserflächen (nach dem Gelände, durchsichtig)
    void drawWaterAll(bgfx::ProgramHandle program, bgfx::ViewId view);
    void drawWaterNear(bgfx::ProgramHandle program, bgfx::ViewId view, f64 camLat, f64 camLon);

    [[nodiscard]] i32 tilesReady()   const;
    [[nodiscard]] i32 tilesLoading() const;

private:
    void workerLoop();

    TileManagerConfig m_cfg;
    WorldData*        m_world = nullptr;
    WorldOrigin       m_origin;

    std::unordered_map<TileKey, std::shared_ptr<TerrainTile>, TileKeyHash> m_tiles;

    std::mutex              m_qMutex;
    std::condition_variable m_qCv;
    std::deque<std::shared_ptr<TerrainTile>> m_queue;   // zu bauen
    std::vector<std::shared_ptr<TerrainTile>> m_done;   // gebaut, noch nicht hochgeladen
    std::unordered_set<TileKey, TileKeyHash> m_wanted;  // aktuell gewünschte Kacheln

    std::vector<std::thread> m_workers;
    std::atomic<bool>        m_running{ false };
    std::atomic<i32>         m_inFlight{ 0 };
};

} // namespace wg
