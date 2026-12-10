#include "RoadNet.h"
#include "core/Log.h"
#include "terrain/DetailPatch.h"

#include <SDL.h>
#include <curl/curl.h>
#include <zstd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>

namespace fs = std::filesystem;

namespace wg {

namespace {

constexpr const char* kRoadsUrl = "https://github.com/simplemusic-repo/WorldGame/releases/download/road-data/roads.bin";
constexpr f32 kCell = 1000.f;        // Raster der Linien (m)
constexpr f32 kStep = 6.f;           // Punktabstand nach dem Verdichten (m)
constexpr i32 kRadiusTiles = 1;      // Kacheln um den Spieler (1° ≈ 111 km: 3 × 3 reicht weit über die Sicht)

size_t toVec(void* p, size_t s, size_t n, void* u) {
    auto* v = (std::vector<u8>*)u;
    v->insert(v->end(), (u8*)p, (u8*)p + s * n);
    return s * n;
}

// Bytes [from, from+len) aus der Datei holen: lokal (WG_ROADS, für Tests) oder per HTTP-Range
size_t hdrTotal(char* b, size_t s, size_t n, void* u) {
    // "Content-Range: bytes 0-19/317362902" → Gesamtgröße der Datei
    const std::string h(b, s * n);
    if (h.size() > 14 && (h.compare(0, 14, "Content-Range:") == 0 || h.compare(0, 14, "content-range:") == 0)) {
        const size_t sl = h.find('/');
        if (sl != std::string::npos) *(u64*)u = std::strtoull(h.c_str() + sl + 1, nullptr, 10);
    }
    return s * n;
}

bool fetchRange(const std::string& url, u64 from, u64 len, std::vector<u8>& out, u64* total = nullptr) {
    out.clear();
    if (const char* local = std::getenv("WG_ROADS")) {
        FILE* f = std::fopen(local, "rb");
        if (!f) return false;
        out.resize((size_t)len);
#ifdef _WIN32
        _fseeki64(f, (long long)from, SEEK_SET);
#else
        fseeko(f, (off_t)from, SEEK_SET);
#endif
        const size_t got = std::fread(out.data(), 1, (size_t)len, f);
        std::fclose(f);
        out.resize(got);
        if (total) { std::error_code ec; *total = (u64)fs::file_size(local, ec); }
        return got == len;
    }
    CURL* curl = curl_easy_init();
    if (!curl) return false;
    char range[64];
    std::snprintf(range, sizeof range, "%llu-%llu", (unsigned long long)from, (unsigned long long)(from + len - 1));
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "WorldGame/0.1");
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 512L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 30L);
    curl_easy_setopt(curl, CURLOPT_RANGE, range);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, toVec);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &out);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    if (total) {
        *total = 0;
        curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, hdrTotal);
        curl_easy_setopt(curl, CURLOPT_HEADERDATA, total);
    }
    const CURLcode rc = curl_easy_perform(curl);
    curl_easy_cleanup(curl);
    if (rc != CURLE_OK) {
        WG_LOG_WARN("Straßen: Laden fehlgeschlagen (%s)", curl_easy_strerror(rc));
        return false;
    }
    if (out.size() > len) out.resize((size_t)len);   // Server ohne Range-Unterstützung: Anfang genügt nicht
    return out.size() == len;
}

bool readFile(const std::string& p, std::vector<u8>& out) {
    FILE* f = std::fopen(p.c_str(), "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    const long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    out.resize(n > 0 ? (size_t)n : 0);
    const bool ok = n > 0 && std::fread(out.data(), 1, out.size(), f) == out.size();
    std::fclose(f);
    return ok;
}

void writeFile(const std::string& p, const std::vector<u8>& d) {
    const std::string part = p + ".part";
    if (FILE* f = std::fopen(part.c_str(), "wb")) {
        std::fwrite(d.data(), 1, d.size(), f);
        std::fclose(f);
        std::error_code ec;
        fs::rename(part, p, ec);
    }
}

struct Reader {
    const u8* p; const u8* e;
    bool ok = true;
    u64 var() {
        u64 v = 0; int s = 0;
        while (p < e) {
            const u8 b = *p++;
            v |= (u64)(b & 0x7F) << s;
            if (!(b & 0x80)) return v;
            s += 7;
            if (s > 63) break;
        }
        ok = false;
        return 0;
    }
    i64 zz() { const u64 v = var(); return (v & 1) ? -(i64)((v + 1) >> 1) : (i64)(v >> 1); }
    u8 byte() { if (p < e) return *p++; ok = false; return 0; }
};

// Glättung und Steigung je Klasse
} // namespace

RoadNet::~RoadNet() { shutdown(); }

void RoadNet::start(WorldData* world, const WorldOrigin& origin) {
    shutdown();
    m_world = world;
    m_origin = origin;
    m_url = kRoadsUrl;
    char* base = SDL_GetPrefPath("WorldGame", "WorldGame");
    m_root = std::string(base ? base : "./") + "roads";
    if (base) SDL_free(base);
    std::error_code ec;
    fs::create_directories(m_root, ec);
    if (!m_indexOk) m_indexFailed = false;   // neuer Start: gleich versuchen
    {   // neuer Ursprung: alles neu umrechnen (Dateien im Zwischenspeicher bleiben)
        std::lock_guard<std::mutex> lk(m_qMutex);
        m_state.clear(); m_queue.clear(); m_changed.clear(); m_retryAt.clear();
    }
    m_ready = 0; m_failed = 0;
    m_quit = false;
    m_thread = std::thread([this] { loader(); });
}

void RoadNet::shutdown() {
    if (m_thread.joinable()) {
        {
            std::lock_guard<std::mutex> lk(m_qMutex);
            m_quit = true;
        }
        m_qCv.notify_all();
        m_thread.join();
    }
    std::unique_lock<std::shared_mutex> lk(m_tilesMutex);
    m_tiles.clear();
}

