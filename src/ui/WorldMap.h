#pragma once
#include <string>
#include <functional>
#include "core/Types.h"

#include <atomic>
#include <bgfx/bgfx.h>
#include <future>
#include <glm/glm.hpp>
#include <thread>
#include <vector>
#include <unordered_map>
#include <utility>

// ─────────────────────────────────────────────────────────────
//  WorldMap.h  –  Minikarte (oben rechts) und Weltkarte (Taste M)
//
//  Beide Bilder werden zur Laufzeit im Hintergrund aus den Weltdaten
//  gemalt (Vegetation, Wasser, Schnee, Schattierung) → 0 Byte extra.
//  Weltkarte als Kugel: herausgezoomt ein Globus, hineingezoomt eine
//  Landkarte, die nie endet (endlos drehbar, auch über die Pole).
//  Mausrad = weicher Zoom, Ziehen = Drehen,
//  Doppelklick = dorthin reisen (vorübergehende Testfunktion).
//  Beim Hineinzoomen wird der sichtbare Teil fein nachgemalt.
// ─────────────────────────────────────────────────────────────

namespace wg {

class WorldData;
class UiRenderer;
class Window;

class WorldMap {
public:
    ~WorldMap();
    void init(WorldData* world);
    // Stil wie das Spielmenü (Steinrahmen, Schild, Zahnräder) und der Ortsname oben an der Minikarte
    void setStyle(bgfx::TextureHandle panel, bgfx::TextureHandle plaque, bgfx::TextureHandle gear, class Font* title) {
        m_stPanel = panel; m_stPlaque = plaque; m_stGear = gear; m_stFont = title; }
    // Knopf und Leuchten des Menüs (Schließen-Knopf der Karte)
    void setButtonStyle(bgfx::TextureHandle button, bgfx::TextureHandle glow) { m_stButton = button; m_stGlow = glow; }
    // Flüsse aus den Flussdaten auf die Karte zeichnen: ruft je Segment im Ausschnitt fn(lat0, lon0, lat1, lon1, halbeBreiteM)
    std::function<void(f64 lat0, f64 lon0, f64 lat1, f64 lon1, const std::function<void(f64, f64, f64, f64, f32)>& fn)> riverSegments;
    // Mitte der großen Karte (zum Nachladen der Flussdaten dort)
    [[nodiscard]] glm::dvec2 viewCenter() const { return { m_cLat, m_cLon }; }
    [[nodiscard]] f64 viewSpanDeg() const { return 360.0 / m_zoom; }
    void setZoom(f64 z) { m_zoom = m_zoomTarget = z; }   // Test
    void setPlaceName(const std::string& name) { if (name != m_place) { m_placeNext = name; } }
    // Uhr unter der Minikarte (Ortszeit, z. B. "14:05")
    void setClock(const std::string& t) { m_clock = t; }
    // Draufsicht der geladenen Welt (Blöcke, Wasser, Bäume): Farbe an (Breite, Länge), falls dort schon gebaut
    std::function<bool(f64 lat, f64 lon, u32& rgba)> liveSample;
    void shutdown();

    // jedes Frame: fertige Bilder hochladen, Minikarte bei Bedarf neu malen
    void update(f64 playerLat, f64 playerLon, f32 dt);
    void resetMinimap() { m_miniValid = false; }

    // Mausrad über der Minikarte zoomt sie (und verbraucht das Rad)
    bool handleMinimapInput(Window& win, u32 sw, u32 sh, f64 lat, f64 lon, f64& outLat, f64& outLon);   // Rad = Zoom, Doppelklick = dorthin reisen (true)

    // mapAngle: Blickrichtung der Figur, 0 = Norden, im Uhrzeigersinn (rad)
    void drawMinimap(UiRenderer& ui, u32 sw, u32 sh, f64 lat, f64 lon, f32 mapAngle);
    // Höhlenkarte: unter der Erde zeigt die Minikarte nur die schon gesehenen Gänge
    void setCaveMap(bool on, const std::vector<glm::ivec2>* seen, f32 px, f32 pz) { m_caveOn = on; m_caveSeen = seen; m_cavePx = px; m_cavePz = pz; }

