#pragma once
#include "core/Types.h"
#include "terrain/TerrainTile.h"

#include <glm/glm.hpp>
#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

// ─────────────────────────────────────────────────────────────
//  RoadNet.h  –  echtes Straßennetz und Schienen (Overture Maps / OpenStreetMap)
//
//  Daten: roads.bin im Release "road-data" (tools/road_baker). Das Spiel holt nur
//  die 1°-Kacheln um den Spieler (HTTP-Range), legt sie im Benutzerordner ab und
//  braucht sie danach nie wieder zu laden.
//
//  Beim Laden einer Kachel: Linien in Weltmeter umrechnen, alle ~6 m ein Punkt,
//  Höhe der Fahrbahn = Gelände geglättet (lange Fenster, begrenzte Steigung;
//  Autobahn und Bahn flacher). Über Wasser: Brücke auf der Linie zwischen den Ufern.
//  Straße und Schiene sind getrennte Netze (eigene Klassen) – ein Zug kennt nur Gleise.
//
//  Daten © OpenStreetMap-Mitwirkende (ODbL), Overture Maps Foundation.
// ─────────────────────────────────────────────────────────────

namespace wg {

class WorldData;

enum RoadClass : u8 {
    RMotorway = 0, RTrunk = 1, RPrimary = 2, RSecondary = 3, RTertiary = 4,
    RRail = 16, RNarrowGauge = 17, RLightRail = 18, RTram = 19, RSubway = 20, ROtherRail = 21,
};
constexpr u8 kRoadBridge = 32, kRoadTunnel = 64, kRoadLink = 128;
inline u8   roadClass(u8 t) { return t & 31; }
inline bool isRail(u8 t)    { return roadClass(t) >= 16; }

// halbe Breite der Fahrbahn bzw. des Schotterbetts (m)
inline f32 roadHalfWidth(u8 t) {
    switch (roadClass(t)) {
    case RMotorway:  return (t & kRoadLink) ? 2.5f : 7.5f;   // zwei Richtungsfahrbahnen + Mittelstreifen
    case RTrunk:     return (t & kRoadLink) ? 2.5f : 5.5f;
    case RPrimary:   return 3.5f;
    case RSecondary: return 3.0f;
    case RTertiary:  return 2.5f;
    case RTram:      return 1.0f;
    default:         return 1.5f;                             // Gleise: Schotterbett 3 m
    }
}

struct RoadSeg {
    glm::vec2 a, b;     // Weltmeter (x, z)
    f32 ha, hb;         // Höhe der Fahrbahnoberkante (m)
    u8  type;
};

class RoadNet {
public:
    ~RoadNet();
    void start(WorldData* world, const WorldOrigin& origin);
    void shutdown();

    // Hauptfaden: Kacheln um den Spieler anfordern
    void update(const glm::vec3& focus);
    // Hauptfaden: Gebiete (x0, z0, x1, z1) neu fertiger Kacheln – dort Blöcke neu bauen
    bool takeChanged(std::vector<glm::vec4>& areas);

    // beliebiger Faden: Teilstücke, die das Rechteck berühren (Weltmeter)
    void query(f32 x0, f32 z0, f32 x1, f32 z1, std::vector<RoadSeg>& out) const;

    [[nodiscard]] std::string status() const;

private:
    // eine Linie; das Höhenprofil (Teilstücke) entsteht erst, wenn die Linie gebraucht wird
    struct Line {
        u8 type = 0;
        glm::vec2 mn{ 0.f }, mx{ 0.f };
        std::vector<glm::vec2> pts;
        std::once_flag once;
        std::vector<RoadSeg> segs;
    };
    struct Tile {
        f32 x0, z0, x1, z1;
        std::vector<std::unique_ptr<Line>> lines;
        std::unordered_map<u64, std::vector<u32>> cells;   // 1-km-Raster → Linien
    };
    void buildProfile(Line& l) const;
    struct IndexEntry { u64 off; u32 size; };

    void loader();
    bool ensureIndex();
    bool fetchTile(i32 tx, i32 ty, std::vector<u8>& blob);
    std::shared_ptr<Tile> decodeTile(i32 tx, i32 ty, const std::vector<u8>& blob) const;

    static u64 tkey(i32 tx, i32 ty) { return ((u64)(u32)tx << 32) | (u32)ty; }

    WorldData*  m_world = nullptr;
    WorldOrigin m_origin{};
    std::string m_dir;                 // Zwischenspeicher im Benutzerordner
    std::string m_url;

    // Index der Datei
    bool  m_indexOk = false, m_indexFailed = false;
    f32   m_tileDeg = 1.f, m_unitsPerDeg = 5e4f;
    std::unordered_map<u64, IndexEntry> m_index;

    mutable std::shared_mutex m_tilesMutex;
    std::unordered_map<u64, std::shared_ptr<Tile>> m_tiles;

    std::mutex m_qMutex;
    std::condition_variable m_qCv;
    std::vector<u64> m_queue;                      // gewünschte Kacheln (nächste zuerst)
    std::unordered_map<u64, int> m_state;          // 1 angefordert, 2 fertig, 3 fehlt
    std::vector<glm::vec4> m_changed;
    std::thread m_thread;
    std::atomic<bool> m_quit{ false };
    std::atomic<int> m_ready{ 0 }, m_failed{ 0 };
    i32 m_lastTx = INT32_MIN, m_lastTy = INT32_MIN;
};

} // namespace wg