void RoadNet::update(const glm::vec3& focus) {
    if (!m_thread.joinable()) return;
    f64 lat, lon;
    m_origin.toLatLon(focus, lat, lon);
    const i32 tx = (i32)std::floor(lon / m_tileDeg), ty = (i32)std::floor(lat / m_tileDeg);
    // Nachbarkacheln erst, wenn man ihnen nahe kommt (Rand < 0,25°)
    const f64 fx = lon / m_tileDeg - tx, fy = lat / m_tileDeg - ty;
    std::vector<std::pair<f64, u64>> want;
    for (i32 dy = -kRadiusTiles; dy <= kRadiusTiles; ++dy)
        for (i32 dx = -kRadiusTiles; dx <= kRadiusTiles; ++dx) {
            const f64 ex = dx < 0 ? fx : dx > 0 ? 1.0 - fx : 0.0;
            const f64 ey = dy < 0 ? fy : dy > 0 ? 1.0 - fy : 0.0;
            if (ex > 0.25 || ey > 0.25) continue;
            want.push_back({ ex + ey, tkey(tx + dx, ty + dy) });
        }
    std::sort(want.begin(), want.end());
    bool added = false;
    {
        std::lock_guard<std::mutex> lk(m_qMutex);
        const u64 now = SDL_GetTicks64();
        for (auto& [d, k] : want) {
            auto st = m_state.find(k);
            if (st != m_state.end() && !(st->second == 3 && now >= m_retryAt[k])) continue;
            m_state[k] = 1;
            m_queue.push_back(k);
            added = true;
        }
    }
    if (added) m_qCv.notify_all();
    m_lastTx = tx; m_lastTy = ty;
}

void RoadNet::requestArea(f64 lat0, f64 lon0, f64 lat1, f64 lon1) {
    if (!m_thread.joinable()) return;
    const i32 tx0 = (i32)std::floor(std::min(lon0, lon1) / m_tileDeg), tx1 = (i32)std::floor(std::max(lon0, lon1) / m_tileDeg);
    const i32 ty0 = (i32)std::floor(std::min(lat0, lat1) / m_tileDeg), ty1 = (i32)std::floor(std::max(lat0, lat1) / m_tileDeg);
    if ((tx1 - tx0 + 1) * (ty1 - ty0 + 1) > 30) return;   // zu weit herausgezoomt
    bool added = false;
    {
        std::lock_guard<std::mutex> lk(m_qMutex);
        for (i32 ty = ty0; ty <= ty1; ++ty)
            for (i32 tx = tx0; tx <= tx1; ++tx) {
                const u64 k = tkey(tx, ty);
                if (m_state.count(k)) continue;
                m_state[k] = 1;
                m_queue.push_back(k);   // hinten an: Kacheln um den Spieler gehen vor
                added = true;
            }
    }
    if (added) m_qCv.notify_all();
}

bool RoadNet::takeChanged(std::vector<glm::vec4>& areas) {
    std::lock_guard<std::mutex> lk(m_qMutex);
    if (m_changed.empty()) return false;
    areas.swap(m_changed);
    m_changed.clear();
    return true;
}

void RoadNet::query(f32 x0, f32 z0, f32 x1, f32 z1, std::vector<RoadSeg>& out) const {
    std::shared_lock<std::shared_mutex> lk(m_tilesMutex);
    if (m_tiles.empty()) return;
    const i32 cx0 = (i32)std::floor(x0 / kCell), cx1 = (i32)std::floor(x1 / kCell);
    const i32 cz0 = (i32)std::floor(z0 / kCell), cz1 = (i32)std::floor(z1 / kCell);
    std::vector<u32> seen;
    for (const auto& [k, t] : m_tiles) {
        if (!t || t->x1 < x0 || t->x0 > x1 || t->z1 < z0 || t->z0 > z1) continue;
        seen.clear();
        for (i32 cz = cz0; cz <= cz1; ++cz)
            for (i32 cx = cx0; cx <= cx1; ++cx) {
                auto it = t->cells.find(((u64)(u32)cx << 32) | (u32)cz);
                if (it == t->cells.end()) continue;
                for (u32 i : it->second) seen.push_back(i);
            }
        std::sort(seen.begin(), seen.end());
        seen.erase(std::unique(seen.begin(), seen.end()), seen.end());
        for (u32 i : seen) {
            Line& l = *t->lines[i];
            const f32 pad = roadHalfWidth(l.type) + 24.f;
            if (l.mx.x + pad < x0 || l.mn.x - pad > x1 || l.mx.y + pad < z0 || l.mn.y - pad > z1) continue;
            std::call_once(l.once, [&] { buildProfile(l, *t); });
            for (const RoadSeg& s : l.segs) {
                if (std::max(s.a.x, s.b.x) + pad < x0 || std::min(s.a.x, s.b.x) - pad > x1 ||
                    std::max(s.a.y, s.b.y) + pad < z0 || std::min(s.a.y, s.b.y) - pad > z1) continue;
                out.push_back(s);
            }
        }
    }
}

void RoadNet::mapLines(f64 lon0, f64 lat0, f64 lon1, f64 lat1,
                       const std::function<void(u8, const std::vector<glm::vec2>&)>& fn) const {
    std::shared_lock<std::shared_mutex> lk(m_tilesMutex);
    for (const auto& [k, t] : m_tiles)
        for (const Tile::MapLine& m : t->map) {
            if (m.mx.x < lon0 || m.mn.x > lon1 || m.mx.y < lat0 || m.mn.y > lat1) continue;
            fn(m.type, m.ll);
        }
}

std::string RoadNet::status() const {
    char b[96];
    std::snprintf(b, sizeof b, "Strassen %d%s", m_ready.load(), m_indexFailed ? " (offline)" : "");
    return b;
}

