#include "WorldMap.h"
#include "world/PlaceSearch.h"
#include "ui/Font.h"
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
#include <cstdio>
#include <filesystem>
#include <SDL.h>
#include <zstd.h>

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

// Zeilen auf mehrere Rechenkerne verteilen. Karte offen: alle Kerne (schnell);
// Karte zu (Vorausberechnen im Hintergrund): nur zwei → der Rechner bleibt frei
std::atomic<u32> g_mapThreads{ 2 };
void parallelRows(u32 h, const std::function<void(u32)>& fn) {
    const u32 n = std::clamp(std::min(std::thread::hardware_concurrency(), g_mapThreads.load()), 1u, 16u);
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
    if (m_tileJob.valid()) m_tileJob.wait();
    for (auto& [k, t] : m_tiles) if (bgfx::isValid(t.tex)) bgfx::destroy(t.tex);
    m_tiles.clear();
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

    // Flüsse: liegt im Bereich eines Pixels eine Fluss-/Seezelle? (mehrere
    // Stichproben je Pixel, damit schmale Flüsse auch weit herausgezoomt
    // als feine Linie sichtbar bleiben)
    const f64 pxCells = std::abs(dlat) / cellDeg;
    const int sub = (int)std::clamp(std::ceil(pxCells), 1.0, 5.0);
    auto riverIn = [&](f64 la, f64 lo) {
        for (int a = 0; a < sub; ++a)
            for (int b = 0; b < sub; ++b) {
                const f64 sla = la + ((a + 0.5) / sub - 0.5) * dlat * 1.2;
                const f64 slo = lo + ((b + 0.5) / sub - 0.5) * dlon * 1.2;
                f32 hh; bool ww;
                world->sample((i64)std::floor((90.0 - sla) / cellDeg), (i64)std::floor((slo + 180.0) / cellDeg), hh, ww);
                if (ww && hh != 0.f) return true;   // Wasser über Meereshöhe = Fluss/See
            }
        return false;
    };

    parallelRows(h, [&](u32 j) {
        const f64 lat = lat0 + (j + 0.5) * dlat;
        std::unordered_map<i64, f32> levelCache;   // je Zeile (jeder Rechenkern hat seine eigene)
        for (u32 i = 0; i < w; ++i) {
            const f64 lon = lon0 + (i + 0.5) * dlon;
            const size_t k = (size_t)j * w + i;
            if (!fine) {   // schnell: Weltkarte im Überblick
                bool water = false;
                hgt[k] = cellHeightAt(*world, lat, lon, &water);
                if (water) { depth[k] = 6.f; ocean[k] = hgt[k] < 0.f; }
                else if (riverIn(lat, lon)) depth[k] = 1.5f;   // Fluss im Pixel → sichtbar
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
                // Ufer genau wie in der Welt: weicher Boden + dieselben Bodenwellen
                const f32 shore = g + groundBumpsAt(*world, lat, lon, g);
                if (shore < level) { depth[k] = level - shore; ocean[k] = level == 0.f; }
            }
            if (depth[k] < 0.f && pxCells > 0.6 && riverIn(lat, lon)) depth[k] = 1.2f;   // schmaler Fluss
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
                    const f32 snow = std::clamp((WorldData::realHeight(hgt[k]) - sl) / 60.f, 0.f, 1.f) * (1.f - std::clamp((slope - 0.8f) * 2.f, 0.f, 0.7f));
                    c = glm::mix(c, glm::vec3(244, 248, 252), snow);
                } else if (WorldData::realHeight(hgt[k]) > snowLine(std::abs(lat))) {
                    c = glm::vec3(240, 244, 248);
                }
                // Schattierung: Licht von Nordwest (oben links), weich, leicht überzeichnet.
                // gx steigt nach Osten, gy nach Süden (Zeilen laufen nach Süden): hell, wo der Hang nach
                // Nordwesten schaut – sonst kommt das Licht von unten rechts und Täler wirken wie Berge
                const f32 shade = std::clamp(1.0f + (gx + gy) * (fine ? 2.2f : 4.0f), 0.58f, 1.32f);
                c *= shade;
            }
            img.px[k] = rgba(c);
        }
    });

    // ── Blockkarte (wie in Minecraft): je B × B Pixel ein Feld mit einer Farbe,
    // abgestufte Farben, Höhenstufen hell/dunkel im Vergleich zum Feld nördlich davon
    {
        const u32 B = fine ? 4u : 3u;
        const u32 nbx = (w + B - 1) / B, nby = (h + B - 1) / B;
        std::vector<u32> src = img.px;
        auto center = [&](u32 bx, u32 by) { return (size_t)std::min(by * B + B / 2, h - 1) * w + std::min(bx * B + B / 2, w - 1); };
        parallelRows(nby, [&](u32 by) {
            for (u32 bx = 0; bx < nbx; ++bx) {
                const size_t ck = center(bx, by);
                const u32 v = src[ck];
                glm::vec3 c((f32)(v & 255), (f32)((v >> 8) & 255), (f32)((v >> 16) & 255));
                const bool water = depth[ck] >= 0.f;
                if (!water && by > 0) {
                    const f32 dh = hgt[ck] - hgt[center(bx, by - 1)];
                    const f32 step = fine ? 6.f : 60.f;   // so viel Höhe macht eine Stufe
                    c *= dh > step ? 1.10f : (dh < -step ? 0.86f : 1.f);
                }
                for (int ch = 0; ch < 3; ++ch) c[ch] = std::round(c[ch] / 20.f) * 20.f;   // Farbstufen
                for (u32 y = by * B; y < std::min(by * B + B, h); ++y)
                    for (u32 x = bx * B; x < std::min(bx * B + B, w); ++x) {
                        // feiner dunkler Rand unten/rechts: jedes Feld wirkt wie ein Block
                        const bool edge = (y == by * B + B - 1 || x == bx * B + B - 1) && fine;
                        img.px[(size_t)y * w + x] = rgba(edge ? c * 0.93f : c);
                    }
            }
        });
    }
    return img;
}

namespace {
constexpr f64 kDeg = 3.14159265358979 / 180.0;
f64 wrapLon(f64 l) { return l - 360.0 * std::floor((l + 180.0) / 360.0); }
} // namespace

