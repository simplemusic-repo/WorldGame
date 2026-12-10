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
//  RiverNet.h  –  echte Flüsse (ab ~1000 km² Einzugsgebiet)
//
//  rivers.bin (Release "river-data", tools/river_baker): je 1°-Kachel
//  die Flusslinien, talwärts gerichtet, mit Breite, Tiefe und einem
//  Wasserspiegel je Punkt, der nie flussabwärts steigt. Kacheln werden
//  bei Bedarf per HTTP-Range geholt (wie die Küsten).
//  Daten: RiverATLAS v1.0 (HydroATLAS, Linke et al. 2019), CC-BY 4.0.
// ─────────────────────────────────────────────────────────────

namespace wg {

class RiverNet {
public:
    struct Hit {
        f32 dist = 1e9f;     // Abstand zur Flussmitte (m)
        f32 halfW = 0.f;     // halbe Breite (m)
        f32 depth = 0.f;     // Tiefe in der Mitte (m)
        f32 level = 0.f;     // Wasserspiegel (echte Meter über NN)
        f32 dirE = 0.f, dirN = 0.f;   // Fließrichtung (Einheitsvektor Ost/Nord)
        f32 speed = 0.f;     // Fließtempo fürs Wasserbild (m/s)
    };
    ~RiverNet();
    void start();
    void shutdown();
    void update(f64 lat, f64 lon);
    // nächster Fluss, in dessen Tal (Breite + reach) dieser Punkt liegt
    bool sample(f64 lat, f64 lon, f32 reach, Hit& out) const;
    [[nodiscard]] u32 version() const { return m_version.load(); }
    // alle geladenen Flussstücke im Ausschnitt (für die Karte): fn(lat0, lon0, lat1, lon1, halbeBreiteM)
    template <class Fn> void forEachSegment(f64 latS, f64 lonW, f64 latN, f64 lonE, Fn&& fn) const {
        std::vector<std::shared_ptr<Tile>> ts;
        {
            std::lock_guard<std::mutex> lk(m_tilesMutex);
            for (const auto& [k, t] : m_tiles)
                if (t && !t->lines.empty() && t->tx + 1 >= lonW && t->tx <= lonE && t->ty + 1 >= latS && t->ty <= latN) ts.push_back(t);
        }
        for (const auto& t : ts)
            for (const Line& L : t->lines)
                for (u32 k = 0; k + 1 < L.count; ++k) {
                    const u32 a = L.first + k;
                    if (std::max(t->lon[a], t->lon[a + 1]) < lonW || std::min(t->lon[a], t->lon[a + 1]) > lonE ||
                        std::max(t->lat[a], t->lat[a + 1]) < latS || std::min(t->lat[a], t->lat[a + 1]) > latN) continue;
                    fn(t->lat[a], t->lon[a], t->lat[a + 1], t->lon[a + 1], L.halfW);
                }
    }

    static constexpr f32 kMaxReach = 190.f;   // weiteste Talflanke neben dem Fluss (m)

private:
    struct Line { f32 halfW, depth, speed; u32 first, count; };
    struct Tile {
        std::vector<Line> lines;
        std::vector<f64> lon, lat;     // Punkte aller Linien hintereinander
        std::vector<f32> lv;
        static constexpr i32 G = 64;   // Raster für die Suche (je Grad)
        std::vector<std::vector<u32>> grid;   // je Zelle: Segmente (Linie << 16 | Punkt)
        i32 tx = 0, ty = 0;
    };
    void loader();
    bool ensureIndex();
    bool parse(Tile& t, const std::vector<u8>& raw) const;
    static u64 tkey(i32 tx, i32 ty) { return ((u64)(u32)tx << 32) | (u32)ty; }

    std::string m_root, m_dir, m_url;
    struct IndexEntry { u64 off; u32 size; };
    std::unordered_map<u64, IndexEntry> m_index;
    bool m_indexOk = false, m_indexFailed = false;
    u64  m_failT = 0;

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
