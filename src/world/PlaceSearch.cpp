#include "PlaceSearch.h"
#include "core/Log.h"

#include <SDL.h>
#include <curl/curl.h>
#include <zstd.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>

namespace fs = std::filesystem;

namespace wg {

namespace {
constexpr const char* kUrl = "https://github.com/simplemusic-repo/WorldGame/releases/download/settlement-data/places_search.zst";
size_t toVec(void* p, size_t s, size_t n, void* u) {
    auto* v = (std::vector<u8>*)u;
    v->insert(v->end(), (u8*)p, (u8*)p + s * n);
    return s * n;
}
// Buchstaben mit Akzent (Latin-1 und Latin Extended-A) → Grundbuchstabe(n)
const char* fold(u32 cp) {
    switch (cp) {
        case 0xE4: case 0xC4: return "ae";
        case 0xF6: case 0xD6: return "oe";
        case 0xFC: case 0xDC: return "ue";
        case 0xDF: case 0x1E9E: return "ss";
        case 0xE6: case 0xC6: return "ae";
        case 0xF8: case 0xD8: return "o";
        case 0xE5: case 0xC5: return "a";
        default: break;
    }
    static const struct { u32 lo, hi; char c; } ranges[] = {
        { 0xC0, 0xC3, 'a' }, { 0xE0, 0xE3, 'a' }, { 0xC7, 0xC7, 'c' }, { 0xE7, 0xE7, 'c' },
        { 0xC8, 0xCB, 'e' }, { 0xE8, 0xEB, 'e' }, { 0xCC, 0xCF, 'i' }, { 0xEC, 0xEF, 'i' },
        { 0xD1, 0xD1, 'n' }, { 0xF1, 0xF1, 'n' }, { 0xD2, 0xD5, 'o' }, { 0xF2, 0xF5, 'o' },
        { 0xD9, 0xDB, 'u' }, { 0xF9, 0xFB, 'u' }, { 0xDD, 0xDD, 'y' }, { 0xFD, 0xFF, 'y' },
        { 0x100, 0x105, 'a' }, { 0x106, 0x10D, 'c' }, { 0x10E, 0x111, 'd' }, { 0x112, 0x11B, 'e' },
        { 0x11C, 0x123, 'g' }, { 0x124, 0x127, 'h' }, { 0x128, 0x131, 'i' }, { 0x134, 0x135, 'j' },
        { 0x136, 0x138, 'k' }, { 0x139, 0x142, 'l' }, { 0x143, 0x14B, 'n' }, { 0x14C, 0x151, 'o' },
        { 0x154, 0x159, 'r' }, { 0x15A, 0x161, 's' }, { 0x162, 0x167, 't' }, { 0x168, 0x173, 'u' },
        { 0x174, 0x175, 'w' }, { 0x176, 0x178, 'y' }, { 0x179, 0x17E, 'z' },
    };
    static char buf[2] = { 0, 0 };
    for (const auto& r : ranges) if (cp >= r.lo && cp <= r.hi) { buf[0] = r.c; return buf; }
    return nullptr;
}
} // namespace

std::string PlaceSearch::key(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        const u8 c = (u8)s[i];
        u32 cp; int n;
        if (c < 0x80) { cp = c; n = 1; }
        else if ((c & 0xE0) == 0xC0 && i + 1 < s.size()) { cp = ((c & 0x1F) << 6) | ((u8)s[i + 1] & 0x3F); n = 2; }
        else if ((c & 0xF0) == 0xE0 && i + 2 < s.size()) { cp = ((c & 0x0F) << 12) | (((u8)s[i + 1] & 0x3F) << 6) | ((u8)s[i + 2] & 0x3F); n = 3; }
        else if ((c & 0xF8) == 0xF0 && i + 3 < s.size()) { cp = 0; n = 4; }
        else { ++i; continue; }
        if (cp < 0x80) out += (char)std::tolower((int)cp);
        else if (const char* f = fold(cp)) out += f;
        else out.append(s, i, (size_t)n);   // andere Schriften: unverändert
        i += (size_t)n;
    }
    return out;
}

PlaceSearch::~PlaceSearch() { if (m_thread.joinable()) m_thread.join(); }

void PlaceSearch::start() {
    if (m_thread.joinable() || m_ready) return;
    m_thread = std::thread([this] { load(); });
}