bool RoadNet::ensureIndex() {
    if (m_indexOk) return true;
    if (m_indexFailed) {
        if (SDL_GetTicks64() - m_failT < 20000) return false;   // gleich noch einmal versuchen
        m_indexFailed = false;
    }
    auto fail = [&](const char* why) {
        m_indexFailed = true; m_failT = SDL_GetTicks64();
        WG_LOG_WARN("Straßen: %s – neuer Versuch in 20 s", why);
        return false;
    };
    // Kopf immer frisch holen: die Gesamtgröße kennzeichnet den Stand der Datei. Der Zwischenspeicher
    // liegt je Stand in einem eigenen Ordner (ein alter Index passt nicht zu neuen Daten)
    std::vector<u8> h20;
    u64 total = 0;
    const std::string stampPath = m_root + "/stand.txt";
    if (fetchRange(m_url, 0, 20, h20, &total) && h20.size() == 20 && std::memcmp(h20.data(), "WGRD", 4) == 0) {
        if (total == 0) total = 1;   // Server ohne Angabe: ein fester Ordner
        if (FILE* f = std::fopen(stampPath.c_str(), "wb")) { std::fprintf(f, "%llu", (unsigned long long)total); std::fclose(f); }
    } else {
        h20.clear();
        if (FILE* f = std::fopen(stampPath.c_str(), "rb")) {   // offline: letzter bekannter Stand
            unsigned long long t = 0;
            if (std::fscanf(f, "%llu", &t) == 1) total = t;
            std::fclose(f);
        }
        if (!total) return fail("keine Daten erreichbar");
    }
    m_dir = m_root + "/" + std::to_string(total);
    std::error_code ec;
    fs::create_directories(m_dir, ec);
    const std::string idxPath = m_dir + "/index.bin";
    std::vector<u8> head;
    if (!readFile(idxPath, head) || head.size() < 20 || std::memcmp(head.data(), "WGRD", 4) != 0) {
        if (h20.empty()) return fail("keine Daten erreichbar");
        u32 n = 0;
        std::memcpy(&n, h20.data() + 8, 4);
        std::vector<u8> idx;
        if (!fetchRange(m_url, 20, (u64)n * 20, idx)) return fail("Index nicht geladen");
        head = h20;
        head.insert(head.end(), idx.begin(), idx.end());
        writeFile(idxPath, head);
    }
    u32 ver = 0, n = 0;
    std::memcpy(&ver, head.data() + 4, 4);
    std::memcpy(&n, head.data() + 8, 4);
    std::memcpy(&m_tileDeg, head.data() + 12, 4);
    std::memcpy(&m_unitsPerDeg, head.data() + 16, 4);
    m_version = ver;
    if ((ver != 2 && ver != 3) || head.size() < 20 + (size_t)n * 20) { std::error_code e2; fs::remove(idxPath, e2); return fail("Index unbrauchbar"); }
    for (u32 i = 0; i < n; ++i) {
        const u8* e = head.data() + 20 + (size_t)i * 20;
        i32 tx, ty; u64 off; u32 sz;
        std::memcpy(&tx, e, 4); std::memcpy(&ty, e + 4, 4); std::memcpy(&off, e + 8, 8); std::memcpy(&sz, e + 16, 4);
        m_index[tkey(tx, ty)] = { off, sz };
    }
    m_indexOk = true;
    WG_LOG_INFO("Straßen: Index mit %u Kacheln", n);
    return true;
}

bool RoadNet::fetchTile(i32 tx, i32 ty, std::vector<u8>& blob) {
    auto it = m_index.find(tkey(tx, ty));
    if (it == m_index.end()) { blob.clear(); return true; }   // Kachel ohne Straßen (Meer, Wüste)
    char name[64];
    std::snprintf(name, sizeof name, "/t_%d_%d.zst", tx, ty);
    const std::string p = m_dir + name;
    if (readFile(p, blob) && blob.size() == it->second.size) return true;
    if (!fetchRange(m_url, it->second.off, it->second.size, blob)) return false;
    writeFile(p, blob);
    return true;
}

