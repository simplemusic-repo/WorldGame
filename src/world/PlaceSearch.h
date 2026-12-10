#pragma once
#include "core/Types.h"

#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// ─────────────────────────────────────────────────────────────
//  PlaceSearch.h  –  Ortssuche für die große Karte
//
//  Liste aller Städte und größeren Dörfer der Welt (places_search.zst im Release
//  "settlement-data", einmal geladen und im Benutzerordner abgelegt). Gesucht wird
//  ohne Rücksicht auf Groß/klein, Umlaute (ä = ae …), ß = ss und Akzente.
// ─────────────────────────────────────────────────────────────

namespace wg {

struct PlaceHit {
    std::string name;
    f64 lat = 0, lon = 0;
    u8  cls = 1;
    u32 population = 0;
};

class PlaceSearch {
public:
    ~PlaceSearch();
    void start();                                   // lädt im Hintergrund
    [[nodiscard]] bool ready() const { return m_ready.load(); }
    // bis zu max Treffer: erst Namen, die mit der Eingabe beginnen (große Orte zuerst), dann solche, die sie enthalten
    std::vector<PlaceHit> find(const std::string& query, size_t max = 10) const;
    // zusätzliche Orte (z. B. kleine Orte aus geladenen Kacheln)
    void addLocal(const std::vector<PlaceHit>& extra);
    static std::string key(const std::string& utf8);  // Suchschlüssel

private:
    struct Entry { std::string key; PlaceHit hit; };
    void load();
    std::vector<Entry> m_list;      // nach Schlüssel sortiert
    std::vector<Entry> m_local;
    mutable std::mutex m_mutex;
    std::thread m_thread;
    std::atomic<bool> m_ready{ false };
};

} // namespace wg
