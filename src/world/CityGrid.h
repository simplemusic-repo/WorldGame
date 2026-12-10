#pragma once
#include "core/Types.h"

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

// ─────────────────────────────────────────────────────────────
//  CityGrid.h  –  Bebauung der echten Städte (ab 20.000 Einwohnern)
//
//  Daten: citygrid.bin im Release "city-data" (tools/city_baker): je Zelle (1/1000° ≈ 110 m)
//  Bebauungsdichte, Stockwerke, typische Hausgröße und Gewerbeanteil. Das Spiel füllt damit die
//  Blöcke an den echten Straßen mit Häusern. Kacheln zu 1° werden bei Bedarf per HTTP-Range geholt.
//  Daten © OpenStreetMap-Mitwirkende (ODbL), Overture Maps Foundation.
// ─────────────────────────────────────────────────────────────

namespace wg {

struct CityCell {
    f32 density = 0.f;    // bebauter Flächenanteil 0 … 1
    f32 floors = 0.f;     // mittlere Stockwerke (0 = unbekannt)
    f32 footprint = 0.f;  // mittlere Grundfläche (m²)
    f32 industry = 0.f;   // Anteil Gewerbe/Industrie 0 … 1
};

class CityGrid {
public:
    ~CityGrid();
    void start();
    void shutdown();
    // Hauptfaden: Kacheln um den Blickpunkt anfordern
    void update(f64 lat, f64 lon);
    // Zelle an (Breite, Länge); false = keine Stadtbebauung bekannt
    bool sample(f64 lat, f64 lon, CityCell& out) const;
    // ist die Kachel an (Breite, Länge) schon geladen (oder gibt es dort keine)?
    [[nodiscard]] bool ready(f64 lat, f64 lon) const;
    // Daten (noch) nicht erreichbar (z. B. Release fehlt): Städte werden wie bisher gebaut
    [[nodiscard]] bool unavailable() const { return m_unavail.load(); }

private:
    struct Tile { std::unordered_map<u32, u32> cells; };
    void loader();
    bool ensureIndex();
    static u64 tkey(i32 tx, i32 ty) { return ((u64)(u32)tx << 32) | (u32)ty; }

    std::string m_root, m_dir, m_url;
    struct IndexEntry { u64 off; u32 size; };
    std::unordered_map<u64, IndexEntry> m_index;
    bool m_indexOk = false, m_indexFailed = false;
    u64  m_failT = 0;
    f32  m_tileDeg = 1.f;
    u32  m_cpd = 1000;

    mutable std::mutex m_tilesMutex;
    std::unordered_map<u64, std::shared_ptr<Tile>> m_tiles;

    mutable std::mutex m_qMutex;
    std::condition_variable m_qCv;
    std::vector<u64> m_queue;
    std::unordered_map<u64, int> m_state;
    std::unordered_map<u64, u64> m_retryAt;
    std::thread m_thread;
    std::atomic<bool> m_quit{ false };
    std::atomic<bool> m_unavail{ false };
};

} // namespace wg
