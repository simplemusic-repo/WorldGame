#pragma once
#include "core/Types.h"
#include "terrain/TerrainTile.h"

#include <bgfx/bgfx.h>
#include <glm/glm.hpp>
#include <array>
#include <string>
#include <unordered_map>
#include <vector>

// ─────────────────────────────────────────────────────────────
//  Footpaths.h  –  Trampelpfade, die durch Laufen entstehen
//
//  Eine Abnutzungskarte mit 1-m-Feldern (je ein Byte: wie oft man drüber
//  gelaufen ist, bis 200). Wo oft gelaufen wird, weicht das Gras und der
//  Boden färbt sich – nach ~200 Überquerungen ein brauner Erdpfad.
//
//  Netzwerkfähig angelegt: die Karte ist in Kacheln (64 × 64 m) geteilt und
//  an die Erde gebunden (nicht an den Ursprung). Später zählt der Server,
//  schickt geänderte Kacheln an die Spieler; gezeichnet wird bei jedem selbst.
//  Zwei Ebenen: die laufende Woche und die dauerhafte Karte. Beim wöchentlichen
//  Welt-Reset (Energiewand) wandert die Woche in die dauerhafte Karte – über
//  Wochen werden aus Abkürzungen echte Wege. Ungenutzte dauerhafte Pfade
//  wachsen über lange Zeit langsam zu. Sichtbar ist beides zusammen.
//  Später: Kacheln mit Versionsnummer, der Server schickt nur geänderte.
// ─────────────────────────────────────────────────────────────

namespace wg {

class Footpaths {
public:
    static constexpr int kTile = 64;          // Felder je Kachelkante (1 m)
    static constexpr int kTex  = 256;         // Karte um die Figur (m)
    static constexpr u8  kFull = 200;         // so oft drüber → fertiger Pfad

    ~Footpaths();
    void release();

    // Figur ist hier (Erde): zählt jede Stelle nur einmal je Überquerung
    void step(f64 lat, f64 lon, f32 dt);
    // Karte für die Grafik um die Figur aktualisieren (bei Bedarf) und binden
    void update(const glm::vec3& focus, const WorldOrigin& origin, f32 dt);
    void bind() const;                        // Textur auf Stufe 11 (Gelände, Gras, Pflanzen)
    void invalidate() { m_texOrigin = glm::vec2(1e30f); }   // nach einer Reise (neuer Ursprung)
    [[nodiscard]] glm::vec4 rect() const;     // x0, z0, 1/Größe, an (für u_wearRect)

    // Wöchentlicher Reset: Woche → dauerhafte Karte, neue Woche beginnt leer.
    // mergeArea: dasselbe nur für ein Gebiet (die Energiewand fegt nach und nach)
    void newCycle(u32 cycle);
    void mergeArea(f64 lat0, f64 lon0, f64 lat1, f64 lon1);

    bool load();
    void save();
    [[nodiscard]] u32 cycle() const { return m_cycle; }

private:
    struct Tile {
        std::array<u8, kTile * kTile> week{};   // laufende Woche
        std::array<u8, kTile * kTile> perm{};   // dauerhaft (aus vergangenen Wochen)
        u32 version = 0;                        // für spätere Netzabgleiche
    };
    static void cellOf(f64 lat, f64 lon, i64& cx, i64& cz);
    static i64  tileKey(i64 tx, i64 tz) { return (tx << 32) ^ (tz & 0xFFFFFFFF); }
    [[nodiscard]] u8 countAt(i64 cx, i64 cz) const;
    void add(i64 cx, i64 cz);

    std::unordered_map<i64, Tile> m_tiles;
    u32 m_cycle = 1;
    bool m_dirty = false, m_texDirty = true;
    f32 m_saveTimer = 0.f, m_texTimer = 0.f, m_decayTimer = 0.f;
    std::array<i64, 24> m_recent{};          // zuletzt betretene Felder (nicht doppelt zählen)
    int m_recentPos = 0;

    bgfx::TextureHandle m_tex = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle m_sampler = BGFX_INVALID_HANDLE;
    glm::vec2 m_texOrigin{ 1e30f };
    std::vector<u8> m_texData;
};

} // namespace wg
