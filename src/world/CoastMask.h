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
//  CoastMask.h  –  feine Land-/Wasser-Karte an Küsten und Seen
//
//  Die Weltdaten kennen Wasser nur in Zellen von ~1,9 km; flache Küstenorte lägen sonst im Meer.
//  coastmask.bin (Release "coast-data", tools/coast_baker): Raster 1/360° (≈ 310 m) mit Land/Meer/See,
//  nur für 1°-Kacheln an Küsten und Seeufern. Kacheln werden bei Bedarf per HTTP-Range geholt.
//  Daten © OpenStreetMap-Mitwirkende (ODbL), Overture Maps Foundation.
// ─────────────────────────────────────────────────────────────

namespace wg {

class CoastMask {
public:
    enum : u8 { Land = 0, Sea = 1, Lake = 2 };
    ~CoastMask();
    void start();
    void shutdown();
    // Hauptfaden: Kacheln um den Blickpunkt anfordern
    void update(f64 lat, f64 lon);
    // false = hier keine feinen Daten (Weltdaten gelten). land = Anteil Land 0…1 (weich zwischen den Feldern),
    // water = Art des Wassers in der Nähe (Meer oder See)
    bool sample(f64 lat, f64 lon, f32& land, u8& water) const;
    // Kachel an (Breite, Länge) bekannt (geladen oder ohne Küste)?
    [[nodiscard]] bool ready(f64 lat, f64 lon) const;
    [[nodiscard]] u32 version() const { return m_version.load(); }   // steigt, wenn neue Kacheln geladen sind

private:
    struct Tile { std::vector<u8> px; };   // 2 Bit je Feld
    void loader();
    bool ensureIndex();
    static u64 tkey(i32 tx, i32 ty) { return ((u64)(u32)tx << 32) | (u32)ty; }
    u8 at(const Tile& t, i32 row, i32 col) const;

    std::string m_root, m_dir, m_url;
    struct IndexEntry { u64 off; u32 size; };
    std::unordered_map<u64, IndexEntry> m_index;
    bool m_indexOk = false, m_indexFailed = false;
    u64  m_failT = 0;
    f32  m_tileDeg = 1.f;
    u32  m_ppd = 360;

    mutable std::mutex m_tilesMutex;
    std::unordered_map<u64, std::shared_ptr<Tile>> m_tiles;

    mutable std::mutex m_qMutex;
    std::condition_variable m_qCv;
    std::vector<u64> m_queue;
    std::unordered_map<u64, int> m_state;
    std::unordered_map<u64, u64> m_retryAt;
    std::thread m_thread;
    std::atomic<bool> m_quit{ false };
    std::atomic<u32> m_version{ 0 };
};

} // namespace wg