void WorldMap::update(f64 lat, f64 lon, f32 dt) {
    m_clockLive += dt;
    if (liveSample) {
        // Minikarte: etwas größer als der Ausschnitt malen, damit sie beim Laufen nicht leer an den Rändern wird
        if (m_clockLive - m_liveMini.t > 0.3) {
            m_liveMini.t = m_clockLive;
            const f64 kmLon = 111.32 * std::max(std::cos(lat * 3.14159265 / 180.0), 0.05);
            const f64 hLat = 0.7 * m_miniKm / 111.32, hLon = 0.7 * m_miniKm / kmLon;
            paintLive(m_liveMini, 192, lat + hLat, lon - hLon, lat - hLat, lon + hLon);
        }
        // große Karte (nah herangezoomt): sichtbaren Ausschnitt malen
        const f64 hl = 180.0 / m_zoom, hb = 90.0 / m_zoom;
        if (m_open && hl < 0.25 && m_clockLive - m_liveMap.t > 0.6) {
            m_liveMap.t = m_clockLive;
            paintLive(m_liveMap, 320, m_cLat + hb, m_cLon - hl, m_cLat - hb, m_cLon + hl);
        }
    }
    if (ready(m_worldJob)) {
        Image img = m_worldJob.get();
        // Ost-West wiederholt sich (die Erde ist rund), Nord-Süd nicht
        m_worldTex = bgfx::createTexture2D((u16)img.w, (u16)img.h, false, 1, bgfx::TextureFormat::RGBA8,
                                           BGFX_SAMPLER_V_CLAMP | BGFX_SAMPLER_POINT,
                                           bgfx::copy(img.px.data(), (u32)(img.px.size() * 4)));
    }
    if (ready(m_miniJob)) {
        Image img = m_miniJob.get();
        if (bgfx::isValid(m_miniTex)) bgfx::destroy(m_miniTex);
        m_miniTex = bgfx::createTexture2D((u16)img.w, (u16)img.h, false, 1, bgfx::TextureFormat::RGBA8,
                                          BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP | BGFX_SAMPLER_POINT,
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
                                         BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP | BGFX_SAMPLER_POINT,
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
        (void)m_stableTime;   // feines Nachmalen übernehmen jetzt die Kartenkacheln
    }

    // Kartenkacheln: offen → sichtbarer Ausschnitt (+ eine Stufe drumherum),
    // zu → schon einmal rund um die Figur vorausberechnen
    m_wanted.clear();
    if (m_open) {
        wantView(m_cLat, m_cLon, m_zoomTarget, 0, false);
        wantView(m_cLat, m_cLon, m_zoomTarget, -1, false);
        wantView(m_cLat, m_cLon, m_zoomTarget, 1, true);
    } else {
        for (f64 z = 24.0; z <= 400.0; z *= 2.0) wantView(lat, lon, z, 0, true);
        for (f64 z = 6.0; z <= 12.0; z *= 2.0) wantView(lat, lon, z, 0, true);
    }
    serviceTiles(dt);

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

u64 WorldMap::tileKey(int level, i64 tx, i64 ty) {
    const i64 nx = (i64)2 << level;
    tx = ((tx % nx) + nx) % nx;
    return ((u64)level << 56) | ((u64)ty << 28) | (u64)tx;
}

int WorldMap::levelForZoom(f64 zoom) const {
    const f64 rw = m_rw > 10.f ? m_rw : 960.0;
    const f64 pixDeg = (360.0 / zoom) / rw;              // Grad pro Bildschirmpixel
    const int l = (int)std::ceil(std::log2(180.0 / (256.0 * pixDeg)));
    return std::clamp(l, 2, 14);
}

void WorldMap::wantView(f64 cLat, f64 cLon, f64 zoom, int levelOffset, bool centerOnly) {
    const int L = std::clamp(levelForZoom(zoom) + levelOffset, 2, 14);
    const f64 T = 180.0 / (f64)(1 << L);
    const f64 hl = 180.0 / zoom * 1.1, hb = 90.0 / zoom * 1.1;
    i64 x0 = (i64)std::floor((cLon - hl + 180.0) / T), x1 = (i64)std::floor((cLon + hl + 180.0) / T);
    i64 y0 = (i64)std::floor((90.0 - std::min(cLat + hb, 90.0)) / T), y1 = (i64)std::floor((90.0 - std::max(cLat - hb, -90.0)) / T);
    y1 = std::min<i64>(y1, (1 << L) - 1);
    const i64 cx = (i64)std::floor((cLon + 180.0) / T), cy = (i64)std::floor((90.0 - cLat) / T);
    if (centerOnly) { x0 = cx - 1; x1 = cx + 1; y0 = std::max<i64>(cy - 1, 0); y1 = std::min<i64>(cy + 1, (1 << L) - 1); }
    // von der Mitte nach außen
    std::vector<std::pair<i64, u64>> list;
    for (i64 ty = std::max<i64>(y0, 0); ty <= y1; ++ty)
        for (i64 tx = x0; tx <= x1; ++tx)
            list.push_back({ (tx - cx) * (tx - cx) + (ty - cy) * (ty - cy), tileKey(L, tx, ty) });
    std::sort(list.begin(), list.end());
    for (auto& [d, k] : list) m_wanted.push_back(k);
}

void WorldMap::serviceTiles(f32 dt) {
    ++m_frame;
    if (ready(m_tileJob)) {
        auto [key0, img] = m_tileJob.get();
        const bool fromDisk = (key0 >> 55) & (u64)1;
        const u64 key = key0 & ~((u64)1 << 55);
        MapTile t;
        t.fade = fromDisk ? 1.f : 0.f;   // von der Platte: sofort ganz da (kein erneutes Einblenden)
        t.tex = bgfx::createTexture2D((u16)img.w, (u16)img.h, false, 1, bgfx::TextureFormat::RGBA8,
                                      BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP | BGFX_SAMPLER_POINT,
                                      bgfx::copy(img.px.data(), (u32)(img.px.size() * 4)));
        t.lastUse = m_frame;
        m_tiles[key] = t;
    }
    for (auto& [k, t] : m_tiles) t.fade = std::min(t.fade + dt / 0.25f, 1.f);
    // nächste fehlende Kachel malen. Offen: alle Kerne, sofort. Zu: zwei Kerne,
    // höchstens 2 Kacheln pro Sekunde (Spiel und Rechner bleiben flüssig)
    g_mapThreads = m_open ? std::max(2u, std::thread::hardware_concurrency() - 1u) : 2u;
    m_idleTile += dt;
    if (!m_tileJob.valid() && worldReady() && (m_open || m_idleTile > 0.5f)) {
        m_idleTile = 0.f;
        for (u64 k : m_wanted) {
            if (m_tiles.count(k)) { m_tiles[k].lastUse = m_frame; continue; }
            const int L = (int)(k >> 56);
            const i64 ty = (i64)((k >> 28) & 0xFFFFFFF), tx = (i64)(k & 0xFFFFFFF);
            const f64 T = 180.0 / (f64)(1 << L), px = T / 256.0;
            // 1 Pixel Rand rundum → keine Nähte in der Schattierung
            const f64 lat0 = 90.0 - ty * T + px, lon0 = -180.0 + tx * T - px;
            WorldData* w = m_world;
            // fertig gemalte Kacheln liegen auf der Platte (Benutzerordner): beim nächsten Öffnen sofort da
            static const std::string cacheDir = [] {
                char* base = SDL_GetPrefPath("WorldGame", "WorldGame");
                std::string d = std::string(base ? base : "./") + "kartenkacheln/v1";
                if (base) SDL_free(base);
                std::error_code ec;
                std::filesystem::create_directories(d, ec);
                return d;
            }();
            char name[96];
            std::snprintf(name, sizeof name, "/%u_%d_%lld_%lld.zst", w->info().width, L, (long long)tx, (long long)ty);
            const std::string path = cacheDir + name;
            m_tileJob = std::async(std::launch::async, [=] {
                Image img;
                if (FILE* f = std::fopen(path.c_str(), "rb")) {   // aus dem Zwischenspeicher
                    std::vector<u8> blob;
                    std::fseek(f, 0, SEEK_END); const long n = std::ftell(f); std::fseek(f, 0, SEEK_SET);
                    if (n > 0) { blob.resize((size_t)n); if (std::fread(blob.data(), 1, blob.size(), f) != blob.size()) blob.clear(); }
                    std::fclose(f);
                    img.w = img.h = 258;
                    img.px.resize((size_t)258 * 258);
                    if (blob.empty() || ZSTD_isError(ZSTD_decompress(img.px.data(), img.px.size() * 4, blob.data(), blob.size())))
                        img.px.clear();
                    else return std::make_pair((u64)(k | ((u64)1 << 55)), img);   // Kennung: von der Platte (ohne Einblenden)
                }
                img = paint(w, lat0, lon0, lat0 - T - 2 * px, lon0 + T + 2 * px, 258, 258, true);
                std::vector<u8> out(ZSTD_compressBound(img.px.size() * 4));
                const size_t cn = ZSTD_compress(out.data(), out.size(), img.px.data(), img.px.size() * 4, 3);
                if (!ZSTD_isError(cn)) {
                    const std::string part = path + ".part";
                    if (FILE* f = std::fopen(part.c_str(), "wb")) {
                        std::fwrite(out.data(), 1, cn, f); std::fclose(f);
                        std::error_code ec; std::filesystem::rename(part, path, ec);
                    }
                }
                return std::make_pair((u64)k, img);
            });
            break;
        }
    }
    // Speicher begrenzen: am längsten unbenutzte Kacheln freigeben
    constexpr size_t kMaxTiles = 600;
    while (m_tiles.size() > kMaxTiles) {
        auto old = m_tiles.begin();
        for (auto it = m_tiles.begin(); it != m_tiles.end(); ++it)
            if (it->second.lastUse < old->second.lastUse) old = it;
        if (old->second.lastUse + 2 >= m_frame) break;   // alles gerade sichtbar
        if (bgfx::isValid(old->second.tex)) bgfx::destroy(old->second.tex);
        m_tiles.erase(old);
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
    (void)unit;
    const f64 halfLat = std::min(90.0 / zoom * 1.5, 89.0);
    const f64 halfLon = std::min(180.0 / zoom * 1.5, 180.0);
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

bool WorldMap::handleMinimapInput(Window& win, u32 sw, u32 sh, f64 lat, f64 lon, f64& outLat, f64& outLon) {
    f32 mx, my, x, y, size;
    win.mousePosPixels(mx, my);
    minimapRect(sw, sh, x, y, size);
    if (mx < x || mx > x + size || my < y || my > y + size) return false;
    if (win.mouseWheel() != 0.f) {
        m_miniKmTarget = std::clamp(m_miniKmTarget * std::pow(0.8, (f64)win.mouseWheel()), 0.25, 400.0);
        win.consumeWheel();
    }
    // Doppelklick: dorthin reisen (Norden oben, die Figur in der Mitte)
    if (win.doubleClicked()) {
        const f64 kmLon = 111.32 * std::max(std::cos(lat * 3.14159265 / 180.0), 0.05);
        const f64 ex = ((f64)mx - (f64)(x + size * 0.5f)) / (f64)size * m_miniKm;   // km nach Osten
        const f64 ey = ((f64)my - (f64)(y + size * 0.5f)) / (f64)size * m_miniKm;   // km nach Süden
        outLat = std::clamp(lat - ey / 111.32, -89.0, 89.0);
        outLon = lon + ex / kmLon;
        return true;
    }
    return false;
}

void WorldMap::drawMinimap(UiRenderer& ui, u32 sw, u32 sh, f64 lat, f64 lon, f32 ang) {
    const f32 s = (f32)sh / 1080.f;
    f32 x, y, size;
    minimapRect(sw, sh, x, y, size);
    const bool styled = bgfx::isValid(m_stPanel);
    if (styled) {
        // Rahmen wie das Spielmenü: Steinblöcke mit Moos, Kupferwinkel
        const f32 b = 16.f * s;
        ui.nineSlice(x - b, y - b, size + 2.f * b, size + 2.f * b, m_stPanel, { 256, 256 }, 72.f, 30.f * s, { 1, 1, 1, 1 });
    } else {
        ui.rect(x - 4 * s, y - 4 * s, size + 8 * s, size + 8 * s, { 0.10f, 0.13f, 0.18f, 0.95f });   // dunkler Rahmen
        ui.rect(x - 2 * s, y - 2 * s, size + 4 * s, size + 4 * s, { 0.62f, 0.70f, 0.78f, 1.0f });    // Silberkante
    }
    if (m_miniValid) {
        // Ausschnitt so verschieben, dass die Figur in der Mitte bleibt
        const f64 kmLon = 111.32 * std::max(std::cos(m_miniLat * 3.14159265 / 180.0), 0.05);
        const f32 du = (f32)(wrapLon(lon - m_miniLon) * kmLon / m_miniPaintKm);
        const f32 dv = (f32)(-(lat - m_miniLat) * 111.32 / m_miniPaintKm);
        const f32 half = (f32)(0.5 * m_miniKm / m_miniPaintKm);   // angezeigter Teil des gemalten Bildes
        ui.rect(x, y, size, size, { 1, 1, 1, 1 }, m_miniTex,
                { 0.5f + du - half, 0.5f + dv - half }, { 0.5f + du + half, 0.5f + dv + half });
        {   // Draufsicht der Blockwelt
            const f64 hLat = 0.5 * m_miniKm / 111.32, hLon = 0.5 * m_miniKm / kmLon;
            drawLive(ui, m_liveMini, x, y, size, size, lon - hLon, lat + hLat, lon + hLon, lat - hLat);
        }
    } else {
        ui.rect(x, y, size, size, { 0.25f, 0.45f, 0.30f, 1.f });
    }
    // Höhlenkarte: dunkler Grund, darauf die schon gesehenen Gänge (64 m im Blick, Norden oben)
    m_caveFade += ((m_caveOn ? 1.f : 0.f) - m_caveFade) * 0.12f;
    if (m_caveFade > 0.01f && m_caveSeen) {
        const f32 a = m_caveFade;
        ui.rect(x, y, size, size, { 0.05f, 0.045f, 0.06f, 0.96f * a });
        constexpr f32 kSpan = 64.f;
        const f32 px = size / kSpan;
        const f32 cx = x + size * 0.5f, cy = y + size * 0.5f;
        for (const glm::ivec2& c : *m_caveSeen) {
            const f32 dx = (f32)c.x + 0.5f - m_cavePx, dz = (f32)c.y + 0.5f - m_cavePz;
            if (std::abs(dx) > kSpan * 0.5f - 0.5f || std::abs(dz) > kSpan * 0.5f - 0.5f) continue;
            ui.rect(cx + dx * px - px * 0.5f, cy + dz * px - px * 0.5f, px + 0.6f, px + 0.6f, { 0.66f, 0.58f, 0.44f, 0.92f * a });
        }
    }
    ui.arrow({ x + size * 0.5f, y + size * 0.5f }, ang, 9.f * s, { 1.f, 0.30f, 0.32f, 1 }, { 0.20f, 0.02f, 0.05f, 1 });
    // Ortsname auf einem Schild an der Oberkante (wie der Titel im Menü), weich ein- und ausgeblendet
    if (styled && bgfx::isValid(m_stPlaque) && m_stFont) {
        const f32 dtu = 1.f / 60.f;
        if (m_placeNext != m_place) {                       // erst ausblenden, dann neuen Namen einblenden
            m_placeA = std::max(0.f, m_placeA - dtu * 3.f);
            if (m_placeA <= 0.f) m_place = m_placeNext;
        } else if (!m_place.empty()) m_placeA = std::min(1.f, m_placeA + dtu * 2.f);
        if (!m_place.empty() && m_placeA > 0.f) {
            m_clockUi += dtu;
            const f32 fs = 21.f * s;
            const f32 tw = std::clamp(m_stFont->measure(m_place, fs) + 70.f * s, 150.f * s, size + 60.f * s), th = 46.f * s;
            const f32 tx = x + size * 0.5f - tw * 0.5f, ty = y - th * 0.62f;
            const f32 a = m_placeA;
            if (bgfx::isValid(m_stGear)) {   // kleine Zahnräder links und rechts, drehen sich gegeneinander
                ui.image({ tx + 6.f * s, ty + th * 0.5f }, glm::vec2(34.f * s), (f32)m_clockUi * 0.5f, m_stGear, { 1, 1, 1, a });
                ui.image({ tx + tw - 6.f * s, ty + th * 0.5f }, glm::vec2(34.f * s), -(f32)m_clockUi * 0.5f, m_stGear, { 1, 1, 1, a });
            }
            ui.nineSlice(tx, ty, tw, th, m_stPlaque, { 320, 96 }, 44.f, 26.f * s, { 1, 1, 1, a });
            TextStyle st;
            st.color = { 1.f, 0.93f, 0.80f, a };
            st.outline = { 0.18f, 0.08f, 0.03f, 0.95f * a };
            st.outlineWidth = 0.16f;
            m_stFont->drawCentered(ui, tx + tw * 0.5f, ty + th * 0.5f, fs, m_place, st);
        }
    }
    // Uhr (Ortszeit) auf einem Schild unter der Minikarte, wie das Ortsschild oben
    if (styled && bgfx::isValid(m_stPlaque) && m_stFont && !m_clock.empty()) {
        const f32 fs = 22.f * s;
        const f32 tw = std::max(m_stFont->measure(m_clock, fs) + 64.f * s, 120.f * s), th = 44.f * s;
        const f32 tx = x + size * 0.5f - tw * 0.5f, ty = y + size + 16.f * s - th * 0.38f;
        ui.nineSlice(tx, ty, tw, th, m_stPlaque, { 320, 96 }, 44.f, 26.f * s, { 1, 1, 1, 1 });
        TextStyle st;
        st.color = { 1.f, 0.93f, 0.80f, 1.f };
        st.outline = { 0.18f, 0.08f, 0.03f, 0.95f };
        st.outlineWidth = 0.16f;
        m_stFont->drawCentered(ui, tx + tw * 0.5f, ty + th * 0.5f, fs, m_clock, st);
    }
    // Norden-Markierung
    ui.triangle({ x + size * 0.5f, y + 4 * s }, { x + size * 0.5f - 6 * s, y + 14 * s },
                { x + size * 0.5f + 6 * s, y + 14 * s }, { 0.85f, 0.2f, 0.15f, 1 });
}

void WorldMap::paintLive(Live& lv, int n, f64 lat0, f64 lon0, f64 lat1, f64 lon1) {
    if (!liveSample) return;
    std::vector<u32> px((size_t)n * n, 0u);
    bool any = false;
    for (int j = 0; j < n; ++j) {
        const f64 la = lat0 + (lat1 - lat0) * ((j + 0.5) / n);
        for (int i = 0; i < n; ++i) {
            const f64 lo = lon0 + (lon1 - lon0) * ((i + 0.5) / n);
            u32 c;
            if (liveSample(la, lo, c)) { px[(size_t)j * n + i] = c; any = true; }
        }
    }
    if (!bgfx::isValid(lv.tex) || lv.n != n) {
        if (bgfx::isValid(lv.tex)) bgfx::destroy(lv.tex);
        lv.tex = bgfx::createTexture2D((u16)n, (u16)n, false, 1, bgfx::TextureFormat::RGBA8,
                                       BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP | BGFX_SAMPLER_POINT);
        lv.n = n;
    }
    bgfx::updateTexture2D(lv.tex, 0, 0, 0, 0, (u16)n, (u16)n, bgfx::copy(px.data(), (u32)(px.size() * 4)));
    lv.lat0 = lat0; lv.lon0 = lon0; lv.lat1 = lat1; lv.lon1 = lon1;
    lv.any = any;
}

void WorldMap::drawLive(UiRenderer& ui, const Live& lv, f32 x, f32 y, f32 w, f32 h, f64 vLon0, f64 vLat0, f64 vLon1, f64 vLat1) const {
    if (!bgfx::isValid(lv.tex) || !lv.any) return;
    // gemaltes Gebiet → Bildschirm, am Rahmen abschneiden (über UV)
    const f64 c0 = std::max(lv.lon0, vLon0), c1 = std::min(lv.lon1, vLon1);
    const f64 d0 = std::min(lv.lat0, vLat0), d1 = std::max(lv.lat1, vLat1);
    if (c1 <= c0 || d0 <= d1) return;
    const f32 sx0 = x + (f32)((c0 - vLon0) / (vLon1 - vLon0)) * w, sx1 = x + (f32)((c1 - vLon0) / (vLon1 - vLon0)) * w;
    const f32 sy0 = y + (f32)((vLat0 - d0) / (vLat0 - vLat1)) * h, sy1 = y + (f32)((vLat0 - d1) / (vLat0 - vLat1)) * h;
    const glm::vec2 t0((f32)((c0 - lv.lon0) / (lv.lon1 - lv.lon0)), (f32)((d0 - lv.lat0) / (lv.lat1 - lv.lat0)));
    const glm::vec2 t1((f32)((c1 - lv.lon0) / (lv.lon1 - lv.lon0)), (f32)((d1 - lv.lat0) / (lv.lat1 - lv.lat0)));
    ui.rect(sx0, sy0, sx1 - sx0, sy1 - sy0, { 1, 1, 1, 1 }, lv.tex, t0, t1);
}


void WorldMap::setOpen(bool open, f64 lat, f64 lon) {
    m_open = open;
    m_dragging = false;
    m_anchor = false;
    if (open) {
        // erst etwas weiter draußen, dann weich auf die Figur hinein
        m_zoomTarget = 24.0; m_zoom = 12.0;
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

f64 WorldMap::unitPx() const { return m_rw / (360.0 / m_zoom) * 57.29577951; }   // Pixel pro Radiant (für die Detailgröße)

// höchstens so weit heraus, dass gut 100 Längengrade zu sehen sind (nie die ganze Erde)
constexpr f64 kMinZoom = 3.4, kMaxZoom = 120000.0;   // ganz nah: ca. 250 m Ausschnitt (Blöcke einzeln sichtbar)

void WorldMap::clampView() {
    m_zoomTarget = std::clamp(m_zoomTarget, kMinZoom, kMaxZoom);
    m_zoom = std::clamp(m_zoom, kMinZoom, kMaxZoom);
    const f64 halfLat = 90.0 / m_zoom;
    m_cLat = std::clamp(m_cLat, -90.0 + halfLat, 90.0 - halfLat);   // Nord/Süd: Rand der Welt
    m_cLon = wrapLon(m_cLon);                                       // Ost/West: endlos
}

bool WorldMap::screenToLatLon(f32 px, f32 py, f64& lat, f64& lon) const {
    const f64 fx = (px - m_rx) / m_rw, fy = (py - m_ry) / m_rh;
    lon = wrapLon(m_cLon + (fx - 0.5) * 360.0 / m_zoom);
    lat = m_cLat - (fy - 0.5) * 180.0 / m_zoom;
    return lat >= -90.0 && lat <= 90.0;
}

bool WorldMap::latLonToScreen(f64 lat, f64 lon, f32& px, f32& py) const {
    const f64 dl = wrapLon(lon - m_cLon);
    px = (f32)(m_rx + (dl / (360.0 / m_zoom) + 0.5) * m_rw);
    py = (f32)(m_ry + (-(lat - m_cLat) / (180.0 / m_zoom) + 0.5) * m_rh);
    return true;
}

bool WorldMap::handleInput(Window& win, u32 sw, u32 sh, f64& outLat, f64& outLon) {
    mapRect(sw, sh, m_rx, m_ry, m_rw, m_rh);
    if (searchInput(win, sw, sh, outLat, outLon)) return true;
    f32 mx, my;
    win.mousePosPixels(mx, my);
    f64 lat, lon;
    const bool onGlobe = screenToLatLon(mx, my, lat, lon);
    if (onGlobe) m_cursor = { lat, lon };
    const bool inRect = mx >= m_rx && mx <= m_rx + m_rw && my >= m_ry && my <= m_ry + m_rh;
    {   // Schließen-Knopf
        const glm::vec4 cr = closeRect(sw, sh);
        m_closeHot = mx >= cr.x && mx <= cr.x + cr.z && my >= cr.y && my <= cr.y + cr.w;
        m_closeHover += ((m_closeHot ? 1.f : 0.f) - m_closeHover) * 0.25f;
        if (m_closeHot && win.leftClicked()) { m_open = false; closeSearch(); return false; }
    }

    // weicher Zoom um den Mauszeiger herum
    if (win.mouseWheel() != 0.f) {
        m_zoomTarget = std::clamp(m_zoomTarget * std::pow(1.3, (f64)win.mouseWheel()), kMinZoom, kMaxZoom);
        // Zoom immer um die Kartenmitte: das ist die Figur, bis man die
        // Karte selbst verschiebt – dann der neue Mittelpunkt
        m_anchor = false;
        win.consumeWheel();
    }
    // Drehen mit gedrückter linker Maustaste: der gepackte Punkt folgt dem Zeiger
    const bool down = win.mouseButtonDown(SDL_BUTTON_LEFT);
    if (down && m_dragging && (mx != m_lastX || my != m_lastY)) {
        m_anchor = false;
        m_cLon -= (mx - m_lastX) / m_rw * 360.0 / m_zoom;   // verschieben (nicht drehen)
        m_cLat += (my - m_lastY) / m_rh * 180.0 / m_zoom;
        clampView();
    }
    m_dragging = down && (m_dragging || (inRect && !m_searchHover));
    m_lastX = mx; m_lastY = my;
    i32 dx, dy;
    win.mouseRelMotion(dx, dy);   // Bewegung verbrauchen

    if (win.doubleClicked() && inRect && onGlobe && !m_searchHover) {
        outLat = std::clamp(lat, -89.0, 89.0);
        outLon = lon;
        return true;
    }
    return false;
}

// ── Ortssuche ────────────────────────────────────────────────
namespace {
std::string popText(u32 pop) {
    if (pop >= 1000000) { char b[32]; std::snprintf(b, sizeof b, "%.1f Mio. Einwohner", pop / 1e6); for (char& c : b) if (c == '.') { c = ','; break; } return b; }
    if (pop >= 1000) { char b[32]; std::snprintf(b, sizeof b, "%u.%03u Einwohner", pop / 1000, pop % 1000); return b; }
    if (pop > 0) return std::to_string(pop) + " Einwohner";
    return "";
}
const char* clsText(u8 c) { return c >= 3 ? "Großstadt" : c == 2 ? "Stadt" : c == 1 ? "Dorf" : "Weiler"; }
void popUtf8(std::string& s) {   // letztes Zeichen (UTF-8) löschen
    if (s.empty()) return;
    size_t i = s.size() - 1;
    while (i > 0 && ((u8)s[i] & 0xC0) == 0x80) --i;
    s.erase(i);
}
} // namespace

void WorldMap::searchLayout(u32 sw, u32 sh, f32& bx, f32& by, f32& bw, f32& bh, f32& rowH) const {
    (void)sw;
    const f32 s = (f32)sh / 1080.f;
    bw = std::min(560.f * s, m_rw * 0.7f);
    bh = (m_searchOpen ? 62.f : 50.f) * s;
    bx = m_rx + (m_rw - bw) * 0.5f;
    by = m_ry + 26.f * s;
    rowH = 44.f * s;
}

bool WorldMap::searchInput(Window& win, u32 sw, u32 sh, f64& outLat, f64& outLon) {
    f32 bx, by, bw, bh, rowH;
    searchLayout(sw, sh, bx, by, bw, bh, rowH);
    f32 mx, my;
    win.mousePosPixels(mx, my);
    const bool overBox = mx >= bx && mx <= bx + bw && my >= by && my <= by + bh;
    const f32 ly = by + bh + 8.f * (f32)sh / 1080.f;
    const bool overList = m_searchOpen && !m_hits.empty() && mx >= bx && mx <= bx + bw && my >= ly && my <= ly + rowH * (f32)m_hits.size();
    m_searchHover = overBox || overList;
    // öffnen: Klick aufs Feld oder Strg+F (Buchstaben wie M bleiben sonst Tasten der Karte)
    if (!m_searchOpen) {
        const bool ctrl = (SDL_GetModState() & KMOD_CTRL) != 0;
        if ((overBox && win.leftClicked()) || (ctrl && win.keyPressed(SDL_SCANCODE_F))) {
            m_searchOpen = true; m_query.clear(); m_sel = 0; m_hitsFor = "\x01";
        }
        if (!m_searchOpen) return false;
    } else {
        if (!(SDL_GetModState() & KMOD_CTRL)) m_query += win.typedText();
        if (win.keyPressed(SDL_SCANCODE_BACKSPACE)) popUtf8(m_query);
        if (m_query.size() > 60) m_query.resize(60);
    }
    // live suchen, sobald sich die Eingabe ändert (und die Liste geladen ist)
    if (m_search && m_search->ready() && m_query != m_hitsFor) {
        m_hitsFor = m_query;
        m_hits.clear();
        for (const PlaceHit& h : m_search->find(m_query, 10)) m_hits.push_back({ h.name, h.lat, h.lon, h.cls, h.population });
        m_sel = 0;
    }
    if (!m_hits.empty()) {
        if (win.keyPressed(SDL_SCANCODE_DOWN)) m_sel = (m_sel + 1) % (int)m_hits.size();
        if (win.keyPressed(SDL_SCANCODE_UP))   m_sel = (m_sel + (int)m_hits.size() - 1) % (int)m_hits.size();
        if (overList) m_sel = std::clamp((int)((my - ly) / rowH), 0, (int)m_hits.size() - 1);
        const bool pick = win.keyPressed(SDL_SCANCODE_RETURN) || win.keyPressed(SDL_SCANCODE_KP_ENTER) || (overList && win.leftClicked());
        if (pick) {
            const Hit& h = m_hits[(size_t)std::clamp(m_sel, 0, (int)m_hits.size() - 1)];
            outLat = h.lat; outLon = h.lon;
            closeSearch();
            return true;
        }
    }
    return false;
}

void WorldMap::drawSearch(UiRenderer& ui, u32 sw, u32 sh) {
    if (!m_stFont || !bgfx::isValid(m_stPanel)) return;
    const f32 s = (f32)sh / 1080.f;
    f32 bx, by, bw, bh, rowH;
    searchLayout(sw, sh, bx, by, bw, bh, rowH);
    m_caretT += 1.0 / 60.0;
    TextStyle title;
    title.color = { 1.f, 0.93f, 0.80f, 1.f };
    title.outline = { 0.18f, 0.08f, 0.03f, 0.95f };
    title.outlineWidth = 0.16f;
    // Feld: Steinrahmen wie das Menü, innen dunkel eingelassen, Zahnräder an den Seiten
    if (bgfx::isValid(m_stGear)) {
        ui.image({ bx + 4.f * s, by + bh * 0.5f }, glm::vec2(44.f * s), (f32)m_caretT * 0.4f, m_stGear, { 1, 1, 1, 1 });
        ui.image({ bx + bw - 4.f * s, by + bh * 0.5f }, glm::vec2(44.f * s), -(f32)m_caretT * 0.4f, m_stGear, { 1, 1, 1, 1 });
    }
    ui.nineSlice(bx, by, bw, bh, m_stPanel, { 256, 256 }, 72.f, 22.f * s, { 1, 1, 1, 1 });
    const f32 ix = bx + 24.f * s, iy = by + 12.f * s, iw = bw - 48.f * s, ih = bh - 24.f * s;
    ui.rect(ix, iy, iw, ih, { 0.06f, 0.05f, 0.04f, m_searchOpen ? 0.88f : 0.70f });
    ui.rect(ix, iy + ih - 2.f * s, iw, 2.f * s, { 0.78f, 0.47f, 0.22f, m_searchOpen ? 1.f : 0.5f });   // Kupferkante
    const f32 fs = (m_searchOpen ? 24.f : 21.f) * s;
    if (!m_searchOpen) {
        TextStyle hint = title; hint.color = { 0.86f, 0.80f, 0.70f, 0.9f };
        m_stFont->drawCentered(ui, ix + iw * 0.5f, iy + ih * 0.5f, fs, "Ort suchen …   (Klick oder Strg+F)", hint);
        return;
    }
    const f32 tx = ix + 12.f * s, ty = iy + ih * 0.5f - m_stFont->lineHeight(fs) * 0.5f;
    if (m_query.empty()) {
        TextStyle hint = title; hint.color = { 0.75f, 0.70f, 0.62f, 0.7f };
        m_stFont->draw(ui, tx, ty, fs, "Ortsname eingeben …", hint);
    } else m_stFont->draw(ui, tx, ty, fs, m_query, title);
    if (std::fmod(m_caretT, 1.0) < 0.55) {   // blinkender Strich
        const f32 cx = tx + (m_query.empty() ? 0.f : m_stFont->measure(m_query, fs)) + 2.f * s;
        ui.rect(cx, iy + ih * 0.18f, 2.f * s, ih * 0.64f, { 1.f, 0.85f, 0.6f, 1.f });
    }
    // Trefferliste
    const f32 ly = by + bh + 8.f * s;
    if (m_search && !m_search->ready()) {
        TextStyle hint = title; hint.color = { 0.9f, 0.85f, 0.75f, 0.9f };
        ui.nineSlice(bx, ly, bw, rowH + 20.f * s, m_stPanel, { 256, 256 }, 72.f, 18.f * s, { 1, 1, 1, 0.95f });
        m_stFont->drawCentered(ui, bx + bw * 0.5f, ly + (rowH + 20.f * s) * 0.5f, 19.f * s, "Ortsliste wird geladen …", hint);
        return;
    }
    if (m_hits.empty()) {
        if (m_query.size() >= 2) {
            TextStyle hint = title; hint.color = { 0.9f, 0.85f, 0.75f, 0.9f };
            ui.nineSlice(bx, ly, bw, rowH + 20.f * s, m_stPanel, { 256, 256 }, 72.f, 18.f * s, { 1, 1, 1, 0.95f });
            m_stFont->drawCentered(ui, bx + bw * 0.5f, ly + (rowH + 20.f * s) * 0.5f, 19.f * s, "Kein Ort gefunden", hint);
        }
        return;
    }
    const f32 lh = rowH * (f32)m_hits.size();
    ui.nineSlice(bx, ly - 10.f * s, bw, lh + 20.f * s, m_stPanel, { 256, 256 }, 72.f, 18.f * s, { 1, 1, 1, 0.97f });
    ui.rect(bx + 14.f * s, ly, bw - 28.f * s, lh, { 0.07f, 0.06f, 0.05f, 0.82f });
    for (size_t i = 0; i < m_hits.size(); ++i) {
        const Hit& h = m_hits[i];
        const f32 ry = ly + rowH * (f32)i;
        if ((int)i == m_sel) {
            ui.rect(bx + 14.f * s, ry, bw - 28.f * s, rowH, { 0.55f, 0.32f, 0.14f, 0.55f });
            ui.rect(bx + 14.f * s, ry, 4.f * s, rowH, { 0.95f, 0.65f, 0.30f, 1.f });
        } else if (i > 0) ui.rect(bx + 24.f * s, ry, bw - 48.f * s, 1.f * s, { 0.6f, 0.45f, 0.3f, 0.25f });
        const f32 nfs = 21.f * s;
        m_stFont->draw(ui, bx + 30.f * s, ry + rowH * 0.5f - m_stFont->lineHeight(nfs) * 0.5f, nfs, h.name, title);
        std::string info = clsText(h.cls);
        const std::string pt = popText(h.pop);
        if (!pt.empty()) info += " · " + pt;
        TextStyle sub = title; sub.color = { 0.80f, 0.74f, 0.64f, 0.95f }; sub.outlineWidth = 0.12f;
        const f32 ifs = 15.f * s;
        const f32 iw2 = m_stFont->measure(info, ifs);
        m_stFont->draw(ui, bx + bw - 30.f * s - iw2, ry + rowH * 0.5f - m_stFont->lineHeight(ifs) * 0.5f, ifs, info, sub);
    }
}

void WorldMap::drawMap(UiRenderer& ui, u32 sw, u32 sh, f64 lat, f64 lon, f32 ang) {
    mapRect(sw, sh, m_rx, m_ry, m_rw, m_rh);
    ui.rect(0, 0, (f32)sw, (f32)sh, { 0.05f, 0.07f, 0.09f, 0.45f });   // leicht abdunkeln
    const f32 x = m_rx, y = m_ry, w = m_rw, h = m_rh;
    const f32 s = (f32)sh / 1080.f;
    // Rahmen im Menüstil: Steinrahmen mit Kupferecken, Zahnräder an zwei Ecken
    if (bgfx::isValid(m_stPanel)) {
        const f32 fr = 30.f * s;
        const f32 tt = (f32)SDL_GetTicks64() / 1000.f;
        if (bgfx::isValid(m_stGear)) {
            ui.image({ x - fr * 0.4f, y + h + fr * 0.4f }, glm::vec2(96.f * s), tt * 0.3f, m_stGear, { 1, 1, 1, 1 });
            ui.image({ x - fr * 0.1f, y + h - 70.f * s }, glm::vec2(62.f * s), -tt * 0.3f * 96.f / 62.f, m_stGear, { 1, 1, 1, 1 });
        }
        ui.nineSlice(x - fr, y - fr, w + 2.f * fr, h + 2.f * fr, m_stPanel, { 256, 256 }, 72.f, 56.f * s, { 1, 1, 1, 1 });
        ui.rect(x - 3 * s, y - 3 * s, w + 6 * s, h + 6 * s, { 0.10f, 0.08f, 0.06f, 1 });
    } else {
        ui.rect(x - 6 * s, y - 6 * s, w + 12 * s, h + 12 * s, { 0.10f, 0.13f, 0.18f, 1 });
        ui.rect(x - 3 * s, y - 3 * s, w + 6 * s, h + 6 * s, { 0.62f, 0.70f, 0.78f, 1 });
    }
    if (worldReady() && bgfx::isValid(m_mapProgram)) {
        const f32 hl = (f32)(180.0 / m_zoom), hb = (f32)(90.0 / m_zoom);
        const glm::vec2 uv0((f32)m_cLon - hl, (f32)m_cLat + hb), uv1((f32)m_cLon + hl, (f32)m_cLat - hb);   // Länge/Breite der Ecken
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
        (void)zoomFade;
        pass(BGFX_INVALID_HANDLE, m_det, 0.f, 1.f);   // ganze Welt als Grundlage
        // Kacheln von grob nach fein darüber (jeweils weich eingeblendet)
        const int Lmax = levelForZoom(m_zoom);
        const f64 hl2 = 180.0 / m_zoom, hb2 = 90.0 / m_zoom;
        const f64 vLon0 = m_cLon - hl2, vLon1 = m_cLon + hl2, vLat0 = m_cLat + hb2, vLat1 = m_cLat - hb2;
        for (int L = std::max(2, Lmax - 5); L <= Lmax; ++L) {
            const f64 T = 180.0 / (f64)(1 << L);
            const i64 tx0 = (i64)std::floor((vLon0 + 180.0) / T), tx1 = (i64)std::floor((vLon1 + 180.0) / T);
            const i64 ty0 = std::max<i64>((i64)std::floor((90.0 - vLat0) / T), 0);
            const i64 ty1 = std::min<i64>((i64)std::floor((90.0 - vLat1) / T), (1 << L) - 1);
            for (i64 ty = ty0; ty <= ty1; ++ty)
                for (i64 tx = tx0; tx <= tx1; ++tx) {
                    auto it = m_tiles.find(tileKey(L, tx, ty));
                    if (it == m_tiles.end()) continue;
                    it->second.lastUse = m_frame;
                    // Kachel in Grad (ungewickelt) → Bildschirm, am Kartenrand abschneiden
                    const f64 a0 = -180.0 + tx * T, a1 = a0 + T, b0 = 90.0 - ty * T, b1 = b0 - T;
                    const f64 c0 = std::max(a0, vLon0), c1 = std::min(a1, vLon1);
                    const f64 d0 = std::min(b0, vLat0), d1 = std::max(b1, vLat1);
                    if (c1 <= c0 || d0 <= d1) continue;
                    const f32 sx0 = x + (f32)((c0 - vLon0) / (vLon1 - vLon0)) * w, sx1 = x + (f32)((c1 - vLon0) / (vLon1 - vLon0)) * w;
                    const f32 sy0 = y + (f32)((vLat0 - d0) / (vLat0 - vLat1)) * h, sy1 = y + (f32)((vLat0 - d1) / (vLat0 - vLat1)) * h;
                    const f32 in = 1.f / 258.f, sc = 256.f / 258.f;
                    const glm::vec2 t0(in + sc * (f32)((c0 - a0) / T), in + sc * (f32)((b0 - d0) / T));
                    const glm::vec2 t1(in + sc * (f32)((c1 - a0) / T), in + sc * (f32)((b0 - d1) / T));
                    const f32 fa = it->second.fade;
                    ui.rect(sx0, sy0, sx1 - sx0, sy1 - sy0, { 1, 1, 1, fa * fa * (3.f - 2.f * fa) }, it->second.tex, t0, t1);
                }
        }
    } else {
        ui.rect(x, y, w, h, { 0.16f, 0.36f, 0.55f, 1 });
    }
    // Flüsse aus den Flussdaten (vollständig, nicht nur dort, wo schon Blöcke gebaut sind)
    if (worldReady() && riverSegments && m_zoom >= 12.0) {
        const f64 hl3 = 180.0 / m_zoom, hb3 = 90.0 / m_zoom;
        const f64 vLon0 = m_cLon - hl3, vLon1 = m_cLon + hl3, vLat0 = m_cLat + hb3, vLat1 = m_cLat - hb3;
        const f64 pxPerDegX = w / (vLon1 - vLon0), pxPerDegY = h / (vLat0 - vLat1);
        const f64 mPerPx = 111320.0 / pxPerDegY;
        std::vector<glm::vec2> corners;
        std::vector<glm::vec4> cols;
        riverSegments(vLat1, vLon0, vLat0, vLon1, [&](f64 la0, f64 lo0, f64 la1, f64 lo1, f32 halfW) {
            const glm::vec2 a(x + (f32)((lo0 - vLon0) * pxPerDegX), y + (f32)((vLat0 - la0) * pxPerDegY));
            const glm::vec2 b(x + (f32)((lo1 - vLon0) * pxPerDegX), y + (f32)((vLat0 - la1) * pxPerDegY));
            glm::vec2 d = b - a;
            const f32 l = glm::length(d);
            if (l < 0.01f) return;
            const f32 half = std::max(1.0f, (f32)(halfW / mPerPx));   // mindestens 2 Pixel breit
            const glm::vec2 n = glm::vec2(-d.y, d.x) / l * half;
            d = d / l * half * 0.6f;   // Enden leicht verlängern (keine Lücken an Knicken)
            corners.insert(corners.end(), { a - d + n, b + d + n, b + d - n, a - d - n });
            cols.push_back({ 0.20f, 0.42f, 0.78f, 1.f });
        });
        if (!corners.empty()) ui.polys(corners, cols);
    }
    // Figur auf der Karte
    f32 px, py;
    if (latLonToScreen(lat, lon, px, py) && px >= x && px <= x + w && py >= y && py <= y + h)
        ui.arrow({ px, py }, ang, 10.f * s, { 1.f, 0.30f, 0.32f, 1 }, { 0.20f, 0.02f, 0.05f, 1 });
    drawSearch(ui, sw, sh);
    {   // Schließen-Knopf oben rechts (wie die Menüknöpfe: wächst und leuchtet beim Überfahren)
        const glm::vec4 r = closeRect(sw, sh);
        const f32 hv = m_closeHover, grow = 1.f + 0.08f * hv;
        const glm::vec4 g(r.x - r.z * (grow - 1.f) * 0.5f, r.y - r.w * (grow - 1.f) * 0.5f, r.z * grow, r.w * grow);
        const f32 k = r.w / 58.f;
        if (bgfx::isValid(m_stGlow) && hv > 0.01f)
            ui.nineSlice(g.x - 16 * k, g.y - 16 * k, g.z + 32 * k, g.w + 32 * k, m_stGlow, { 128, 64 }, 30.f, 30.f * k, { 0.95f, 0.22f, 0.26f, 0.55f * hv });
        const f32 lit = 1.f + 0.18f * hv;
        if (bgfx::isValid(m_stButton)) ui.nineSlice(g.x, g.y, g.z, g.w, m_stButton, { 256, 96 }, 40.f, 22.f * k, { lit, lit, lit, 1 });
        else ui.rect(g.x, g.y, g.z, g.w, { 0.75f * lit, 0.18f, 0.16f, 1 });
        if (m_stFont) {
            TextStyle t;
            t.color = { 0.97f, 0.98f, 1.f, 1.f };
            t.outline = { 0.18f, 0.02f, 0.05f, 0.95f };
            t.outlineWidth = 0.16f;
            m_stFont->drawCentered(ui, g.x + g.z * 0.5f, g.y + g.w * 0.5f, 30.f * k * grow, "X", t);
        }
    }
}

glm::vec4 WorldMap::closeRect(u32 sw, u32 sh) const {
    f32 x, y, w, h;
    mapRect(sw, sh, x, y, w, h);
    const f32 s = (f32)sh / 1080.f, b = 40.f * s;   // etwas kleiner (wie bei allen Fenstern)
    return { x + w + 30.f * s - b * 0.75f, y - 30.f * s - b * 0.25f, b, b };
}

} // namespace wg