std::shared_ptr<RoadNet::Tile> RoadNet::decodeTile(i32 tx, i32 ty, const std::vector<u8>& blob) const {
    auto tile = std::make_shared<Tile>();
    // Gebiet der Kachel in Weltmetern
    {
        const glm::vec3 a = m_origin.toLocal((f64)ty * m_tileDeg, (f64)tx * m_tileDeg, 0.0);
        const glm::vec3 b = m_origin.toLocal((f64)(ty + 1) * m_tileDeg, (f64)(tx + 1) * m_tileDeg, 0.0);
        tile->x0 = std::min(a.x, b.x) - 200.f; tile->x1 = std::max(a.x, b.x) + 200.f;
        tile->z0 = std::min(a.z, b.z) - 200.f; tile->z1 = std::max(a.z, b.z) + 200.f;
    }
    if (blob.empty()) return tile;
    const size_t rawSize = ZSTD_getFrameContentSize(blob.data(), blob.size());
    if (rawSize == ZSTD_CONTENTSIZE_ERROR || rawSize == ZSTD_CONTENTSIZE_UNKNOWN || rawSize > (64u << 20)) return tile;
    std::vector<u8> raw(rawSize);
    if (ZSTD_isError(ZSTD_decompress(raw.data(), raw.size(), blob.data(), blob.size()))) return tile;

    // Kopf: Gruppen, Linien, Punktzahlen
    Reader r{ raw.data(), raw.data() + raw.size() };
    struct LineHdr { u8 type; u32 n; i8 level; };
    std::vector<LineHdr> lines;
    const u64 groups = r.var();
    for (u64 g = 0; g < groups && r.ok; ++g) {
        const u8 t = r.byte();
        const i8 lvl = m_version >= 3 ? (i8)((i32)r.byte() - 8) : (i8)0;
        const u64 nl = r.var();
        for (u64 i = 0; i < nl && r.ok; ++i) lines.push_back({ t, (u32)r.var(), lvl });
    }
    if (!r.ok) return tile;
    u64 total = 0;
    for (const LineHdr& l : lines) total += l.n;
    // Ströme: erst alle x, dann alle y
    std::vector<i64> xs(total), ys(total);
    for (u64 i = 0; i < total && r.ok; ++i) xs[i] = r.zz();
    for (u64 i = 0; i < total && r.ok; ++i) ys[i] = r.zz();
    if (!r.ok) return tile;
    // Vorhersage rückgängig machen (wie im Baker)
    i64 lx = (i64)std::llround((f64)tx * m_tileDeg * m_unitsPerDeg);
    i64 ly = (i64)std::llround((f64)ty * m_tileDeg * m_unitsPerDeg);
    size_t q = 0;
    const f64 inv = 1.0 / m_unitsPerDeg;
    std::vector<glm::vec2> pts, llp;
    struct Pending { u8 type; std::vector<glm::vec2> pts, llp; i8 level = 0; };
    std::vector<Pending> pend;
    pend.reserve(lines.size());
    for (const LineHdr& l : lines) {
        pts.clear(); llp.clear();
        i64 px = lx + xs[q], py = ly + ys[q];
        i64 dx = 0, dy = 0;
        auto add = [&](i64 x, i64 y) {
            const glm::vec3 w = m_origin.toLocal((f64)y * inv, (f64)x * inv, 0.0);
            pts.push_back({ w.x, w.z });
            llp.push_back({ (f32)((f64)x * inv), (f32)((f64)y * inv) });
        };
        add(px, py);
        for (u32 k = 1; k < l.n; ++k) {
            const i64 ex = k >= 2 ? px + dx : px, ey = k >= 2 ? py + dy : py;
            const i64 x = ex + xs[q + k], y = ey + ys[q + k];
            dx = x - px; dy = y - py;
            px = x; py = y;
            add(x, y);
        }
        q += l.n;
        lx = px; ly = py;
        if (roadClass(l.type) == RSubway) continue;   // U-Bahn: tief unter der Stadt, nicht in der Welt
        pend.push_back({ l.type, pts, llp, l.level });
    }
    // Gleisfelder vereinfachen: kurze schräge Verbindungen zwischen zwei Gleisen (Weichenverbindungen) weglassen –
    // übrig bleiben ruhige, parallele Gleise statt eines Wirrwarrs
    std::vector<u8> drop(pend.size(), 0);
    {
        auto isMainRail = [](u8 t) { const u8 c = roadClass(t); return isRail(t) && c != RTram && c != RSubway; };
        // Richtung an einem Ende (über die ersten ~12 m), zeigt aus der Linie heraus
        auto endDir = [](const std::vector<glm::vec2>& p, int e) {
            const glm::vec2 E = e == 0 ? p.front() : p.back();
            glm::vec2 q = E;
            if (e == 0) { for (size_t i = 1; i < p.size(); ++i) { q = p[i]; if (glm::length(q - E) > 12.f) break; } }
            else { for (size_t i = p.size() - 1; i-- > 0;) { q = p[i]; if (glm::length(q - E) > 12.f) break; } }
            const glm::vec2 d = E - q;
            return glm::length(d) > 1e-3f ? glm::normalize(d) : glm::vec2(0.f);
        };
        // Richtung einer Linie nahe einem Punkt (falls sie ihn berührt): Abstand ≤ 1,5 m
        auto dirNear = [](const std::vector<glm::vec2>& p, glm::vec2 E, glm::vec2& d) {
            f32 best = 1.5f; bool ok = false;
            for (size_t i = 1; i < p.size(); ++i) {
                const glm::vec2 ab = p[i] - p[i - 1];
                const f32 l2 = glm::dot(ab, ab);
                if (l2 < 1e-6f) continue;
                const f32 t = std::clamp(glm::dot(E - p[i - 1], ab) / l2, 0.f, 1.f);
                const f32 dd = glm::length(E - (p[i - 1] + ab * t));
                if (dd <= best) { best = dd; d = ab / std::sqrt(l2); ok = true; }
            }
            return ok;
        };
        std::vector<size_t> rails;
        for (size_t i = 0; i < pend.size(); ++i) if (isMainRail(pend[i].type)) rails.push_back(i);
        for (size_t i : rails) {
            const auto& p = pend[i].pts;
            f32 len = 0.f;
            for (size_t k = 1; k < p.size(); ++k) len += glm::length(p[k] - p[k - 1]);
            if (len > 150.f || p.size() < 2) continue;
            int branchEnds = 0;
            for (int e = 0; e < 2; ++e) {
                const glm::vec2 E = e == 0 ? p.front() : p.back();
                const glm::vec2 out = endDir(p, e);
                bool touches = false, continues = false;
                for (size_t j : rails) {
                    if (j == i) continue;
                    glm::vec2 d;
                    if (!dirNear(pend[j].pts, E, d)) continue;
                    touches = true;
                    if (std::abs(glm::dot(d, out)) > 0.9994f) { continues = true; break; }   // gerade weiter (< 2°)
                }
                if (touches && !continues) ++branchEnds;
            }
            if (branchEnds == 2) drop[i] = 1;   // zweigt an beiden Enden schräg ab: Weichenverbindung
        }
    }
    for (size_t pi = 0; pi < pend.size(); ++pi) {
        if (drop[pi]) continue;
        const u8 ltype = pend[pi].type;
        const std::vector<glm::vec2>& pts = pend[pi].pts;
        const std::vector<glm::vec2>& llp = pend[pi].llp;
        if (!(ltype & kRoadTunnel)) {   // Tunnel nicht auf der Karte (liegen unter dem Gelände)
            Tile::MapLine ml{ ltype, llp[0], llp[0], llp };
            for (const glm::vec2& p : llp) { ml.mn = glm::min(ml.mn, p); ml.mx = glm::max(ml.mx, p); }
            tile->map.push_back(std::move(ml));
        }
        auto ln = std::make_unique<RoadNet::Line>();
        ln->type = ltype;
        ln->level = pend[pi].level;
        ln->hasLevel = m_version >= 3;
        ln->pts = pts;
        ln->mn = ln->mx = pts[0];
        for (const glm::vec2& p : pts) { ln->mn = glm::min(ln->mn, p); ln->mx = glm::max(ln->mx, p); }
        const u32 id = (u32)tile->lines.size();
        const i32 cx0 = (i32)std::floor((ln->mn.x - 40.f) / kCell), cx1 = (i32)std::floor((ln->mx.x + 40.f) / kCell);
        const i32 cz0 = (i32)std::floor((ln->mn.y - 40.f) / kCell), cz1 = (i32)std::floor((ln->mx.y + 40.f) / kCell);
        // nur Zellen, die die Linie wirklich berührt (lange Linien haben große Rechtecke)
        for (size_t i = 1; i < pts.size(); ++i) {
            const glm::vec2 a = pts[i - 1], b = pts[i];
            const i32 n = std::max(1, (i32)std::ceil(glm::length(b - a) / (kCell * 0.5f)));
            for (i32 s = 0; s <= n; ++s) {
                const glm::vec2 p = a + (b - a) * ((f32)s / (f32)n);
                for (i32 oz = -1; oz <= 1; ++oz)
                    for (i32 ox = -1; ox <= 1; ++ox) {
                        const i32 cx = (i32)std::floor((p.x + ox * 40.f) / kCell), cz = (i32)std::floor((p.y + oz * 40.f) / kCell);
                        if (cx < cx0 || cx > cx1 || cz < cz0 || cz > cz1) continue;
                        auto& v = tile->cells[((u64)(u32)cx << 32) | (u32)cz];
                        if (v.empty() || v.back() != id) v.push_back(id);
                    }
            }
        }
        tile->lines.push_back(std::move(ln));
    }
    return tile;
}

