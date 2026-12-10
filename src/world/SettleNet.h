#pragma once
#include "core/Types.h"
#include "terrain/TerrainTile.h"

#include <glm/glm.hpp>
#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

// ─────────────────────────────────────────────────────────────
//  SettleNet.h  –  echte Orte (Weiler, Dorf, Stadt, Großstadt)
//
//  Daten: settlements.bin im Release "settlement-data" (tools/settle_baker): nur Lage, Art und
//  Einwohnerzahl je Ort. Häuser und Ortsstraßen erzeugt das Spiel daraus selbst.
//  Kacheln zu 1° werden bei Bedarf per HTTP-Range geholt und im Benutzerordner abgelegt.
//  Daten © OpenStreetMap-Mitwirkende (ODbL), Overture Maps Foundation.
// ─────────────────────────────────────────────────────────────

namespace wg {

enum PlaceClass : u8 { PHamlet = 0, PVillage = 1, PTown = 2, PCity = 3, PMegacity = 4 };

struct Place {
    glm::vec2 pos;      // Weltmeter (x, z)
    f64 lat = 0, lon = 0;
    u8  cls = PVillage;
    u32 population = 0; // 0 = unbekannt
    u64 id = 0;         // aus der Lage (für Zufall und „schon geplant")
    std::string name;   // deutsch, sonst Landesname (ab Datenstand 2)
};

class SettleNet {
public:
    ~SettleNet();
    void start(const WorldOrigin& origin);
    void shutdown();
    // Hauptfaden: Kacheln um den Blickpunkt anfordern
    void update(f64 lat, f64 lon);
    // Orte in einem Umkreis (Weltmeter)
    void near(glm::vec2 p, f32 radius, std::vector<Place>& out) const;
    [[nodiscard]] int tilesReady() const { return m_ready.load(); }

private:
    struct Tile { std::vector<Place> places; };
    void loader();
    bool ensureIndex();
    static u64 tkey(i32 tx, i32 ty) { return ((u64)(u32)tx << 32) | (u32)ty; }

    WorldOrigin m_origin{};
    std::string m_root, m_dir, m_url;
    struct IndexEntry { u64 off; u32 size; };
    std::unordered_map<u64, IndexEntry> m_index;
    bool m_indexOk = false, m_indexFailed = false;
    u64  m_failT = 0;
    f32  m_tileDeg = 1.f, m_units = 1e4f;
    u32  m_ver = 1;

    mutable std::mutex m_tilesMutex;
    std::unordered_map<u64, std::shared_ptr<Tile>> m_tiles;

    std::mutex m_qMutex;
    std::condition_variable m_qCv;
    std::vector<u64> m_queue;
    std::unordered_map<u64, int> m_state;
    std::unordered_map<u64, u64> m_retryAt;
    std::thread m_thread;
    std::atomic<bool> m_quit{ false };
    std::atomic<int> m_ready{ 0 };
};

} // namespace wg
