#pragma once
#include "core/Types.h"

#include <atomic>
#include <bgfx/bgfx.h>
#include <future>
#include <glm/glm.hpp>
#include <thread>
#include <vector>

// ─────────────────────────────────────────────────────────────
//  WorldMap.h  –  Minikarte (oben rechts) und Weltkarte (Taste M)
//
//  Beide Bilder werden zur Laufzeit im Hintergrund aus den Weltdaten
//  gemalt (Vegetation, Wasser, Schnee, Schattierung) → 0 Byte extra.
//  Weltkarte: Mausrad = Zoom, Ziehen = Verschieben,
//  Doppelklick = dorthin reisen (vorübergehende Testfunktion).
// ─────────────────────────────────────────────────────────────

namespace wg {

class WorldData;
class UiRenderer;
class Window;

class WorldMap {
public:
    ~WorldMap();
    void init(WorldData* world);
    void shutdown();

    // jedes Frame: fertige Bilder hochladen, Minikarte bei Bedarf neu malen
    void update(f64 playerLat, f64 playerLon);
    void resetMinimap() { m_miniValid = false; }

    // mapAngle: Blickrichtung der Figur, 0 = Norden, im Uhrzeigersinn (rad)
    void drawMinimap(UiRenderer& ui, u32 sw, u32 sh, f64 lat, f64 lon, f32 mapAngle);

    [[nodiscard]] bool isOpen() const { return m_open; }
    void setOpen(bool open, f64 lat, f64 lon);
    [[nodiscard]] bool worldReady() const { return bgfx::isValid(m_worldTex); }

    // Weltkarte: Eingaben verarbeiten; true = Reise zu outLat/outLon gewünscht
    bool handleInput(Window& win, u32 sw, u32 sh, f64& outLat, f64& outLon);
    void drawMap(UiRenderer& ui, u32 sw, u32 sh, f64 lat, f64 lon, f32 mapAngle);
    // Koordinate unter dem Mauszeiger (für die Infozeile)
    [[nodiscard]] glm::dvec2 cursorLatLon() const { return m_cursor; }

private:
    struct Image { u32 w = 0, h = 0; std::vector<u32> px; f64 lat = 0, lon = 0; };
    static Image paint(WorldData* world, f64 lat0, f64 lon0, f64 lat1, f64 lon1, u32 w, u32 h);
    void mapRect(u32 sw, u32 sh, f32& x, f32& y, f32& w, f32& h) const;
    void screenToLatLon(u32 sw, u32 sh, f32 px, f32 py, f64& lat, f64& lon) const;
    void clampView();

    WorldData* m_world = nullptr;

    std::future<Image> m_worldJob, m_miniJob;
    bgfx::TextureHandle m_worldTex = BGFX_INVALID_HANDLE, m_miniTex = BGFX_INVALID_HANDLE;
    bool m_miniValid = false, m_miniPending = false;
    f64  m_miniLat = 0, m_miniLon = 0;          // Mitte des aktuellen Minikarten-Bildes

    bool m_open = false;
    f64  m_zoom = 1.0, m_cLat = 0.0, m_cLon = 0.0;
    bool m_dragging = false;
    f32  m_lastX = 0, m_lastY = 0;
    glm::dvec2 m_cursor{ 0.0 };
};

} // namespace wg
