#include "WorldMap.h"
#include "UiRenderer.h"
#include "renderer/Shaders.h"
#include "core/Window.h"
#include "terrain/TerrainTile.h"
#include "terrain/DetailPatch.h"
#include "world/WorldData.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <unordered_map>
#include <atomic>
#include <functional>
#include <thread>

namespace wg {

namespace {

constexpr u32 kWorldW = 4096, kWorldH = 2048;   // Weltkarte
constexpr u32 kMiniPx = 512;                     // Minikarte (Pixel)

template <typename T>
bool ready(const std::future<T>& f) {
    return f.valid() && f.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

u32 rgba(glm::vec3 c) {
    auto b = [](f32 v) { return (u32)std::clamp(v, 0.f, 255.f); };
    return 0xFF000000u | b(c.b) << 16 | b(c.g) << 8 | b(c.r);
}

// Zeilen auf alle Rechenkerne verteilen (Karte malt dadurch um ein Vielfaches schneller)
void parallelRows(u32 h, const std::function<void(u32)>& fn) {
    const u32 n = std::clamp(std::thread::hardware_concurrency(), 1u, 16u);
    std::atomic<u32> next{ 0 };
    std::vector<std::thread> th;
    for (u32 t = 1; t < n; ++t)
        th.emplace_back([&] { for (u32 j; (j = next.fetch_add(1)) < h;) fn(j); });
    for (u32 j; (j = next.fetch_add(1)) < h;) fn(j);
    for (auto& x : th) x.join();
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
    m_mapProgram = createMapProgram();
    u_map    = bgfx::createUniform("u_map",    bgfx::UniformType::Vec4);
    u_detail = bgfx::createUniform("u_detail", bgfx::UniformType::Vec4);
    s_detail = bgfx::createUniform("s_detail", bgfx::UniformType::Sampler);
    // Weltkarte einmalig im Hintergrund malen
    m_worldJob = std::async(std::launch::async, [world] {
        return paint(world, 90.0, -180.0, -90.0, 180.0, kWorldW, kWorldH, false);
    });
}

void WorldMap::shutdown() {
    if (m_worldJob.valid()) m_worldJob.wait();
    if (m_miniJob.valid())  m_miniJob.wait();
    if (m_detailJob.valid()) m_detailJob.wait();
    for (auto* t : { &m_worldTex, &m_miniTex, &m_detTex, &m_detPrevTex })
        if (bgfx::isValid(*t)) { bgfx::destroy(*t); *t = BGFX_INVALID_HANDLE; }
    if (bgfx::isValid(m_mapProgram)) bgfx::destroy(m_mapProgram);
    for (auto* u : { &u_map, &u_detail, &s_detail })
        if (bgfx::isValid(*u)) { bgfx::destroy(*u); *u = BGFX_INVALID_HANDLE; }
    m_mapProgram = BGFX_INVALID_HANDLE;
}

WorldMap::Image WorldMap::paint(WorldData* world, f64 lat0, f64 lon0, f64 lat1, f64 lon1,
                                u32 w, u32 h, bool fine) {
    Image img;
    img.w = w; img.h = h;
    img.px.resize((size_t)w * h);
    img.lat = (lat0 + lat1) * 0.5; img.lon = (lon0 + lon1) * 0.5;
    img.lat0 = lat0; img.lon0 = lon0; img.lat1 = lat1; img.lon1 = lon1;
    const f64 dlat = (lat1 - lat0) / h, dlon = (lon1 - lon0) / w;
    const f64 mY = std::abs(dlat) * 111320.0;                   // Pixelgröße in Metern
    const f64 cosMid = std::max(std::cos(img.lat * 3.14159265 / 180.0), 0.05);

    std::vector<f32> hgt((size_t)w * h), depth((size_t)w * h, -1.f);
    std::vector<u8>  ocean((size_t)w * h, 0);
    const f64 cellDeg = world->info().cellDeg;

    // Rauschen (Meter-Koordinaten), nur Oktaven, die größer als ein Pixel sind
    auto fbm = [&](f64 x, f64 z, const f64* wl, const f32* amp, int n) {
        f32 sum = 0.f;
        for (int i = 0; i < n; ++i)
            if (wl[i] > mY * 2.5) sum += gradientNoise(x / wl[i] + i * 17.3, z / wl[i] - i * 9.1) * amp[i];
        return sum;
    };
    static const f64 kReliefWl[]  = { 3200, 1200, 450, 170, 65 };
    static const f32 kReliefAmp[] = { 1.0f, 0.5f, 0.24f, 0.11f, 0.05f };
    static const f64 kShoreWl[]   = { 2600, 900, 320, 110 };
    static const f32 kShoreAmp[]  = { 6.0f, 3.0f, 1.4f, 0.6f };

    parallelRows(h, [&](u32 j) {
        const f64 lat = lat0 + (j + 0.5) * dlat;
        std::unordered_map<i64, f32> levelCache;   // je Zeile (jeder Rechenkern hat seine eigene)
        for (u32 i = 0; i < w; ++i) {
            const f64 lon = lon0 + (i + 0.5) * dlon;
            const size_t k = (size_t)j * w + i;
            if (!fine) {   // schnell: Weltkarte im Überblick
                bool water = false;
                hgt[k] = terrainHeightAt(*world, lat, lon, &water);
                if (water) { depth[k] = 6.f; ocean[k] = hgt[k] + kWaterDepth == 0.f; }
                continue;
            }
            const f64 xm = lon * 111320.0 * cosMid, zm = lat * 111320.0;
            const f32 g = smoothHeightAt(*world, lat, lon);
            // Gebirge bekommen Grate und Täler, Flachland nur sanfte Wellen
            const f32 relief = 5.f + std::max(g, 0.f) * 0.05f;
            hgt[k] = g + fbm(xm, zm, kReliefWl, kReliefAmp, 5) * relief;

            const i64 r = (i64)std::floor((90.0 - lat) / cellDeg), c = (i64)std::floor((lon + 180.0) / cellDeg);
            const i64 key = (r << 32) ^ (c & 0xFFFFFFFF);
            auto it = levelCache.find(key);
            const f32 level = it != levelCache.end() ? it->second
                            : (levelCache[key] = waterLevelAt(*world, lat, lon));
            if (level != kNoWater) {
                // unregelmäßige, weiche Küsten
                const f32 shore = g + fbm(xm, zm, kShoreWl, kShoreAmp, 4);
                if (shore < level) { depth[k] = level - shore; ocean[k] = level == 0.f; }
            }
        }
    });

    parallelRows(h, [&](u32 j) {
        const f64 lat = lat0 + (j + 0.5) * dlat;
        const f64 mX = std::max(std::abs(dlon) * 111320.0 * std::cos(lat * 3.14159265 / 180.0), 1.0);
        for (u32 i = 0; i < w; ++i) {
            const size_t k = (size_t)j * w + i;
            const f64 lon = lon0 + (i + 0.5) * dlon;
            glm::vec3 c;
            if (depth[k] >= 0.f) {
                // Türkis im Flachen, Blau in der Tiefe, heller Saum am Ufer
                const f32 d = depth[k];
                const glm::vec3 shallow(118, 224, 214), mid(38, 160, 200), deep(16, 80, 150);
                c = d < 2.5f ? glm::mix(shallow, mid, d / 2.5f) : glm::mix(mid, deep, std::min((d - 2.5f) / 6.f, 1.f));
                if (!fine) c = ocean[k] ? glm::vec3(40, 112, 176) : glm::vec3(74, 152, 212);
                if (fine && d < 0.5f) c = glm::mix(glm::vec3(236, 248, 246), c, d / 0.5f);
            } else {
                const u32 il = i > 0 ? i - 1 : i, ir = i + 1 < w ? i + 1 : i;
                const u32 ju = j > 0 ? j - 1 : j, jd = j + 1 < h ? j + 1 : j;
                const f32 gx = (f32)((hgt[(size_t)j * w + ir] - hgt[(size_t)j * w + il]) / ((ir - il) * mX));
                const f32 gy = (f32)((hgt[(size_t)jd * w + i] - hgt[(size_t)ju * w + i]) / ((jd - ju) * mY));
                const f32 slope = std::sqrt(gx * gx + gy * gy);

                c = terrainColorAt(*world, lat, lon);
                if (fine) {
                    const f64 xm = lon * 111320.0 * cosMid, zm = lat * 111320.0;
                    // Farbflecken wie gemalt
                    c *= 1.f + gradientNoise(xm / 700.0 + 5.0, zm / 700.0) * 0.18f
                             + gradientNoise(xm / 190.0, zm / 190.0 + 3.0) * 0.08f;
                    // Fels an steilen Hängen
                    c = glm::mix(c, glm::vec3(146, 136, 124), std::clamp((slope - 0.35f) * 3.f, 0.f, 0.85f));
                    // Schnee mit natürlicher, ausgefranster Grenze
                    const f32 sl = snowLine(std::abs(lat)) + gradientNoise(xm / 800.0, zm / 800.0) * 260.f;
                    const f32 snow = std::clamp((hgt[k] - sl) / 60.f, 0.f, 1.f) * (1.f - std::clamp((slope - 0.8f) * 2.f, 0.f, 0.7f));
                    c = glm::mix(c, glm::vec3(244, 248, 252), snow);
                } else if (hgt[k] > snowLine(std::abs(lat))) {
                    c = glm::vec3(240, 244, 248);
                }
                // Schattierung: Licht von Nordwest, weich, leicht überzeichnet
                const f32 shade = std::clamp(1.0f + (-gx - gy) * (fine ? 2.2f : 4.0f), 0.58f, 1.32f);
                c *= shade;
            }
            img.px[k] = rgba(c);
        }
    });
    return img;
}

namespace {
constexpr f64 kDeg = 3.14159265358979 / 180.0;
f64 wrapLon(f64 l) { return l - 360.0 * std::floor((l + 180.0) / 360.0); }
} // namespace

void WorldMap::update(f64 lat, f64 lon, f32 dt) {
    if (ready(m_worldJob)) {
        Image img = m_worldJob.get();
        // Ost-West wiederholt sich (die Erde ist rund), Nord-Süd nicht
        m_worldTex = bgfx::createTexture2D((u16)img.w, (u16)img.h, false, 1, bgfx::TextureFormat::RGBA8,
                                           BGFX_SAMPLER_V_CLAMP,
                                           bgfx::copy(img.px.data(), (u32)(img.px.size() * 4)));
    }
    if (ready(m_miniJob)) {
        Image img = m_miniJob.get();
        if (bgfx::isValid(m_miniTex)) bgfx::destroy(m_miniTex);
        m_miniTex = bgfx::createTexture2D((u16)img.w, (u16)img.h, false, 1, bgfx::TextureFormat::RGBA8,
                                          BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP,
                                          bgfx::copy(img.px.data(), (u32)(img.px.size() * 4)));
        m_miniLat = img.lat; m_miniLon = img.lon;
        m_miniPaintKm = m_miniPendingKm;
        m_miniValid = true;
        m_miniPending = false;
    }
    if (ready(m_detailJob)) {
        Image img = m_detailJob.get();
        // altes Detailbild bleibt darunter stehen, das neue blendet weich ein
        if (bgfx::isValid(m_detPrevTex)) bgfx::destroy(m_detPrevTex);
        m_detPrevTex = m_detTex; m_detPrev = m_det;
        m_detTex = bgfx::createTexture2D((u16)img.w, (u16)img.h, false, 1, bgfx::TextureFormat::RGBA8,
                                         BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP,
                                         bgfx::copy(img.px.data(), (u32)(img.px.size() * 4)));
        img.px.clear(); img.px.shrink_to_fit();
        m_det = std::move(img);
        m_detFade = 0.f;
    }
    if (m_detFade < 1.f) {
        m_detFade = std::min(m_detFade + dt / 0.3f, 1.f);
        if (m_detFade >= 1.f && bgfx::isValid(m_detPrevTex)) { bgfx::destroy(m_detPrevTex); m_detPrevTex = BGFX_INVALID_HANDLE; }
    }

    // ── Minikarte: weicher Zoom ──────────────────────────────
    {
        const f64 k = 1.0 - std::exp(-(f64)dt * 10.0);
        m_miniKm = std::exp(std::log(m_miniKm) + (std::log(m_miniKmTarget) - std::log(m_miniKm)) * k);
        if (std::abs(std::log(m_miniKm / m_miniKmTarget)) < 1e-3) m_miniKm = m_miniKmTarget;
    }

    // ── Weltkarte: weicher Zoom um den Mauszeiger ────────────
    if (m_open) {
        const f64 k = 1.0 - std::exp(-(f64)dt * 10.0);
        const f64 lz = std::log(m_zoom), lt = std::log(m_zoomTarget);
        m_zoom = std::abs(lt - lz) < 1e-3 ? m_zoomTarget : std::exp(lz + (lt - lz) * k);
        if (m_anchor) {
            for (int it = 0; it < 3; ++it) {   // Punkt unter dem Zeiger festhalten
                f64 la, lo;
                if (!screenToLatLon(m_anchorX, m_anchorY, la, lo)) break;
                m_cLat += m_anchorLat - la;
                m_cLon += wrapLon(m_anchorLon - lo);
                clampView();
            }
            if (m_zoom == m_zoomTarget) m_anchor = false;
        }
        // Fein nachmalen: beim Zoomen sofort für das Ziel (fertig, bevor der
        // Zoom ankommt), beim Ziehen sobald kurz Ruhe ist
        m_stableTime = m_dragging ? 0.f : m_stableTime + dt;
        if (m_stableTime > 0.08f) requestDetail();
    }

    // Minikarte neu malen, wenn die Figur sich vom Bildmittelpunkt entfernt hat
    const f64 kmLat = 111.32, kmLon = 111.32 * std::max(std::cos(lat * 3.14159265 / 180.0), 0.05);
    const f64 off = std::max(std::abs(lat - m_miniLat) * kmLat, std::abs(wrapLon(lon - m_miniLon)) * kmLon);
    const f64 wantKm = m_miniKm * 1.4;
    const bool zoomChanged = m_miniPaintKm > 0.0 && (wantKm > m_miniPaintKm * 1.01 || wantKm < m_miniPaintKm * 0.6);
    if (!m_miniPending && (!m_miniValid || off > m_miniKm * 0.18 || zoomChanged)) {
        // beim Herauszoomen gleich etwas mehr malen, damit nicht ständig nachgemalt wird
        const f64 paintKm = std::max(wantKm, m_miniKmTarget * 1.4);
        const f64 hl = paintKm * 0.5 / kmLat, hw = paintKm * 0.5 / kmLon;
        WorldData* w = m_world;
        m_miniJob = std::async(std::launch::async, [=] {
            return paint(w, lat + hl, lon - hw, lat - hl, lon + hw, kMiniPx, kMiniPx, true);
        });
        m_miniPending = true;
        m_miniPendingKm = paintKm;
    }
}

void WorldMap::requestDetail() {
    if (!worldReady() || m_detailJob.valid() || m_zoomTarget < 5.0) return;
    // Ansicht am Ende des Zooms vorausberechnen
    const f64 saveZ = m_zoom, saveLat = m_cLat, saveLon = m_cLon;
    m_zoom = m_zoomTarget;
    if (m_anchor)
        for (int it = 0; it < 4; ++it) {
            f64 la, lo;
            if (!screenToLatLon(m_anchorX, m_anchorY, la, lo)) break;
            m_cLat += m_anchorLat - la;
            m_cLon += wrapLon(m_anchorLon - lo);
            clampView();
        }
    const f64 unit = unitPx();
    const f64 cLat = m_cLat, cLon = m_cLon, zoom = m_zoom;
    m_zoom = saveZ; m_cLat = saveLat; m_cLon = saveLon;
    // sichtbarer Ausschnitt (+ Rand)
    // sichtbarer Ausschnitt mit großzügigem Rand (Verschieben bleibt scharf)
    const f64 halfLat = std::min(std::asin(std::min(1.0, m_rh * 0.5 / unit)) / kDeg * 1.5, 89.0);
    const f64 cosc = std::max(std::cos(cLat * kDeg), 0.02);
    const f64 halfLon = std::min(std::asin(std::min(1.0, m_rw * 0.5 / unit)) / kDeg * 1.5 / cosc, 180.0);
    const f64 lat0 = std::min(cLat + halfLat, 89.9), lat1 = std::max(cLat - halfLat, -89.9);
    const f64 lon0 = cLon - halfLon, lon1 = cLon + halfLon;
    // Kern (ohne Rand) muss abgedeckt sein
    const f64 cl0 = std::min(cLat + halfLat / 1.5, 89.9), cl1 = std::max(cLat - halfLat / 1.5, -89.9);
    const f64 co0 = cLon - halfLon / 1.5, co1 = cLon + halfLon / 1.5;
    // schon gut genug abgedeckt?
    if (m_det.w > 0) {
        const bool inside = cl0 <= m_det.lat0 && cl1 >= m_det.lat1 &&
                            wrapLon(co0 - m_det.lon0) >= 0.0 && wrapLon(m_det.lon1 - co1) >= 0.0 &&
                            (co1 - co0) <= (m_det.lon1 - m_det.lon0);
        if (inside && zoom < m_detZoom * 1.3 && zoom > m_detZoom / 2.5) return;
    }
    const u32 pw = std::min<u32>(2048, (u32)(m_rw * 1.6f)), ph = std::min<u32>(1280, (u32)(m_rh * 1.6f));
    WorldData* w = m_world;
    m_detZoom = zoom;
    m_detailJob = std::async(std::launch::async, [=] {
        return paint(w, lat0, lon0, lat1, lon1, pw, ph, true);
    });
}

void WorldMap::minimapRect(u32 sw, u32 sh, f32& x, f32& y, f32& size) const {
    const f32 s = (f32)sh / 1080.f;
    size = 230.f * s;
    const f32 m = 18.f * s;
    x = (f32)sw - size - m;
    y = m;
}

void WorldMap::handleMinimapInput(Window& win, u32 sw, u32 sh) {
    if (win.mouseWheel() == 0.f) return;
    f32 mx, my, x, y, size;
    win.mousePosPixels(mx, my);
    minimapRect(sw, sh, x, y, size);
    if (mx < x || mx > x + size || my < y || my > y + size) return;
    m_miniKmTarget = std::clamp(m_miniKmTarget * std::pow(0.8, (f64)win.mouseWheel()), 2.0, 400.0);
    win.consumeWheel();
}

void WorldMap::drawMinimap(UiRenderer& ui, u32 sw, u32 sh, f64 lat, f64 lon, f32 ang) {
    const f32 s = (f32)sh / 1080.f;
    f32 x, y, size;
    minimapRect(sw, sh, x, y, size);
    ui.rect(x - 4 * s, y - 4 * s, size + 8 * s, size + 8 * s, { 0.30f, 0.22f, 0.14f, 0.95f });   // Holzrahmen
    ui.rect(x - 2 * s, y - 2 * s, size + 4 * s, size + 4 * s, { 0.92f, 0.78f, 0.45f, 1.0f });    // Goldkante
    if (m_miniValid) {
        // Ausschnitt so verschieben, dass die Figur in der Mitte bleibt
        const f64 kmLon = 111.32 * std::max(std::cos(m_miniLat * 3.14159265 / 180.0), 0.05);
        const f32 du = (f32)(wrapLon(lon - m_miniLon) * kmLon / m_miniPaintKm);
        const f32 dv = (f32)(-(lat - m_miniLat) * 111.32 / m_miniPaintKm);
        const f32 half = (f32)(0.5 * m_miniKm / m_miniPaintKm);   // angezeigter Teil des gemalten Bildes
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
    m_anchor = false;
    if (open) {
        // erst etwas weiter draußen, dann weich auf die Figur hinein
        m_zoomTarget = 24.0; m_zoom = 6.0;
        m_cLat = lat; m_cLon = lon; clampView();
        m_stableTime = 0.f;
    }
}

void WorldMap::mapRect(u32 sw, u32 sh, f32& x, f32& y, f32& w, f32& h) const {
    // mittig, halbe Bildschirmbreite
    w = (f32)sw * 0.5f;
    h = w * 0.5f;
    if (h > (f32)sh * 0.5f) { h = (f32)sh * 0.5f; w = h * 2.f; }
    x = ((f32)sw - w) * 0.5f;
    y = ((f32)sh - h) * 0.5f;
}

f64 WorldMap::unitPx() const { return m_rh * 0.47 * m_zoom; }   // Zoom 1: Globus füllt fast die Höhe

void WorldMap::clampView() {
    m_zoomTarget = std::clamp(m_zoomTarget, 0.9, 3000.0);
    m_zoom = std::clamp(m_zoom, 0.9, 3000.0);
    m_cLat = std::clamp(m_cLat, -89.5, 89.5);   // über die Pole blickt man trotzdem hinweg
    m_cLon = wrapLon(m_cLon);                   // endlos rundherum
}

bool WorldMap::screenToLatLon(f32 px, f32 py, f64& lat, f64& lon) const {
    const f64 u = unitPx();
    const f64 X = (px - (m_rx + m_rw * 0.5f)) / u, Y = -(py - (m_ry + m_rh * 0.5f)) / u;
    const f64 rho = std::sqrt(X * X + Y * Y);
    if (rho >= 1.0) return false;
    const f64 p0 = m_cLat * kDeg;
    if (rho < 1e-12) { lat = m_cLat; lon = m_cLon; return true; }
    const f64 c = std::asin(rho), sc = std::sin(c), cc = std::cos(c);
    lat = std::asin(std::clamp(cc * std::sin(p0) + Y * sc * std::cos(p0) / rho, -1.0, 1.0)) / kDeg;
    lon = wrapLon(m_cLon + std::atan2(X * sc, rho * cc * std::cos(p0) - Y * sc * std::sin(p0)) / kDeg);
    return true;
}

bool WorldMap::latLonToScreen(f64 lat, f64 lon, f32& px, f32& py) const {
    const f64 p = lat * kDeg, p0 = m_cLat * kDeg, dl = wrapLon(lon - m_cLon) * kDeg;
    const f64 cosc = std::sin(p0) * std::sin(p) + std::cos(p0) * std::cos(p) * std::cos(dl);
    if (cosc < 0.0) return false;   // Rückseite der Kugel
    const f64 X = std::cos(p) * std::sin(dl);
    const f64 Y = std::cos(p0) * std::sin(p) - std::sin(p0) * std::cos(p) * std::cos(dl);
    const f64 u = unitPx();
    px = (f32)(m_rx + m_rw * 0.5 + X * u);
    py = (f32)(m_ry + m_rh * 0.5 - Y * u);
    return true;
}

bool WorldMap::handleInput(Window& win, u32 sw, u32 sh, f64& outLat, f64& outLon) {
    mapRect(sw, sh, m_rx, m_ry, m_rw, m_rh);
    f32 mx, my;
    win.mousePosPixels(mx, my);
    f64 lat, lon;
    const bool onGlobe = screenToLatLon(mx, my, lat, lon);
    if (onGlobe) m_cursor = { lat, lon };
    const bool inRect = mx >= m_rx && mx <= m_rx + m_rw && my >= m_ry && my <= m_ry + m_rh;

    // weicher Zoom um den Mauszeiger herum
    if (win.mouseWheel() != 0.f) {
        m_zoomTarget = std::clamp(m_zoomTarget * std::pow(1.3, (f64)win.mouseWheel()), 0.9, 3000.0);
        if (onGlobe && inRect) {
            m_anchor = true;
            m_anchorX = mx; m_anchorY = my;
            m_anchorLat = lat; m_anchorLon = lon;
        } else m_anchor = false;
        win.consumeWheel();
    }
    // Drehen mit gedrückter linker Maustaste: der gepackte Punkt folgt dem Zeiger
    const bool down = win.mouseButtonDown(SDL_BUTTON_LEFT);
    if (down && m_dragging && (mx != m_lastX || my != m_lastY)) {
        m_anchor = false;
        f64 la0, lo0, la1, lo1;
        if (screenToLatLon(m_lastX, m_lastY, la0, lo0) && onGlobe) {
            la1 = lat; lo1 = lon;
            m_cLat += la0 - la1;
            m_cLon += wrapLon(lo0 - lo1);
        } else {   // neben dem Globus: einfach drehen
            const f64 u = unitPx();
            m_cLon -= (mx - m_lastX) / u / kDeg / std::max(std::cos(m_cLat * kDeg), 0.1);
            m_cLat += (my - m_lastY) / u / kDeg;
        }
        clampView();
    }
    m_dragging = down && (m_dragging || inRect);
    m_lastX = mx; m_lastY = my;
    i32 dx, dy;
    win.mouseRelMotion(dx, dy);   // Bewegung verbrauchen

    if (win.doubleClicked() && inRect && onGlobe) {
        outLat = std::clamp(lat, -89.0, 89.0);
        outLon = lon;
        return true;
    }
    return false;
}

void WorldMap::drawMap(UiRenderer& ui, u32 sw, u32 sh, f64 lat, f64 lon, f32 ang) {
    mapRect(sw, sh, m_rx, m_ry, m_rw, m_rh);
    ui.rect(0, 0, (f32)sw, (f32)sh, { 0.05f, 0.07f, 0.09f, 0.45f });   // leicht abdunkeln
    const f32 x = m_rx, y = m_ry, w = m_rw, h = m_rh;
    const f32 s = (f32)sh / 1080.f;
    ui.rect(x - 6 * s, y - 6 * s, w + 12 * s, h + 12 * s, { 0.30f, 0.22f, 0.14f, 1 });
    ui.rect(x - 3 * s, y - 3 * s, w + 6 * s, h + 6 * s, { 0.92f, 0.78f, 0.45f, 1 });
    if (worldReady() && bgfx::isValid(m_mapProgram)) {
        const f32 u = (f32)unitPx();
        const glm::vec2 uv0(-w * 0.5f / u,  h * 0.5f / u), uv1(w * 0.5f / u, -h * 0.5f / u);
        // Detail nur beim Hineinzoomen, beim Herauszoomen weich verschwinden lassen
        const f32 zoomFade = (f32)std::clamp((m_zoom - 4.0) / 3.0, 0.0, 1.0);
        auto pass = [&](bgfx::TextureHandle det, const Image& di, f32 detAlpha, f32 alpha) {
            const float um[4] = { (f32)(m_cLat * kDeg), (f32)(m_cLon * kDeg), 0.f,
                                  bgfx::isValid(det) && di.w > 0 ? detAlpha * zoomFade : 0.f };
            const float ud[4] = { (f32)di.lat0, (f32)di.lon0, (f32)di.lat1, (f32)di.lon1 };
            bgfx::setUniform(u_map, um);
            bgfx::setUniform(u_detail, ud);
            ui.rectCustom(x, y, w, h, { 1, 1, 1, alpha }, uv0, uv1, m_mapProgram, m_worldTex, s_detail, det);
        };
        if (m_detFade < 1.f && bgfx::isValid(m_detPrevTex)) {
            pass(m_detPrevTex, m_detPrev, 1.f, 1.f);       // altes Detail
            pass(m_detTex, m_det, 1.f, m_detFade);        // neues blendet darüber ein
        } else {
            pass(m_detTex, m_det, m_detFade, 1.f);
        }
    } else {
        ui.rect(x, y, w, h, { 0.16f, 0.36f, 0.55f, 1 });
    }
    // Figur auf der Karte
    f32 px, py;
    if (latLonToScreen(lat, lon, px, py) && px >= x && px <= x + w && py >= y && py <= y + h)
        ui.arrow({ px, py }, ang, 10.f * s, { 1.f, 0.92f, 0.4f, 1 }, { 0.15f, 0.1f, 0.05f, 1 });
}

} // namespace wg