    [[nodiscard]] bool isOpen() const { return m_open; }
    void setOpen(bool open, f64 lat, f64 lon);
    [[nodiscard]] bool worldReady() const { return bgfx::isValid(m_worldTex); }
    // ganze Erde als Bild (plattkarte, RGBA, Zeile 0 = Norden) – z. B. für die Erdkugel beim Einloggen
    static std::vector<u32> paintWorld(WorldData* world, u32 w, u32 h) { return paint(world, 90.0, -180.0, -90.0, 180.0, w, h, false).px; }

    // Weltkarte: Eingaben verarbeiten; true = Reise zu outLat/outLon gewünscht
    bool handleInput(Window& win, u32 sw, u32 sh, f64& outLat, f64& outLon);
    void drawMap(UiRenderer& ui, u32 sw, u32 sh, f64 lat, f64 lon, f32 mapAngle);
    // Koordinate unter dem Mauszeiger (für die Infozeile)
    [[nodiscard]] glm::dvec2 cursorLatLon() const { return m_cursor; }
    // Ortssuche (Feld oben auf der großen Karte): Tippen sucht live, Auswahl reist dorthin
    void setSearch(class PlaceSearch* ps) { m_search = ps; }
    [[nodiscard]] bool searchActive() const { return m_open && m_searchOpen; }
    void closeSearch() { m_searchOpen = false; m_query.clear(); m_hits.clear(); m_hitsFor.clear(); }

private:
    struct Image {
        u32 w = 0, h = 0; std::vector<u32> px;
        f64 lat = 0, lon = 0;                        // Mitte
        f64 lat0 = 0, lon0 = 0, lat1 = 0, lon1 = 0;  // Ränder (oben links, unten rechts)
    };
    // fine = schön und detailliert (weiche Höhen, Grate, Küsten, Schnee); sonst schnell
    static Image paint(WorldData* world, f64 lat0, f64 lon0, f64 lat1, f64 lon1, u32 w, u32 h, bool fine);
    void mapRect(u32 sw, u32 sh, f32& x, f32& y, f32& w, f32& h) const;
    // Bildschirm ↔ Kugel (orthografisch); false = neben dem Globus / Rückseite
    bool screenToLatLon(f32 px, f32 py, f64& lat, f64& lon) const;
    bool latLonToScreen(f64 lat, f64 lon, f32& px, f32& py) const;
    [[nodiscard]] f64 unitPx() const;   // Pixel pro Erdradius
    void clampView();
    void requestDetail();

    WorldData* m_world = nullptr;

    std::future<Image> m_worldJob, m_miniJob;
    bgfx::TextureHandle m_worldTex = BGFX_INVALID_HANDLE, m_miniTex = BGFX_INVALID_HANDLE;
    bool m_miniValid = false, m_miniPending = false;
    f64  m_miniLat = 0, m_miniLon = 0;          // Mitte des aktuellen Minikarten-Bildes
    bgfx::TextureHandle m_stPanel = BGFX_INVALID_HANDLE, m_stPlaque = BGFX_INVALID_HANDLE, m_stGear = BGFX_INVALID_HANDLE;
    class Font* m_stFont = nullptr;
    std::string m_place, m_placeNext, m_clock;
    f32 m_placeA = 0.f;   // Einblendung des Ortsnamens
    f64 m_clockUi = 0.0;
    // Draufsicht aus der Blockwelt (über den gemalten Karten)
    struct Live { bgfx::TextureHandle tex = BGFX_INVALID_HANDLE; int n = 0; f64 lat0 = 0, lon0 = 0, lat1 = 0, lon1 = 0; f64 t = 0; bool any = false; };
    Live m_liveMini, m_liveMap;
    void paintLive(Live& lv, int n, f64 lat0, f64 lon0, f64 lat1, f64 lon1);
    void drawLive(UiRenderer& ui, const Live& lv, f32 x, f32 y, f32 w, f32 h, f64 vLon0, f64 vLat0, f64 vLon1, f64 vLat1) const;
    f64  m_clockLive = 0.0;
    f64  m_miniKm = 0.5;                       // angezeigter Ausschnitt (km)
    f64  m_miniKmTarget = 0.5;                 // Ziel beim weichen Zoomen
    f64  m_miniPaintKm = 0.0;                   // Ausschnitt des gemalten Bildes (km)
    f64  m_miniPendingKm = 0.0;
    void minimapRect(u32 sw, u32 sh, f32& x, f32& y, f32& size) const;

