#include "WorldMap.h"
#include "UiRenderer.h"
#include "core/Window.h"
#include "terrain/TerrainTile.h"
#include "world/WorldData.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace wg {

namespace {

constexpr u32 kWorldW = 4096, kWorldH = 2048;   // Weltkarte
constexpr u32 kMiniPx = 256;                     // Minikarte (Pixel)
constexpr f64 kMiniKm = 24.0;                    // Minikarte: Ausschnitt in km

template <typename T>
bool ready(const std::future<T>& f) {
    return f.valid() && f.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

u32 rgba(glm::vec3 c) {
    auto b = [](f32 v) { return (u32)std::clamp(v, 0.f, 255.f); };
    return 0xFF000000u | b(c.b) << 16 | b(c.g) << 8 | b(c.r);
}

f32 snowLine(f64 alat) {
    const f64 a[] = { 0, 30, 45, 60, 70, 90 }, h[] = { 5000, 4600, 2900, 1500, 300, -100 };
    for (int i = 0; i < 5; ++i)
        if (alat <= a[i + 1]) return (f32)(h[i] + (h[i + 1] - h[i]) * (alat - a[i]) / (a[i + 1] - a[i]));
    return -100.f;
}

} // namespace

WorldMap::~WorldMap() { shutdown(); }

void WorldMap::init(WorldData* world) {
    m_world = world;
    // Weltkarte einmalig im Hintergrund malen
    m_worldJob = std::async(std::launch::async, [world] {
        return paint(world, 90.0, -180.0, -90.0, 180.0, kWorldW, kWorldH);
    });
}

void WorldMap::shutdown() {
    if (m_worldJob.valid()) m_worldJob.wait();
    if (m_miniJob.valid())  m_miniJob.wait();
    if (bgfx::isValid(m_worldTex)) bgfx::destroy(m_worldTex);
    if (bgfx::isValid(m_miniTex))  bgfx::destroy(m_miniTex);
    m_worldTex = m_miniTex = BGFX_INVALID_HANDLE;
}

WorldMap::Image WorldMap::paint(WorldData* world, f64 lat0, f64 lon0, f64 lat1, f64 lon1, u32 w, u32 h) {
    Image img;
    img.w = w; img.h = h;
    img.px.resize((size_t)w * h);
    img.lat = (lat0 + lat1) * 0.5; img.lon = (lon0 + lon1) * 0.5;
    std::vector<f32> hgt((size_t)w * h);
    std::vector<u8>  wat((size_t)w * h);
    const f64 dlat = (lat1 - lat0) / h, dlon = (lon1 - lon0) / w;

    for (u32 j = 0; j < h; ++j) {
        const f64 lat = lat0 + (j + 0.5) * dlat;
        for (u32 i = 0; i < w; ++i) {
            const f64 lon = lon0 + (i + 0.5) * dlon;
            bool water = false;
            hgt[(size_t)j * w + i] = terrainHeightAt(*world, lat, lon, &water);
            wat[(size_t)j * w + i] = water;
        }
    }
    // Pixelgröße in Metern (für die Schattierung)
    const f64 mY = std::abs(dlat) * 111320.0;
    for (u32 j = 0; j < h; ++j) {
        const f64 lat = lat0 + (j + 0.5) * dlat;
        const f64 mX = std::max(std::abs(dlon) * 111320.0 * std::cos(lat * 3.14159265 / 180.0), 1.0);
        for (u32 i = 0; i < w; ++i) {
            const size_t k = (size_t)j * w + i;
            const f64 lon = lon0 + (i + 0.5) * dlon;
            glm::vec3 c;
            if (wat[k]) {
                c = hgt[k] == 0.f ? glm::vec3(40, 112, 176) : glm::vec3(74, 152, 212);
            } else {
                c = terrainColorAt(*world, lat, lon);
                if (hgt[k] > snowLine(std::abs(lat))) c = glm::vec3(240, 244, 248);
                // Schattierung: Licht von Nordwest, leicht überzeichnet
                const u32 il = i > 0 ? i - 1 : i, ir = i + 1 < w ? i + 1 : i;
                const u32 ju = j > 0 ? j - 1 : j, jd = j + 1 < h ? j + 1 : j;
                const f32 gx = (f32)((hgt[(size_t)j * w + ir] - hgt[(size_t)j * w + il]) / (2.0 * mX));
                const f32 gy = (f32)((hgt[(size_t)jd * w + i] - hgt[(size_t)ju * w + i]) / (2.0 * mY));
                const f32 shade = std::clamp(1.0f + (-gx - gy) * 4.0f, 0.6f, 1.35f);
                c *= shade;
            }
            img.px[k] = rgba(c);
        }
    }
    return img;
}

void WorldMap::update(f64 lat, f64 lon) {
    if (ready(m_worldJob)) {
        Image img = m_worldJob.get();
        m_worldTex = bgfx::createTexture2D((u16)img.w, (u16)img.h, false, 1, bgfx::TextureFormat::RGBA8,
                                           BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP,
                                           bgfx::copy(img.px.data(), (u32)(img.px.size() * 4)));
    }
    if (ready(m_miniJob)) {
        Image img = m_miniJob.get();
        if (bgfx::isValid(m_miniTex)) bgfx::destroy(m_miniTex);
        m_miniTex = bgfx::createTexture2D((u16)img.w, (u16)img.h, false, 1, bgfx::TextureFormat::RGBA8,
                                          BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP,
                                          bgfx::copy(img.px.data(), (u32)(img.px.size() * 4)));
        m_miniLat = img.lat; m_miniLon = img.lon;
        m_miniValid = true;
        m_miniPending = false;
    }
    // Minikarte neu malen, wenn die Figur sich vom Bildmittelpunkt entfernt hat
    const f64 kmLat = 111.32, kmLon = 111.32 * std::max(std::cos(lat * 3.14159265 / 180.0), 0.05);
    const f64 off = std::max(std::abs(lat - m_miniLat) * kmLat, std::abs(lon - m_miniLon) * kmLon);
    if (!m_miniPending && (!m_miniValid || off > kMiniKm * 0.2)) {
        const f64 hl = kMiniKm * 0.5 / kmLat, hw = kMiniKm * 0.5 / kmLon;
        WorldData* w = m_world;
        m_miniJob = std::async(std::launch::async, [=] {
            return paint(w, lat + hl, lon - hw, lat - hl, lon + hw, kMiniPx, kMiniPx);
        });
        m_miniPending = true;
    }
}

void WorldMap::drawMinimap(UiRenderer& ui, u32 sw, u32 sh, f64 lat, f64 lon, f32 ang) {
    const f32 s = (f32)sh / 1080.f;
    const f32 size = 230.f * s, m = 18.f * s;
    const f32 x = (f32)sw - size - m, y = m;
    ui.rect(x - 4 * s, y - 4 * s, size + 8 * s, size + 8 * s, { 0.30f, 0.22f, 0.14f, 0.95f });   // Holzrahmen
    ui.rect(x - 2 * s, y - 2 * s, size + 4 * s, size + 4 * s, { 0.92f, 0.78f, 0.45f, 1.0f });    // Goldkante
    if (m_miniValid) {
        // Ausschnitt so verschieben, dass die Figur in der Mitte bleibt
        const f64 kmLon = 111.32 * std::max(std::cos(m_miniLat * 3.14159265 / 180.0), 0.05);
        const f32 du = (f32)((lon - m_miniLon) * kmLon / kMiniKm);
        const f32 dv = (f32)(-(lat - m_miniLat) * 111.32 / kMiniKm);
        const f32 half = 0.5f / 1.25f;   // etwas hineingezoomt, damit beim Verschieben kein Rand sichtbar wird
        ui.rect(x, y, size, size, { 1, 1, 1, 1 }, m_miniTex,
                { 0.5f + du - half, 0.5f + dv - half }, { 0.5f + du + half, 0.5f + dv + half });
    } else {
        ui.rect(x, y, size, size, { 0.25f, 0.45f, 0.30f, 1.f });
    }
    ui.arrow({ x + size * 0.5f, y + size * 0.5f }, ang, 9.f * s, { 1.f, 0.92f, 0.4f, 1 }, { 0.15f, 0.1f, 0.05f, 1 });
    // Norden-Markierung
    ui.triangle({ x + size * 0.5f, y + 4 * s }, { x + size * 0.5f - 6 * s, y + 14 * s },
                { x + size * 0.5f + 6 * s, y + 14 * s }, { 0.85f, 0.2f, 0.15f, 1 });
}

void WorldMap::setOpen(bool open, f64 lat, f64 lon) {
    m_open = open;
    m_dragging = false;
    if (open) { m_zoom = 4.0; m_cLat = lat; m_cLon = lon; clampView(); }
}

void WorldMap::mapRect(u32 sw, u32 sh, f32& x, f32& y, f32& w, f32& h) const {
    // mittig, halbe Bildschirmbreite
    w = (f32)sw * 0.5f;
    h = w * 0.5f;
    if (h > (f32)sh * 0.5f) { h = (f32)sh * 0.5f; w = h * 2.f; }
    x = ((f32)sw - w) * 0.5f;
    y = ((f32)sh - h) * 0.5f;
}

void WorldMap::clampView() {
    m_zoom = std::clamp(m_zoom, 1.0, 96.0);
    const f64 hl = 90.0 / m_zoom, hw = 180.0 / m_zoom;
    m_cLat = std::clamp(m_cLat, -90.0 + hl, 90.0 - hl);
    m_cLon = std::clamp(m_cLon, -180.0 + hw, 180.0 - hw);
}

void WorldMap::screenToLatLon(u32 sw, u32 sh, f32 px, f32 py, f64& lat, f64& lon) const {
    f32 x, y, w, h;
    mapRect(sw, sh, x, y, w, h);
    const f64 fx = (px - x) / w, fy = (py - y) / h;
    lon = m_cLon + (fx - 0.5) * 360.0 / m_zoom;
    lat = m_cLat - (fy - 0.5) * 180.0 / m_zoom;
}

bool WorldMap::handleInput(Window& win, u32 sw, u32 sh, f64& outLat, f64& outLon) {
    f32 mx, my;
    win.mousePosPixels(mx, my);
    f64 lat, lon;
    screenToLatLon(sw, sh, mx, my, lat, lon);
    m_cursor = { lat, lon };

    // Zoom um den Mauszeiger herum
    if (win.mouseWheel() != 0.f) {
        m_zoom *= std::pow(1.25, (f64)win.mouseWheel());
        clampView();
        f64 lat2, lon2;
        screenToLatLon(sw, sh, mx, my, lat2, lon2);
        m_cLat += lat - lat2; m_cLon += lon - lon2;
        clampView();
    }
    // Verschieben mit gedrückter linker Maustaste
    const bool down = win.mouseButtonDown(SDL_BUTTON_LEFT);
    if (down && m_dragging) {
        f32 x, y, w, h;
        mapRect(sw, sh, x, y, w, h);
        m_cLon -= (mx - m_lastX) / w * 360.0 / m_zoom;
        m_cLat += (my - m_lastY) / h * 180.0 / m_zoom;
        clampView();
    }
    m_dragging = down;
    m_lastX = mx; m_lastY = my;
    i32 dx, dy;
    win.mouseRelMotion(dx, dy);   // Bewegung verbrauchen

    if (win.doubleClicked()) {
        f32 x, y, w, h;
        mapRect(sw, sh, x, y, w, h);
        if (mx >= x && mx <= x + w && my >= y && my <= y + h) {
            outLat = std::clamp(lat, -89.0, 89.0);
            outLon = lon;
            return true;
        }
    }
    return false;
}

void WorldMap::drawMap(UiRenderer& ui, u32 sw, u32 sh, f64 lat, f64 lon, f32 ang) {
    ui.rect(0, 0, (f32)sw, (f32)sh, { 0.05f, 0.07f, 0.09f, 0.45f });   // leicht abdunkeln
    f32 x, y, w, h;
    mapRect(sw, sh, x, y, w, h);
    const f32 s = (f32)sh / 1080.f;
    ui.rect(x - 6 * s, y - 6 * s, w + 12 * s, h + 12 * s, { 0.30f, 0.22f, 0.14f, 1 });
    ui.rect(x - 3 * s, y - 3 * s, w + 6 * s, h + 6 * s, { 0.92f, 0.78f, 0.45f, 1 });
    if (worldReady()) {
        const f64 u0 = (m_cLon - 180.0 / m_zoom + 180.0) / 360.0;
        const f64 v0 = (90.0 - (m_cLat + 90.0 / m_zoom)) / 180.0;
        ui.rect(x, y, w, h, { 1, 1, 1, 1 }, m_worldTex,
                { (f32)u0, (f32)v0 }, { (f32)(u0 + 1.0 / m_zoom), (f32)(v0 + 1.0 / m_zoom) });
    } else {
        ui.rect(x, y, w, h, { 0.16f, 0.36f, 0.55f, 1 });
    }
    // Figur auf der Karte
    const f32 px = x + (f32)((lon - m_cLon) / (360.0 / m_zoom) + 0.5) * w;
    const f32 py = y + (f32)(-(lat - m_cLat) / (180.0 / m_zoom) + 0.5) * h;
    if (px >= x && px <= x + w && py >= y && py <= y + h)
        ui.arrow({ px, py }, ang, 10.f * s, { 1.f, 0.92f, 0.4f, 1 }, { 0.15f, 0.1f, 0.05f, 1 });
}

} // namespace wg