void RoadNet::buildProfile(Line& l, const Tile& tile) const {
    // enge Ecken runden (Chaikin, zweimal; Enden bleiben, damit Anschlüsse passen)
    std::vector<glm::vec2> pts = l.pts;
    for (int it = 0; it < 2 && pts.size() >= 3; ++it) {
        std::vector<glm::vec2> q;
        q.reserve(pts.size() * 2);
        q.push_back(pts.front());
        for (size_t i = 0; i + 1 < pts.size(); ++i) {
            const glm::vec2 a = pts[i], b = pts[i + 1];
            if (glm::length(b - a) < 3.f) { if (i + 1 == pts.size() - 1) q.push_back(b); continue; }
            if (i > 0) q.push_back(a * 0.75f + b * 0.25f);
            if (i + 2 < pts.size()) q.push_back(a * 0.25f + b * 0.75f);
        }
        q.push_back(pts.back());
        pts.swap(q);
    }
    // verdichten (alle ~6 m ein Punkt), Gelände abtasten
    std::vector<glm::vec2> dp;
    dp.push_back(pts[0]);
    for (size_t i = 1; i < pts.size(); ++i) {
        const glm::vec2 a = pts[i - 1], b = pts[i];
        const i32 n = std::max(1, (i32)std::ceil(glm::length(b - a) / kStep));
        for (i32 s = 1; s <= n; ++s) dp.push_back(a + (b - a) * ((f32)s / (f32)n));
    }
    // Straße dicht neben einem Gleis (Daten liegen fast aufeinander, die Fahrbahn ist breiter gezeichnet):
    // seitlich vom Gleis wegschieben, damit beide nebeneinander Platz haben
    const bool selfRail = isRail(l.type) && roadClass(l.type) != RTram && roadClass(l.type) != RSubway;
    const bool selfTram = isRail(l.type) && roadClass(l.type) == RTram;   // Straßenbahn: neben die Fahrbahn (nie darauf)
    if ((!isRail(l.type) || selfRail || selfTram) && dp.size() >= 2) {
        std::vector<std::pair<glm::vec2, glm::vec2>> rails;
        std::vector<f32> rneed;   // nötiger Abstand je Stück
        const f32 hwS = roadHalfWidth(l.type);
        // Straße: halbe Fahrbahn + Schotterbett + Abstand; Gleis neben Gleis: 4,5 m Gleismitte (jedes weicht zur Hälfte)
        const f32 need = selfRail ? 4.5f : selfTram ? hwS + 7.5f + 1.0f : hwS + 1.5f + 1.2f;   // Straßenbahn: größte Fahrbahn als Suchradius
        const f32 share = selfRail ? 0.5f : 1.f;
        const i32 cx0 = (i32)std::floor((l.mn.x - 30.f) / kCell), cx1 = (i32)std::floor((l.mx.x + 30.f) / kCell);
        const i32 cz0 = (i32)std::floor((l.mn.y - 30.f) / kCell), cz1 = (i32)std::floor((l.mx.y + 30.f) / kCell);
        std::vector<u32> cand;
        for (i32 cz = cz0; cz <= cz1; ++cz)
            for (i32 cx = cx0; cx <= cx1; ++cx) {
                auto it = tile.cells.find(((u64)(u32)cx << 32) | (u32)cz);
                if (it != tile.cells.end()) cand.insert(cand.end(), it->second.begin(), it->second.end());
            }
        std::sort(cand.begin(), cand.end());
        cand.erase(std::unique(cand.begin(), cand.end()), cand.end());
        for (u32 id : cand) {
            const Line& o = *tile.lines[id];
            if (&o == &l) continue;
            const u8 oc = roadClass(o.type);
            f32 oneed;
            if (selfTram) {
                if (isRail(o.type) || roadClass(o.type) == RMotorway) continue;
                oneed = roadHalfWidth(o.type) + hwS + 1.0f;
            } else {
                if (!isRail(o.type) || oc == RTram || oc == RSubway) continue;
                oneed = need;
            }
            if (o.mx.x + need < l.mn.x || o.mn.x - need > l.mx.x || o.mx.y + need < l.mn.y || o.mn.y - need > l.mx.y) continue;
            for (size_t j = 1; j < o.pts.size(); ++j) { rails.push_back({ o.pts[j - 1], o.pts[j] }); rneed.push_back(oneed); }
        }
        if (!rails.empty()) {
            // Gleisstücke in ein 32-m-Raster (sonst dauert das in Bahnhöfen ewig)
            std::unordered_map<u64, std::vector<u32>> rg;
            auto rkey = [](i32 x, i32 z) { return ((u64)(u32)x << 32) | (u32)z; };
            for (u32 k = 0; k < (u32)rails.size(); ++k) {
                const glm::vec2 a = rails[k].first, b = rails[k].second;
                const i32 x0 = (i32)std::floor((std::min(a.x, b.x) - need) / 32.f), x1 = (i32)std::floor((std::max(a.x, b.x) + need) / 32.f);
                const i32 z0 = (i32)std::floor((std::min(a.y, b.y) - need) / 32.f), z1 = (i32)std::floor((std::max(a.y, b.y) + need) / 32.f);
                for (i32 z = z0; z <= z1; ++z) for (i32 x = x0; x <= x1; ++x) rg[rkey(x, z)].push_back(k);
            }
            std::vector<glm::vec2> shift(dp.size(), glm::vec2(0.f));
            for (size_t i = 0; i < dp.size(); ++i) {
                const glm::vec2 dir = glm::normalize(dp[std::min(i + 1, dp.size() - 1)] - dp[i > 0 ? i - 1 : 0] + glm::vec2(1e-6f));
                const glm::vec2 nrm(-dir.y, dir.x);
                auto itc = rg.find(rkey((i32)std::floor(dp[i].x / 32.f), (i32)std::floor(dp[i].y / 32.f)));
                if (itc == rg.end()) continue;
                for (u32 k : itc->second) {
                    const glm::vec2 a = rails[k].first, b = rails[k].second;
                    const glm::vec2 ab = b - a;
                    const f32 l2 = glm::dot(ab, ab);
                    if (l2 < 1e-6f) continue;
                    if (std::abs(glm::dot(ab / std::sqrt(l2), dir)) < 0.8f) continue;   // nur entlang, nicht kreuzend
                    const f32 t = std::clamp(glm::dot(dp[i] - a, ab) / l2, 0.f, 1.f);
                    const glm::vec2 q = a + ab * t;
                    const f32 dd = glm::length(dp[i] - q);
                    const f32 nk = rneed[k];
                    if (dd >= nk) continue;
                    f32 sd = glm::dot(dp[i] - q, nrm) >= 0.f ? 1.f : -1.f;   // vom Gleis weg
                    if (dd < 0.05f) {
                        if (!selfTram) continue;   // genau aufeinander (Anschluss/Weiche): nicht schieben
                        sd = 1.f;                  // Straßenbahn mitten auf der Straße: an die linke Seite
                    }
                    const glm::vec2 push = nrm * (sd * (nk - dd) * share);
                    if (glm::length(push) > glm::length(shift[i])) shift[i] = push;
                }
            }
            // sanft verteilen (kein Knick an Anfang/Ende der Strecke)
            std::vector<glm::vec2> sm2(shift.size());
            for (size_t i = 0; i < shift.size(); ++i) {
                glm::vec2 acc(0.f); f32 w = 0.f;
                for (i32 k = -6; k <= 6; ++k) {
                    const i64 j = (i64)i + k;
                    if (j < 0 || j >= (i64)shift.size()) continue;
                    const f32 ww = 1.f - std::abs((f32)k) / 7.f;
                    acc += shift[(size_t)j] * ww; w += ww;
                }
                sm2[i] = acc / std::max(w, 1e-4f);
                if (glm::length(shift[i]) > glm::length(sm2[i])) sm2[i] = shift[i];
            }
            // Enden der Linie bleiben (Anschluss an Kreuzungen)
            for (size_t i = 1; i + 1 < dp.size(); ++i) dp[i] += sm2[i];
        }
    }
    const size_t n = dp.size();
    std::vector<f32> hs(n), dist(n, 0.f);
    std::vector<u8> wet(n);
    // Höhe der Fahrbahn: Gelände ringsum gemittelt (fester Kreis, nicht entlang der Linie) –
    // so liegen parallele Gleise, Anschlüsse und Kreuzungen auf derselben Höhe, ohne Stufen dazwischen
    for (size_t i = 0; i < n; ++i) {
        f64 sum = 0.0, wsum = 0.0;
        bool cw = false;
        for (i32 ring = 0; ring <= 3; ++ring) {
            const f32 R = 20.f * (f32)ring;
            const i32 cnt = ring == 0 ? 1 : 8;
            const f64 wt = ring == 0 ? 1.0 : ring == 1 ? 0.8 : ring == 2 ? 0.55 : 0.3;
            for (i32 k = 0; k < cnt; ++k) {
                const f32 an = (f32)k * 0.785398f + (f32)ring * 0.39f;
                bool w = false;
                const f32 h = detailedHeight(*m_world, m_origin, dp[i].x + std::cos(an) * R, dp[i].y + std::sin(an) * R, 1.f, &w);
                if (ring == 0) cw = w;
                if (w) continue;   // Grund unter Wasser zählt nicht
                sum += h * wt; wsum += wt;
            }
        }
        wet[i] = (cw || wsum <= 0.0) ? 1 : 0;
        hs[i] = wsum > 0.0 ? (f32)(sum / wsum) : 0.f;
        if (i) dist[i] = dist[i - 1] + glm::length(dp[i] - dp[i - 1]);
    }
    // über Wasser: gerade Linie zwischen den Ufern (Brücke), der Grund unter Wasser zählt nicht
    for (size_t i = 0; i < n;) {
        if (!wet[i]) { ++i; continue; }
        size_t j = i;
        while (j < n && wet[j]) ++j;
        const size_t ia = i > 0 ? i - 1 : i, jb = j < n ? j : n - 1;
        const f32 ha = i > 0 ? hs[i - 1] : hs[jb], hb = j < n ? hs[j] : ha;
        const f32 span = std::max(dist[jb] - dist[ia], 1.f);
        for (size_t k = i; k < j; ++k) hs[k] = ha + (hb - ha) * ((dist[k] - dist[ia]) / span) + 1.f;
        i = j;
    }
    // echte Brücken und Tunnel (Kennung aus den Daten): gerade zwischen den beiden Enden – über das Tal bzw.
    // durch den Berg, statt dem Gelände zu folgen
    if ((l.type & (kRoadBridge | kRoadTunnel)) && n >= 2 && dist[n - 1] > 1.f) {
        const f32 h0 = hs[0], h1 = hs[n - 1];
        for (size_t i = 1; i + 1 < n; ++i) hs[i] = h0 + (h1 - h0) * (dist[i] / dist[n - 1]);
    }
    // Überführungen: die Bahn bleibt am Boden, die Autobahn meist auch – kreuzende Straßen führen auf
    // einer Brücke darüber (ca. 7 m lichte Höhe, lange Rampen). Ein Gleis, das in den Daten als Brücke markiert
    // ist (z. B. Stadtbahn-Viadukt), geht über die Straßen. Die Rampen reichen über das Ende eines kurzen
    // Brückenstücks hinaus in die angrenzenden Stücke (sonst Stufen und Knicke an den Enden).
    {
        auto railBridgeOf = [](const Line& m) {
            const u8 c = roadClass(m.type);
            return isRail(m.type) && (m.type & kRoadBridge) && c != RTram && c != RSubway;
        };
        auto canBridgeOf = [&](const Line& m) {
            if (m.type & kRoadTunnel) return false;
            if (m.hasLevel) return roadClass(m.type) != RTram && roadClass(m.type) != RSubway;   // Ebene bekannt: die Regel entscheidet
            return !isRail(m.type) || railBridgeOf(m);
        };
        auto underOf = [&](const Line& m, const Line& o) {
            if (o.type & kRoadTunnel) return false;
            if (m.hasLevel && o.hasLevel) {
                // Ebene aus den Daten: höher geht über tiefer; gleiche Ebene = Kreuzung auf gleicher Höhe
                // (Straße über Gleis bleibt nur, wenn eins davon als Brücke markiert ist)
                if (m.level != o.level) return m.level > o.level;
                if (isRail(m.type) != isRail(o.type)) return (m.type & kRoadBridge) && !(o.type & kRoadBridge);
            }
            const u8 mc = roadClass(m.type), oc = roadClass(o.type);
            const bool oBridge = (o.type & kRoadBridge) != 0, mBridge = (m.type & kRoadBridge) != 0;
            if (railBridgeOf(m)) return !isRail(o.type) && !oBridge;
            if (isRail(o.type)) return oc != RTram && oc != RSubway && !(oBridge && !mBridge);
            return mc != RMotorway && oc == RMotorway && !(o.type & kRoadLink) && !(oBridge && !mBridge);
        };
        auto segX = [](glm::vec2 p1, glm::vec2 p2, glm::vec2 q1, glm::vec2 q2, glm::vec2& at) {
            const glm::vec2 r = p2 - p1, sv = q2 - q1;
            const f32 den = r.x * sv.y - r.y * sv.x;
            if (std::abs(den) < 1e-6f) return false;
            const glm::vec2 qp = q1 - p1;
            const f32 t = (qp.x * sv.y - qp.y * sv.x) / den, u = (qp.x * r.y - qp.y * r.x) / den;
            if (t < 0.f || t > 1.f || u < 0.f || u > 1.f) return false;
            at = p1 + r * t; return true;
        };
        auto linesNear = [&](glm::vec2 mn, glm::vec2 mx, std::vector<u32>& out) {
            out.clear();
            for (i32 cz = (i32)std::floor(mn.y / kCell); cz <= (i32)std::floor(mx.y / kCell); ++cz)
                for (i32 cx = (i32)std::floor(mn.x / kCell); cx <= (i32)std::floor(mx.x / kCell); ++cx) {
                    auto it = tile.cells.find(((u64)(u32)cx << 32) | (u32)cz);
                    if (it != tile.cells.end()) out.insert(out.end(), it->second.begin(), it->second.end());
                }
            std::sort(out.begin(), out.end());
            out.erase(std::unique(out.begin(), out.end()), out.end());
        };
        // Kreuzungspunkte einer Linie m mit allen Strecken, die unter ihr durchgehen
        auto crossingsOf = [&](const Line& m, std::vector<glm::vec2>& outP) {
            if (!canBridgeOf(m) || m.pts.size() < 2) return;
            std::unordered_map<u64, std::vector<u32>> grid;   // eigene Stücke in ein 64-m-Raster
            for (u32 i = 1; i < (u32)m.pts.size(); ++i) {
                const glm::vec2 a = glm::min(m.pts[i - 1], m.pts[i]), b = glm::max(m.pts[i - 1], m.pts[i]);
                for (i32 z = (i32)std::floor(a.y / 64.f); z <= (i32)std::floor(b.y / 64.f); ++z)
                    for (i32 x = (i32)std::floor(a.x / 64.f); x <= (i32)std::floor(b.x / 64.f); ++x)
                        grid[((u64)(u32)x << 32) | (u32)z].push_back(i);
            }
            std::vector<u32> cand;
            linesNear(m.mn, m.mx, cand);
            std::vector<u32> seen;
            for (u32 id : cand) {
                const Line& o = *tile.lines[id];
                if (&o == &m || !underOf(m, o)) continue;
                if (o.mx.x < m.mn.x || o.mn.x > m.mx.x || o.mx.y < m.mn.y || o.mn.y > m.mx.y) continue;
                for (size_t j = 1; j < o.pts.size(); ++j) {
                    const glm::vec2 q1 = o.pts[j - 1], q2 = o.pts[j];
                    const glm::vec2 a = glm::min(q1, q2), b = glm::max(q1, q2);
                    if (b.x < m.mn.x || a.x > m.mx.x || b.y < m.mn.y || a.y > m.mx.y) continue;
                    seen.clear();
                    for (i32 z = (i32)std::floor(a.y / 64.f); z <= (i32)std::floor(b.y / 64.f); ++z)
                        for (i32 x = (i32)std::floor(a.x / 64.f); x <= (i32)std::floor(b.x / 64.f); ++x) {
                            auto itc = grid.find(((u64)(u32)x << 32) | (u32)z);
                            if (itc == grid.end()) continue;
                            for (u32 i : itc->second) {
                                if (std::find(seen.begin(), seen.end(), i) != seen.end()) continue;
                                seen.push_back(i);
                                glm::vec2 at;
                                if (segX(m.pts[i - 1], m.pts[i], q1, q2, at)) outP.push_back(at);
                            }
                        }
                }
            }
        };
        // eigene Kreuzungen (Strecke entlang dieser Linie) und die der angrenzenden Stücke (über das Ende hinaus)
        struct Raise { f32 along; glm::vec2 p; bool own; int end; f32 ramp, flat; };
        std::vector<Raise> raises;
        auto rampOf = [&](const Line& m, f32& ramp, f32& flat) {
            const u8 c = roadClass(m.type);
            const bool link = (m.type & kRoadLink) != 0;
            ramp = railBridgeOf(m) || isRail(m.type) ? 300.f : link ? 70.f : c == RMotorway ? 260.f : c == RTrunk ? 180.f : c == RPrimary ? 110.f : 75.f;
            flat = railBridgeOf(m) || isRail(m.type) ? 60.f : (c <= RTrunk && !link) ? 45.f : 18.f;
        };
        {
            std::vector<glm::vec2> ps;
            crossingsOf(l, ps);
            f32 ramp, flat; rampOf(l, ramp, flat);
            for (const glm::vec2& P : ps) {   // auf die (verschobene) Linie projizieren
                f32 bestD = 1e9f, al = 0.f;
                for (size_t i = 1; i < n; ++i) {
                    const glm::vec2 ab = dp[i] - dp[i - 1];
                    const f32 l2 = glm::dot(ab, ab);
                    const f32 t = l2 > 1e-6f ? std::clamp(glm::dot(P - dp[i - 1], ab) / l2, 0.f, 1.f) : 0.f;
                    const f32 dd = glm::length(P - (dp[i - 1] + ab * t));
                    if (dd < bestD) { bestD = dd; al = dist[i - 1] + (dist[i] - dist[i - 1]) * t; }
                }
                raises.push_back({ al, P, true, -1, ramp, flat });
            }
        }
        if (n >= 2 && !(l.type & kRoadTunnel)) {
            const glm::vec2 ends[2] = { dp[0], dp[n - 1] };
            std::vector<u32> cand;
            linesNear(glm::min(ends[0], ends[1]) - glm::vec2(2.f), glm::max(ends[0], ends[1]) + glm::vec2(2.f), cand);
            for (u32 id : cand) {
                const Line& m = *tile.lines[id];
                if (&m == &l || isRail(m.type) != isRail(l.type) || m.pts.size() < 2) continue;
                if ((m.type & kRoadTunnel) || roadClass(m.type) == RSubway || roadClass(m.type) == RTram) continue;
                for (int e = 0; e < 2; ++e) {
                    const glm::vec2 E = ends[e];
                    if (glm::length(m.pts.front() - E) > 1.5f && glm::length(m.pts.back() - E) > 1.5f) continue;
                    std::vector<glm::vec2> ps;
                    crossingsOf(m, ps);
                    f32 ramp, flat; rampOf(m, ramp, flat);
                    for (const glm::vec2& P : ps) raises.push_back({ 0.f, P, false, e, ramp, flat });
                }
            }
        }
        if (std::getenv("WG_BRDBG") && isRail(l.type) && !raises.empty())
            std::fprintf(stderr, "RAISE type=%d n=%zu at %.0f,%.0f\n", l.type, raises.size(), dp[0].x, dp[0].y);
        if (!raises.empty()) {
            const f32 kClear = 7.0f;
            for (size_t i = 0; i < n; ++i) {
                f32 add = 0.f;
                for (const Raise& rz : raises) {
                    f32 d;
                    if (rz.own) d = std::abs(dist[i] - rz.along);
                    else {   // über das Ende hinaus: Strecke bis zum Ende + Luftlinie vom Ende zur Kreuzung
                        const f32 toEnd = rz.end == 0 ? dist[i] : dist[n - 1] - dist[i];
                        d = toEnd + glm::length((rz.end == 0 ? dp[0] : dp[n - 1]) - rz.p);
                    }
                    f32 w = d <= rz.flat ? 1.f : d >= rz.flat + rz.ramp ? 0.f : 1.f - (d - rz.flat) / rz.ramp;
                    w = w * w * (3.f - 2.f * w);
                    add = std::max(add, kClear * w);
                }
                hs[i] += add;
            }
        }
    }
    const std::vector<f32>& sm = hs;
    // Querneigung in Kurven: zur Innenseite hin, stärker je enger (höchstens 5 %), sanft geglättet
    std::vector<f32> bank(n, 0.f);
    const u8 cls = roadClass(l.type);
    const f32 kBank = (cls <= RPrimary || isRail(l.type)) ? 30.f : 15.f;
    for (size_t i = 1; i + 1 < n; ++i) {
        const glm::vec2 d1 = dp[i] - dp[i - 1], d2 = dp[i + 1] - dp[i];
        const f32 l1 = glm::length(d1), l2 = glm::length(d2);
        if (l1 < 0.1f || l2 < 0.1f) continue;
        const f32 th = (d1.x * d2.y - d1.y * d2.x) / (l1 * l2);
        bank[i] = std::clamp(kBank * th / (0.5f * (l1 + l2)), -0.05f, 0.05f);
    }
    std::vector<f32> bs(n, 0.f);
    for (size_t i = 0; i < n; ++i) {
        f32 sum = 0.f; int c = 0;
        for (size_t k = (i >= 3 ? i - 3 : 0); k <= std::min(n - 1, i + 3); ++k) { sum += bank[k]; ++c; }
        bs[i] = sum / (f32)c;
    }
    {   // fast ganz über Wasser (Fährverbindung, falsch eingeordnet): weglassen – sonst liegt sie auf dem Seegrund
        size_t nw = 0;
        for (size_t i = 0; i < n; ++i) nw += wet[i] ? 1 : 0;
        if (n >= 4 && nw * 10 >= n * 8 && !(l.type & kRoadBridge)) return;
    }
    l.segs.reserve(n);
    for (size_t i = 1; i < n; ++i) {
        RoadSeg sg{ dp[i - 1], dp[i], sm[i - 1], sm[i], l.type };
        sg.ba = bs[i - 1]; sg.bb = bs[i];
        l.segs.push_back(sg);
    }
}