    bool m_open = false;
    f32  m_idleTile = 0.f;   // Takt fürs Vorausberechnen bei geschlossener Karte
    f64  m_zoom = 1.0, m_zoomTarget = 1.0, m_cLat = 0.0, m_cLon = 0.0;
    // Zoom um den Mauszeiger: dieser Punkt bleibt beim Zoomen unter dem Zeiger
    bool m_anchor = false;
    f32  m_anchorX = 0, m_anchorY = 0;
    f64  m_anchorLat = 0, m_anchorLon = 0;
    // aktuelles Kartenrechteck (für Umrechnungen)
    f32  m_rx = 0, m_ry = 0, m_rw = 1, m_rh = 1;
    // fein gemalter Ausschnitt (zwei Stufen: alt bleibt stehen, neu blendet ein)
    std::future<Image> m_detailJob;
    bgfx::TextureHandle m_detTex = BGFX_INVALID_HANDLE, m_detPrevTex = BGFX_INVALID_HANDLE;
    Image m_det, m_detPrev;   // nur Ränder (px leer)
    f32  m_detFade = 1.f;
    f32  m_stableTime = 0.f;
    f64  m_detZoom = 0.0;
    bgfx::ProgramHandle m_mapProgram = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle u_map = BGFX_INVALID_HANDLE, u_detail = BGFX_INVALID_HANDLE, s_detail = BGFX_INVALID_HANDLE;
    bool m_dragging = false;
    bgfx::TextureHandle m_stButton = BGFX_INVALID_HANDLE, m_stGlow = BGFX_INVALID_HANDLE;
    f32  m_closeHover = 0.f;   // Schließen-Knopf: weich vergrößert beim Überfahren
    bool m_closeHot = false;
    [[nodiscard]] glm::vec4 closeRect(u32 sw, u32 sh) const;

    // ── Kartenkacheln (wie bei Online-Karten): je Zoomstufe 256-px-Kacheln,
    // im Hintergrund vorausberechnet und zwischengespeichert → scharf sofort
    struct MapTile { bgfx::TextureHandle tex = BGFX_INVALID_HANDLE; u64 lastUse = 0; f32 fade = 0.f; };
    std::unordered_map<u64, MapTile> m_tiles;
    std::future<std::pair<u64, Image>> m_tileJob;
    u64 m_frame = 0;
    std::vector<u64> m_wanted;   // gewünschte Kacheln dieses Bildes (wichtigste zuerst)
    static u64 tileKey(int level, i64 tx, i64 ty);
    [[nodiscard]] int levelForZoom(f64 zoom) const;
    void wantView(f64 cLat, f64 cLon, f64 zoom, int levelOffset, bool centerOnly);
    void serviceTiles(f32 dt);
    f32  m_lastX = 0, m_lastY = 0;
    glm::dvec2 m_cursor{ 0.0 };
    // Ortssuche
    class PlaceSearch* m_search = nullptr;
    bool m_searchOpen = false;
    std::string m_query, m_hitsFor;
    struct Hit { std::string name; f64 lat, lon; u8 cls; u32 pop; };
    std::vector<Hit> m_hits;
    int  m_sel = 0;
    f64  m_caretT = 0.0;
    bool m_searchHover = false;   // Maus über Suchfeld/Liste: Karte nicht ziehen
    // Lage der Suchelemente am Bildschirm (für Klicks)
    void searchLayout(u32 sw, u32 sh, f32& bx, f32& by, f32& bw, f32& bh, f32& rowH) const;
    bool searchInput(Window& win, u32 sw, u32 sh, f64& outLat, f64& outLon);
    void drawSearch(UiRenderer& ui, u32 sw, u32 sh);
    bool m_caveOn = false; f32 m_caveFade = 0.f;
    const std::vector<glm::ivec2>* m_caveSeen = nullptr;
    f32 m_cavePx = 0.f, m_cavePz = 0.f;
};

} // namespace wg