void PlaceSearch::load() {
    char* base = SDL_GetPrefPath("WorldGame", "WorldGame");
    const std::string dir = std::string(base ? base : "./") + "settlements";
    if (base) SDL_free(base);
    std::error_code ec;
    fs::create_directories(dir, ec);
    const std::string path = dir + "/places_search.zst";
    std::vector<u8> blob;
    if (FILE* f = std::fopen(path.c_str(), "rb")) {
        std::fseek(f, 0, SEEK_END); const long n = std::ftell(f); std::fseek(f, 0, SEEK_SET);
        blob.resize(n > 0 ? (size_t)n : 0);
        if (n <= 0 || std::fread(blob.data(), 1, blob.size(), f) != blob.size()) blob.clear();
        std::fclose(f);
    }
    // älter als eine Woche: neu holen (Datenstand kann sich ändern)
    std::error_code ec2;
    const bool stale = blob.empty() || (fs::file_time_type::clock::now() - fs::last_write_time(path, ec2)) > std::chrono::hours(24 * 7);
    if (stale) {
        std::vector<u8> fresh;
        if (CURL* curl = curl_easy_init()) {
            curl_easy_setopt(curl, CURLOPT_URL, kUrl);
            curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
            curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
            curl_easy_setopt(curl, CURLOPT_USERAGENT, "WorldGame/0.1");
            curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
            curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 20L);
            curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, toVec);
            curl_easy_setopt(curl, CURLOPT_WRITEDATA, &fresh);
            if (curl_easy_perform(curl) == CURLE_OK && !fresh.empty()) {
                blob.swap(fresh);
                if (FILE* f = std::fopen((path + ".part").c_str(), "wb")) {
                    std::fwrite(blob.data(), 1, blob.size(), f); std::fclose(f);
                    fs::rename(path + ".part", path, ec);
                }
            }
            curl_easy_cleanup(curl);
        }
    }
    if (blob.empty()) { WG_LOG_WARN("Ortssuche: keine Liste"); return; }
    const size_t raw = ZSTD_getFrameContentSize(blob.data(), blob.size());
    if (raw == ZSTD_CONTENTSIZE_ERROR || raw == ZSTD_CONTENTSIZE_UNKNOWN || raw > (512u << 20)) return;
    std::string txt(raw, '\0');
    if (ZSTD_isError(ZSTD_decompress(txt.data(), txt.size(), blob.data(), blob.size()))) return;
    std::vector<Entry> list;
    list.reserve(raw / 40);
    size_t p = 0;
    while (p < txt.size()) {
        const size_t e = txt.find('\n', p);
        const size_t end = e == std::string::npos ? txt.size() : e;
        // Schlüssel \t Name \t Breite \t Länge \t Art \t Einwohner
        size_t f[6] = { p, 0, 0, 0, 0, 0 }; int k = 1;
        for (size_t i = p; i < end && k < 6; ++i) if (txt[i] == '\t') f[k++] = i + 1;
        if (k == 6) {
            Entry en;
            en.key.assign(txt, f[0], f[1] - 1 - f[0]);
            en.hit.name.assign(txt, f[1], f[2] - 1 - f[1]);
            en.hit.lat = std::atof(txt.c_str() + f[2]);
            en.hit.lon = std::atof(txt.c_str() + f[3]);
            en.hit.cls = (u8)std::atoi(txt.c_str() + f[4]);
            en.hit.population = (u32)std::strtoul(txt.c_str() + f[5], nullptr, 10);
            list.push_back(std::move(en));
        }
        p = end + 1;
    }
    std::sort(list.begin(), list.end(), [](const Entry& a, const Entry& b) { return a.key < b.key; });
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        m_list.swap(list);
    }
    m_ready = true;
    WG_LOG_INFO("Ortssuche: %zu Orte", m_list.size());
}

void PlaceSearch::addLocal(const std::vector<PlaceHit>& extra) {
    std::lock_guard<std::mutex> lk(m_mutex);
    for (const PlaceHit& h : extra) {
        bool dup = false;
        for (const Entry& e : m_local) if (e.hit.name == h.name && std::abs(e.hit.lat - h.lat) < 1e-3 && std::abs(e.hit.lon - h.lon) < 1e-3) { dup = true; break; }
        if (!dup) m_local.push_back({ key(h.name), h });
    }
}

std::vector<PlaceHit> PlaceSearch::find(const std::string& query, size_t max) const {
    std::vector<PlaceHit> out;
    const std::string q = key(query);
    if (q.empty()) return out;
    std::lock_guard<std::mutex> lk(m_mutex);
    auto rank = [](const PlaceHit& h) { return (f64)h.cls * 1e9 + (f64)h.population; };
    // 1) Anfang passt (sortierte Liste: Bereich per binärer Suche)
    std::vector<const Entry*> pre;
    auto it = std::lower_bound(m_list.begin(), m_list.end(), q, [](const Entry& e, const std::string& v) { return e.key < v; });
    for (; it != m_list.end() && it->key.compare(0, q.size(), q) == 0; ++it) pre.push_back(&*it);
    for (const Entry& e : m_local) if (e.key.compare(0, q.size(), q) == 0) pre.push_back(&e);
    std::sort(pre.begin(), pre.end(), [&](const Entry* a, const Entry* b) {
        const bool ea = a->key.size() == q.size(), eb = b->key.size() == q.size();   // genauer Treffer zuerst
        if (ea != eb) return ea;
        return rank(a->hit) > rank(b->hit); });
    for (const Entry* e : pre) {
        bool dup = false;
        for (const PlaceHit& h : out) if (h.name == e->hit.name && std::abs(h.lat - e->hit.lat) < 0.02 && std::abs(h.lon - e->hit.lon) < 0.02) { dup = true; break; }
        if (!dup) out.push_back(e->hit);
        if (out.size() >= max) return out;
    }
    // 2) irgendwo enthalten (ab 3 Zeichen)
    if (q.size() >= 3) {
        std::vector<const Entry*> mid;
        for (const Entry& e : m_list) if (e.key.find(q) != std::string::npos && e.key.compare(0, q.size(), q) != 0) mid.push_back(&e);
        std::sort(mid.begin(), mid.end(), [&](const Entry* a, const Entry* b) { return rank(a->hit) > rank(b->hit); });
        for (const Entry* e : mid) {
            out.push_back(e->hit);
            if (out.size() >= max) break;
        }
    }
    return out;
}

} // namespace wg
