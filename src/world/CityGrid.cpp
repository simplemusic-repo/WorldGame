#include "CityGrid.h"
#include "core/Log.h"

#include <SDL.h>
#include <curl/curl.h>
#include <zstd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>

namespace fs = std::filesystem;

namespace wg {

namespace {

constexpr const char* kUrl = "https://github.com/simplemusic-repo/WorldGame/releases/download/city-data/citygrid.bin";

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
    if (rc != CURLE_OK) { WG_LOG_WARN("Städte: Laden fehlgeschlagen (%s)", curl_easy_strerror(rc)); return false; }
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
struct Reader {
    const u8* p; const u8* e; bool ok = true;
    u64 var() {
        u64 v = 0; int s = 0;
        while (p < e) { const u8 b = *p++; v |= (u64)(b & 0x7F) << s; if (!(b & 0x80)) return v; s += 7; if (s > 63) break; }
        ok = false; return 0;
    }
    i64 zz() { const u64 v = var(); return (i64)(v >> 1) ^ -(i64)(v & 1); }
    u8 byte() { if (p < e) return *p++; ok = false; return 0; }
};

} // namespace

CityGrid::~CityGrid() { shutdown(); }

void CityGrid::start() {
    shutdown();
    m_url = kUrl;
    char* base = SDL_GetPrefPath("WorldGame", "WorldGame");
    m_root = std::string(base ? base : "./") + "cities";
    if (base) SDL_free(base);
    std::error_code ec;
    fs::create_directories(m_root, ec);
    if (!m_indexOk) m_indexFailed = false;
    { std::lock_guard<std::mutex> lk(m_qMutex); m_state.clear(); m_queue.clear(); m_retryAt.clear(); }
    { std::lock_guard<std::mutex> lk(m_tilesMutex); m_tiles.clear(); }
    m_quit = false;
    m_thread = std::thread([this] { loader(); });
}

void CityGrid::shutdown() {
    if (m_thread.joinable()) {
        { std::lock_guard<std::mutex> lk(m_qMutex); m_quit = true; }
        m_qCv.notify_all();
        m_thread.join();
    }
}

void CityGrid::update(f64 lat, f64 lon) {
    if (!m_thread.joinable()) return;
    const i32 tx = (i32)std::floor(lon / m_tileDeg), ty = (i32)std::floor(lat / m_tileDeg);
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

bool CityGrid::ready(f64 lat, f64 lon) const {
    const u64 k = tkey((i32)std::floor(lon / m_tileDeg), (i32)std::floor(lat / m_tileDeg));
    std::lock_guard<std::mutex> lk(m_qMutex);
    auto it = m_state.find(k);
    return it != m_state.end() && it->second == 2;
}

bool CityGrid::sample(f64 lat, f64 lon, CityCell& out) const {
    const i64 cy = (i64)std::floor(lat * m_cpd), cx = (i64)std::floor(lon * m_cpd);
    const i64 per = (i64)std::llround(m_tileDeg * m_cpd);
    const i32 ty = (i32)std::floor((f64)cy / per), tx = (i32)std::floor((f64)cx / per);
    std::shared_ptr<Tile> t;
    {
        std::lock_guard<std::mutex> lk(m_tilesMutex);
        auto it = m_tiles.find(tkey(tx, ty));
        if (it == m_tiles.end()) return false;
        t = it->second;
    }
    const u32 idx = (u32)((cy - (i64)ty * per) * per + (cx - (i64)tx * per));
    auto c = t->cells.find(idx);
    if (c == t->cells.end()) return false;
    const u32 v = c->second;
    out.density = (f32)(v & 0xFF) / 255.f;
    out.floors = (f32)((v >> 8) & 0xFF) / 8.f;
    out.footprint = std::exp2((f32)((v >> 16) & 0xFF) / 16.f);
    out.industry = (f32)((v >> 24) & 0xFF) / 255.f;
    return true;
}

bool CityGrid::ensureIndex() {
    if (m_indexOk) return true;
    if (m_indexFailed) {
        if (SDL_GetTicks64() - m_failT < 60000) return false;
        m_indexFailed = false;
    }
    auto fail = [&](const char* why) {
        m_indexFailed = true; m_failT = SDL_GetTicks64(); m_unavail = true;
        WG_LOG_WARN("Städte: %s – neuer Versuch in 60 s", why);
        return false;
    };
    std::vector<u8> h20;
    u64 total = 0;
    const std::string stampPath = m_root + "/stand.txt";
    if (fetch(m_url, 0, 20, h20, &total) && h20.size() == 20 && std::memcmp(h20.data(), "WGCG", 4) == 0) {
        if (total == 0) total = 1;
        if (FILE* f = std::fopen(stampPath.c_str(), "wb")) { std::fprintf(f, "%llu", (unsigned long long)total); std::fclose(f); }
    } else {
        h20.clear();
        if (FILE* f = std::fopen(stampPath.c_str(), "rb")) {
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
    if (!readFile(idxPath, head) || head.size() < 20 || std::memcmp(head.data(), "WGCG", 4) != 0) {
        if (h20.empty()) return fail("keine Daten erreichbar");
        u32 n = 0;
        std::memcpy(&n, h20.data() + 8, 4);
        std::vector<u8> idx;
        if (!fetch(m_url, 20, (u64)n * 20, idx)) return fail("Index nicht geladen");
        head = h20;
        head.insert(head.end(), idx.begin(), idx.end());
        writeFile(idxPath, head);
    }
    u32 ver = 0, n = 0;
    std::memcpy(&ver, head.data() + 4, 4);
    std::memcpy(&n, head.data() + 8, 4);
    std::memcpy(&m_tileDeg, head.data() + 12, 4);
    std::memcpy(&m_cpd, head.data() + 16, 4);
    if (ver != 1 || m_cpd == 0 || head.size() < 20 + (size_t)n * 20) { fs::remove(idxPath, ec); return fail("Index unbrauchbar"); }
    for (u32 i = 0; i < n; ++i) {
        const u8* e = head.data() + 20 + (size_t)i * 20;
        i32 tx, ty; u64 off; u32 sz;
        std::memcpy(&tx, e, 4); std::memcpy(&ty, e + 4, 4); std::memcpy(&off, e + 8, 8); std::memcpy(&sz, e + 16, 4);
        m_index[tkey(tx, ty)] = { off, sz };
    }
    m_indexOk = true; m_unavail = false;
    WG_LOG_INFO("Städte: Index mit %u Kacheln", n);
    return true;
}

void CityGrid::loader() {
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
        bool ok = ensureIndex();
        if (ok) {
            auto it = m_index.find(k);
            if (it != m_index.end()) {   // keine Kachel = dort keine Stadt (fertig, leer)
                std::vector<u8> blob;
                char name[64];
                std::snprintf(name, sizeof name, "/c_%d_%d.zst", tx, ty);
                const std::string p = m_dir + name;
                if (!(readFile(p, blob) && blob.size() == it->second.size)) {
                    ok = fetch(m_url, it->second.off, it->second.size, blob);
                    if (ok) writeFile(p, blob);
                }
                if (ok) {
                    const size_t raw = ZSTD_getFrameContentSize(blob.data(), blob.size());
                    if (raw != ZSTD_CONTENTSIZE_ERROR && raw != ZSTD_CONTENTSIZE_UNKNOWN && raw < (128u << 20)) {
                        std::vector<u8> data(raw);
                        if (!ZSTD_isError(ZSTD_decompress(data.data(), data.size(), blob.data(), blob.size()))) {
                            Reader r{ data.data(), data.data() + data.size() };
                            const u64 cnt = r.var();
                            tile->cells.reserve((size_t)cnt);
                            u64 idx = 0;
                            for (u64 i = 0; i < cnt && r.ok; ++i) {
                                idx += r.var();
                                const u32 d = r.byte(), f = r.byte(), s = r.byte(), g = r.byte();
                                tile->cells[(u32)idx] = d | (f << 8) | (s << 16) | (g << 24);
                            }
                        }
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
        { std::lock_guard<std::mutex> lk(m_tilesMutex); m_tiles[k] = tile; }
        { std::lock_guard<std::mutex> lk(m_qMutex); m_state[k] = 2; }
        if (!tile->cells.empty()) WG_LOG_INFO("Städte: Kachel %d/%d mit %zu Zellen", tx, ty, tile->cells.size());
    }
}

} // namespace wg
