#include "RiverNet.h"
#include "core/Log.h"

#include <SDL.h>
#include <curl/curl.h>
#include <zstd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <filesystem>

namespace fs = std::filesystem;

namespace wg {

namespace {

constexpr const char* kUrl = "https://github.com/simplemusic-repo/WorldGame/releases/download/river-data/rivers.bin";

size_t toVec(void* p, size_t s, size_t n, void* u) {
    auto* v = (std::vector<u8>*)u;
    v->insert(v->end(), (u8*)p, (u8*)p + s * n);
    return s * n;
}
size_t hdrTotal(char* b, size_t s, size_t n, void* u) {
    const std::string h(b, s * n);
    if (h.size() > 14 && (h.compare(0, 14, "Content-Range:") == 0 || h.compare(0, 14, "content-range:") == 0)) {
        const size_t sl = h.find('/');
        if (sl != std::string::npos) *(u64*)u = std::strtoull(h.c_str() + sl + 1, nullptr, 10);
    }
    return s * n;
}
bool fetch(const std::string& url, u64 from, u64 len, std::vector<u8>& out, u64* total = nullptr) {
    out.clear();
    if (const char* lf = std::getenv("WG_RIVERS_FILE")) {   // Test: Flussdaten aus einer Datei statt aus dem Release
        FILE* f = std::fopen(lf, "rb");
        if (!f) return false;
        std::fseek(f, 0, SEEK_END);
        const u64 sz = (u64)std::ftell(f);
        if (total) *total = sz;
        out.resize((size_t)std::min(len, sz > from ? sz - from : 0));
        std::fseek(f, (long)from, SEEK_SET);
        const bool ok = std::fread(out.data(), 1, out.size(), f) == out.size() && out.size() == len;
        std::fclose(f);
        return ok;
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
    if (total) { *total = 0; curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, hdrTotal); curl_easy_setopt(curl, CURLOPT_HEADERDATA, total); }
    const CURLcode rc = curl_easy_perform(curl);
    curl_easy_cleanup(curl);
    if (rc != CURLE_OK) { WG_LOG_WARN("Flüsse: Laden fehlgeschlagen (%s)", curl_easy_strerror(rc)); return false; }
    if (out.size() > len) out.resize((size_t)len);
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

} // namespace

RiverNet::~RiverNet() { shutdown(); }

void RiverNet::start() {
    shutdown();
    m_url = kUrl;
    char* base = SDL_GetPrefPath("WorldGame", "WorldGame");
    m_root = std::string(base ? base : "./") + "rivers";
    if (base) SDL_free(base);
    std::error_code ec;
    fs::create_directories(m_root, ec);
    if (!m_indexOk) m_indexFailed = false;
    { std::lock_guard<std::mutex> lk(m_qMutex); m_state.clear(); m_queue.clear(); m_retryAt.clear(); }
    { std::lock_guard<std::mutex> lk(m_tilesMutex); m_tiles.clear(); }
    m_quit = false;
    m_thread = std::thread([this] { loader(); });
}

void RiverNet::shutdown() {
    if (m_thread.joinable()) {
        { std::lock_guard<std::mutex> lk(m_qMutex); m_quit = true; }
        m_qCv.notify_all();
        m_thread.join();
    }
}

void RiverNet::update(f64 lat, f64 lon) {
    if (!m_thread.joinable()) return;
    const i32 tx = (i32)std::floor(lon), ty = (i32)std::floor(lat);
    const u64 now = SDL_GetTicks64();
    bool added = false;
    {
        std::lock_guard<std::mutex> lk(m_qMutex);
        for (i32 dy = -1; dy <= 1; ++dy)
            for (i32 dx = -1; dx <= 1; ++dx) {
                const u64 k = tkey(tx + dx, ty + dy);
                auto st = m_state.find(k);
                if (st != m_state.end() && !(st->second == 3 && now >= m_retryAt[k])) continue;
                m_state[k] = 1;
                if (dx == 0 && dy == 0) m_queue.insert(m_queue.begin(), k); else m_queue.push_back(k);
                added = true;
            }
    }
    if (added) m_qCv.notify_all();
}

bool RiverNet::parse(Tile& t, const std::vector<u8>& d) const {
    size_t p = 0;
    auto rd = [&](void* dst, size_t n) { if (p + n > d.size()) return false; std::memcpy(dst, d.data() + p, n); p += n; return true; };
    u32 nl = 0;
    if (!rd(&nl, 4)) return false;
    const f64 ox = (f64)t.tx, oy = (f64)t.ty;
    for (u32 i = 0; i < nl; ++i) {
        u32 id, next; u16 w, dcm; u8 fl; u16 n;
        if (!rd(&id, 4) || !rd(&next, 4) || !rd(&w, 2) || !rd(&dcm, 2) || !rd(&fl, 1) || !rd(&n, 2)) return false;
        Line L;
        L.halfW = std::max((f32)w * 0.5f, 3.f);
        L.depth = (f32)dcm / 100.f;
        L.speed = std::clamp(0.7f + 0.12f * std::log((f32)w), 0.7f, 1.6f);   // breite Flüsse ziehen ruhiger, aber kräftiger
        L.first = (u32)t.lon.size();
        L.count = n;
        i64 ix = (i64)std::llround(ox * 1e6), iy = (i64)std::llround(oy * 1e6);
        for (u16 k = 0; k < n; ++k) {
            i32 dx, dy; i16 h;
            if (!rd(&dx, 4) || !rd(&dy, 4) || !rd(&h, 2)) return false;
            ix += dx; iy += dy;
            t.lon.push_back((f64)ix * 1e-6);
            t.lat.push_back((f64)iy * 1e-6);
            t.lv.push_back((f32)h);
        }
        t.lines.push_back(L);
    }
    // Suchraster: jedes Segment in alle Zellen, die sein Tal (Breite + weiteste Flanke) berührt
    const i32 G = Tile::G;
    t.grid.assign((size_t)G * G, {});
    const f64 mLat = 111320.0, mLon = 111320.0 * std::max(0.05, std::cos((oy + 0.5) * 3.14159265358979 / 180.0));
    for (u32 li = 0; li < t.lines.size(); ++li) {
        const Line& L = t.lines[li];
        const f64 m = (f64)(L.halfW + kMaxReach) + 10.0;
        for (u32 k = 0; k + 1 < L.count; ++k) {
            const u32 a = L.first + k, b = a + 1;
            const f64 x0 = std::min(t.lon[a], t.lon[b]) - m / mLon, x1 = std::max(t.lon[a], t.lon[b]) + m / mLon;
            const f64 y0 = std::min(t.lat[a], t.lat[b]) - m / mLat, y1 = std::max(t.lat[a], t.lat[b]) + m / mLat;
            const i32 c0 = std::max(0, (i32)std::floor((x0 - ox) * G)), c1 = std::min(G - 1, (i32)std::floor((x1 - ox) * G));
            const i32 r0 = std::max(0, (i32)std::floor((y0 - oy) * G)), r1 = std::min(G - 1, (i32)std::floor((y1 - oy) * G));
            for (i32 r = r0; r <= r1; ++r)
                for (i32 c = c0; c <= c1; ++c) t.grid[(size_t)r * G + c].push_back((li << 16) | k);
        }
    }
    return true;
}

bool RiverNet::sample(f64 lat, f64 lon, f32 reach, Hit& out) const {
    const i32 tx = (i32)std::floor(lon), ty = (i32)std::floor(lat);
    // je Arbeitsfaden die zuletzt benutzte Kachel merken (spart die Sperre fast immer)
    struct Cache { const RiverNet* owner = nullptr; u64 key = ~0ull; u32 ver = ~0u; std::shared_ptr<Tile> t; };
    thread_local Cache cache;
    const u64 k = tkey(tx, ty);
    const u32 ver = m_version.load(std::memory_order_relaxed);
    if (cache.owner != this || cache.key != k || cache.ver != ver) {
        std::shared_ptr<Tile> t;
        {
            std::lock_guard<std::mutex> lk(m_tilesMutex);
            auto it = m_tiles.find(k);
            if (it != m_tiles.end()) t = it->second;
        }
        cache = { this, k, ver, t };
    }
    const Tile* t = cache.t.get();
    if (!t || t->lines.empty()) return false;
    const i32 G = Tile::G;
    const i32 c = std::clamp((i32)std::floor((lon - tx) * G), 0, G - 1), r = std::clamp((i32)std::floor((lat - ty) * G), 0, G - 1);
    const auto& cell = t->grid[(size_t)r * G + c];
    if (cell.empty()) return false;
    const f64 mLat = 111320.0, mLon = 111320.0 * std::max(0.05, std::cos(lat * 3.14159265358979 / 180.0));
    bool found = false;
    f32 bestScore = 1e9f;
    for (u32 sId : cell) {
        const Line& L = t->lines[sId >> 16];
        const u32 a = L.first + (sId & 0xFFFF), b = a + 1;
        // in Metern um den Abfragepunkt
        const f64 ax = (t->lon[a] - lon) * mLon, ay = (t->lat[a] - lat) * mLat;
        const f64 bx = (t->lon[b] - lon) * mLon, by = (t->lat[b] - lat) * mLat;
        const f64 sx = bx - ax, sy = by - ay, l2 = sx * sx + sy * sy;
        const f64 u = l2 > 1e-9 ? std::clamp(-(ax * sx + ay * sy) / l2, 0.0, 1.0) : 0.0;
        const f64 px = ax + sx * u, py = ay + sy * u;
        const f32 dist = (f32)std::sqrt(px * px + py * py);
        if (dist > L.halfW + reach) continue;
        const f32 score = dist - L.halfW;   // der Fluss, an dessen Ufer man am nächsten ist
        if (score >= bestScore) continue;
        bestScore = score;
        found = true;
        const f32 ll = (f32)std::sqrt(l2);
        out.dist = dist;
        out.halfW = L.halfW;
        out.depth = L.depth;
        out.level = t->lv[a] + (t->lv[b] - t->lv[a]) * (f32)u;
        out.dirE = ll > 1e-3f ? (f32)(sx / ll) : 0.f;
        out.dirN = ll > 1e-3f ? (f32)(sy / ll) : 0.f;
        out.speed = L.speed;
    }
    return found;
}

bool RiverNet::ensureIndex() {
    if (m_indexOk) return true;
    if (m_indexFailed) {
        if (SDL_GetTicks64() - m_failT < 60000) return false;
        m_indexFailed = false;
    }
    auto fail = [&](const char* why) {
        m_indexFailed = true; m_failT = SDL_GetTicks64();
        WG_LOG_WARN("Flüsse: %s – neuer Versuch in 60 s", why);
        return false;
    };
    std::vector<u8> h16;
    u64 total = 0;
    const std::string stampPath = m_root + "/stand.txt";
    if (fetch(m_url, 0, 16, h16, &total) && h16.size() == 16 && std::memcmp(h16.data(), "WGRV", 4) == 0) {
        if (total == 0) total = 1;
        if (FILE* f = std::fopen(stampPath.c_str(), "wb")) { std::fprintf(f, "%llu", (unsigned long long)total); std::fclose(f); }
    } else {
        h16.clear();
        if (FILE* f = std::fopen(stampPath.c_str(), "rb")) {
            unsigned long long tt = 0;
            if (std::fscanf(f, "%llu", &tt) == 1) total = tt;
            std::fclose(f);
        }
        if (!total) return fail("keine Daten erreichbar");
    }
    m_dir = m_root + "/" + std::to_string(total);
    std::error_code ec;
    fs::create_directories(m_dir, ec);
    const std::string idxPath = m_dir + "/index.bin";
    std::vector<u8> head;
    if (!readFile(idxPath, head) || head.size() < 16 || std::memcmp(head.data(), "WGRV", 4) != 0) {
        if (h16.empty()) return fail("keine Daten erreichbar");
        u32 n = 0;
        std::memcpy(&n, h16.data() + 8, 4);
        std::vector<u8> idx;
        if (!fetch(m_url, 16, (u64)n * 20, idx)) return fail("Index nicht geladen");
        head = h16;
        head.insert(head.end(), idx.begin(), idx.end());
        writeFile(idxPath, head);
    }
    u32 ver = 0, n = 0;
    std::memcpy(&ver, head.data() + 4, 4);
    std::memcpy(&n, head.data() + 8, 4);
    if (ver != 1 || head.size() < 16 + (size_t)n * 20) { fs::remove(idxPath, ec); return fail("Index unbrauchbar"); }
    for (u32 i = 0; i < n; ++i) {
        const u8* e = head.data() + 16 + (size_t)i * 20;
        i32 tx, ty; u64 off; u32 sz;
        std::memcpy(&tx, e, 4); std::memcpy(&ty, e + 4, 4); std::memcpy(&off, e + 8, 8); std::memcpy(&sz, e + 16, 4);
        m_index[tkey(tx, ty)] = { off, sz };
    }
    m_indexOk = true;
    WG_LOG_INFO("Flüsse: Index mit %u Kacheln", n);
    return true;
}

void RiverNet::loader() {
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
        auto tile = std::make_shared<Tile>();
        tile->tx = tx; tile->ty = ty;
        bool ok = ensureIndex();
        if (ok) {
            auto it = m_index.find(k);
            if (it != m_index.end()) {   // keine Kachel = dort kein Fluss
                std::vector<u8> blob;
                char name[64];
                std::snprintf(name, sizeof name, "/r_%d_%d.zst", tx, ty);
                const std::string p = m_dir + name;
                if (!(readFile(p, blob) && blob.size() == it->second.size)) {
                    ok = fetch(m_url, it->second.off, it->second.size, blob);
                    if (ok) writeFile(p, blob);
                }
                if (ok) {
                    const size_t raw = ZSTD_getFrameContentSize(blob.data(), blob.size());
                    if (raw != ZSTD_CONTENTSIZE_ERROR && raw != ZSTD_CONTENTSIZE_UNKNOWN && raw < (256u << 20)) {
                        std::vector<u8> data(raw);
                        if (!ZSTD_isError(ZSTD_decompress(data.data(), data.size(), blob.data(), blob.size())))
                            if (!parse(*tile, data)) { WG_LOG_WARN("Flüsse: Kachel %d/%d unlesbar", tx, ty); *tile = Tile{}; }
                    }
                }
            }
        }
        if (!ok) {
            std::lock_guard<std::mutex> lk(m_qMutex);
            m_state[k] = 3;
            m_retryAt[k] = SDL_GetTicks64() + 60000;
            continue;
        }
        const bool any = !tile->lines.empty();
        { std::lock_guard<std::mutex> lk(m_tilesMutex); m_tiles[k] = tile; }
        { std::lock_guard<std::mutex> lk(m_qMutex); m_state[k] = 2; }
        if (any) { WG_LOG_INFO("Flüsse: Kachel %d/%d (%zu Linien)", tx, ty, tile->lines.size()); ++m_version; }
    }
}

} // namespace wg