void RoadNet::loader() {
    while (true) {
        u64 k;
        {
            std::unique_lock<std::mutex> lk(m_qMutex);
            m_qCv.wait(lk, [&] { return m_quit || !m_queue.empty(); });
            if (m_quit) return;
            k = m_queue.front();
            m_queue.erase(m_queue.begin());
        }
        const i32 tx = (i32)(u32)(k >> 32), ty = (i32)(u32)(k & 0xFFFFFFFFu);
        std::vector<u8> blob;
        if (!ensureIndex() || !fetchTile(tx, ty, blob)) {
            std::lock_guard<std::mutex> lk(m_qMutex);
            m_state[k] = 3;
            m_retryAt[k] = SDL_GetTicks64() + 20000;   // später noch einmal (Netz kurz weg)
            ++m_failed;
            continue;
        }
        const u64 t0 = SDL_GetTicks64();
        auto tile = decodeTile(tx, ty, blob);
        WG_LOG_INFO("Straßen: Kachel %d/%d mit %zu Linien in %llu ms", tx, ty, tile->lines.size(),
                    (unsigned long long)(SDL_GetTicks64() - t0));
        {
            std::unique_lock<std::shared_mutex> lk(m_tilesMutex);
            m_tiles[k] = tile;
        }
        {
            std::lock_guard<std::mutex> lk(m_qMutex);
            m_state[k] = 2;
            if (!tile->lines.empty()) m_changed.push_back({ tile->x0, tile->z0, tile->x1, tile->z1 });
        }
        ++m_ready;
    }
}

} // namespace wg
