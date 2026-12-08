#include "WorldData.h"
#include "core/Log.h"

#include <zstd.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace wg {

namespace {

// Muss zu HEIGHT_SEGMENTS in tools/world_baker/bake.py passen
struct Segment { i32 lo, hi, step; };
constexpr Segment kSegments[] = {
    { -500,    0,  5 }, {    0,  200,  2 }, {  200, 1000,  5 },
    { 1000, 3000, 10 }, { 3000, 9000, 25 },
};

template <typename T>
T readLE(const u8* p) { T v; std::memcpy(&v, p, sizeof(T)); return v; }

} // namespace

bool WorldData::load(const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) { WG_LOG_ERROR("Welt-Datei nicht lesbar: %s", path.c_str()); return false; }
    std::fseek(f, 0, SEEK_END);
    long len = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (len < 64) { std::fclose(f); WG_LOG_ERROR("Welt-Datei zu klein"); return false; }
    m_file.resize((size_t)len);
    size_t got = std::fread(m_file.data(), 1, m_file.size(), f);
    std::fclose(f);
    if (got != m_file.size()) { m_file.clear(); return false; }

    const u8* h = m_file.data();
    if (std::memcmp(h, "WGW2", 4) != 0 || readLE<u32>(h + 4) != 2) {
        WG_LOG_ERROR("Unbekanntes Welt-Format");
        m_file.clear();
        return false;
    }
    m_info.width    = readLE<u32>(h + 8);
    m_info.height   = readLE<u32>(h + 12);
    m_info.chunk    = readLE<u32>(h + 16);
    m_info.chunksX  = readLE<u32>(h + 20);
    m_info.chunksY  = readLE<u32>(h + 24);
    m_info.cellDeg  = 360.0 / m_info.width;   // exakter als das f32 im Header
    u32 indexOff    = readLE<u32>(h + 32);
    u32 climOff     = readLE<u32>(h + 36);
    u32 climSize    = readLE<u32>(h + 40);
    m_info.climateW = readLE<u32>(h + 44);
    m_info.climateH = readLE<u32>(h + 48);

    const u32 nChunks = m_info.chunksX * m_info.chunksY;
    if ((u64)indexOff + (u64)nChunks * 8 > m_file.size()) { m_file.clear(); return false; }
    m_offset.resize(nChunks);
    m_size.resize(nChunks);
    for (u32 i = 0; i < nChunks; ++i) {
        m_offset[i] = readLE<u32>(h + indexOff + i * 8);
        m_size[i]   = readLE<u32>(h + indexOff + i * 8 + 4);
    }

    m_climate.resize((size_t)m_info.climateW * m_info.climateH);
    size_t r = ZSTD_decompress(m_climate.data(), m_climate.size(), h + climOff, climSize);
    if (ZSTD_isError(r) || r != m_climate.size()) {
        WG_LOG_ERROR("Klimadaten defekt");
        m_file.clear();
        return false;
    }

    // Erweiterungen (ältere Dateien haben hier 0)
    const u32 extOff = readLE<u32>(h + 60);
    if (extOff && (u64)extOff + 4 <= m_file.size()) {
        const u32 count = readLE<u32>(h + extOff);
        for (u32 e = 0; e < count && (u64)extOff + 4 + (e + 1) * 20 <= m_file.size(); ++e) {
            const u8* ent = h + extOff + 4 + e * 20;
            const u32 off = readLE<u32>(ent + 4), size = readLE<u32>(ent + 8);
            const u32 w = readLE<u32>(ent + 12), hh = readLE<u32>(ent + 16);
            if (std::memcmp(ent, "VEGE", 4) == 0 && (u64)off + size <= m_file.size()) {
                m_veg.resize((size_t)w * hh);
                size_t vr = ZSTD_decompress(m_veg.data(), m_veg.size(), h + off, size);
                if (ZSTD_isError(vr) || vr != m_veg.size()) { m_veg.clear(); continue; }
                m_info.vegW = w; m_info.vegH = hh;
            }
            if (std::memcmp(ent, "TREE", 4) == 0 && (u64)off + size <= m_file.size()) {   // echte Wälder
                m_trees.resize((size_t)w * hh);
                size_t tr = ZSTD_decompress(m_trees.data(), m_trees.size(), h + off, size);
                if (ZSTD_isError(tr) || tr != m_trees.size()) { m_trees.clear(); continue; }
                m_treesW = w; m_treesH = hh;
            }
            if (std::memcmp(ent, "DPTH", 4) == 0 && (u64)off + size <= m_file.size()) {   // Meerestiefe
                m_depth.resize((size_t)w * hh);
                size_t dr = ZSTD_decompress(m_depth.data(), m_depth.size(), h + off, size);
                if (ZSTD_isError(dr) || dr != m_depth.size()) { m_depth.clear(); continue; }
                m_depthW = w; m_depthH = hh;
            }
        }
    }
    WG_LOG_INFO("Vegetation: %s", m_veg.empty() ? "nicht vorhanden (Klima-Farben)" : "vorhanden");
    WG_LOG_INFO("Meerestiefe: %s", m_depth.empty() ? "nicht vorhanden" : "vorhanden");
    WG_LOG_INFO("Wälder: %s", m_trees.empty() ? "nicht vorhanden (nach Vegetation)" : "vorhanden");

    m_codeToMeters.clear();
    for (const auto& s : kSegments)
        for (i32 m = s.lo; m < s.hi; m += s.step)
            m_codeToMeters.push_back((i16)m);

    auto ocean = std::make_shared<Chunk>();
    ocean->height.assign((size_t)m_info.chunk * m_info.chunk, 0);
    ocean->water.assign((size_t)m_info.chunk * m_info.chunk, 1);
    m_oceanChunk = ocean;

    WG_LOG_INFO("Welt geladen: %ux%u Zellen (%.2f km), %.1f MB",
                m_info.width, m_info.height, m_info.cellDeg * 111.32,
                m_file.size() / 1e6);
    return true;
}

namespace {
// Gradientenrauschen über Zellkoordinaten (für Grate im Hochgebirge)
f32 hash2(i64 x, i64 y) {
    u64 h = (u64)x * 0x9E3779B97F4A7C15ull ^ (u64)y * 0xC2B2AE3D27D4EB4Full;
    h ^= h >> 29; h *= 0xBF58476D1CE4E5B9ull; h ^= h >> 32;
    return (f32)(h & 0xFFFFFF) / (f32)0x1000000;
}
f32 noise2(f64 x, f64 y) {
    const f64 fx = std::floor(x), fy = std::floor(y);
    const i64 ix = (i64)fx, iy = (i64)fy;
    const f32 tx = (f32)(x - fx), ty = (f32)(y - fy);
    auto grad = [&](i64 gx, i64 gy, f32 dx, f32 dy) {
        const f32 a = hash2(gx, gy) * 6.2831853f;
        return std::cos(a) * dx + std::sin(a) * dy;
    };
    const f32 ux = tx * tx * (3 - 2 * tx), uy = ty * ty * (3 - 2 * ty);
    const f32 n00 = grad(ix, iy, tx, ty), n10 = grad(ix + 1, iy, tx - 1, ty);
    const f32 n01 = grad(ix, iy + 1, tx, ty - 1), n11 = grad(ix + 1, iy + 1, tx - 1, ty - 1);
    return (n00 + (n10 - n00) * ux) + ((n01 + (n11 - n01) * ux) - (n00 + (n10 - n00) * ux)) * uy;   // ~ -0.7 … 0.7
}
// Grate: "geknicktes" Rauschen (scharfe Kämme), nur nach oben
f32 ridges(f64 col, f64 row) {
    const f32 r1 = 1.f - std::abs(noise2(col / 4.2, row / 4.2) * 1.4f);
    const f32 r2 = 1.f - std::abs(noise2(col / 1.9 + 37.0, row / 1.9 - 11.0) * 1.4f);
    return std::clamp(r1 * r1 * 0.7f + r2 * r2 * 0.3f, 0.f, 1.f);
}
} // namespace

WorldData::ChunkPtr WorldData::decodeChunk(u32 cx, u32 cy) const {
    const u32 idx = cy * m_info.chunksX + cx;
    if (m_size[idx] == 0) return m_oceanChunk;

    const u32 n = m_info.chunk;
    const size_t N = (size_t)n * n;
    std::vector<u8> raw(2 * N + N / 8);
    size_t r = ZSTD_decompress(raw.data(), raw.size(),
                               m_file.data() + m_offset[idx], m_size[idx]);
    if (ZSTD_isError(r) || r != raw.size()) {
        WG_LOG_ERROR("Chunk %u/%u defekt", cx, cy);
        return m_oceanChunk;
    }

    auto c = std::make_shared<Chunk>();
    c->height.resize(N);
    c->water.resize(N);
    std::vector<i32> code(N);
    const u8* lo = raw.data();
    const u8* hi = raw.data() + N;
    const u8* wb = raw.data() + 2 * N;

    // MED-Prädiktor rückwärts (identisch zu med_residual in bake.py)
    for (u32 i = 0; i < n; ++i) {
        for (u32 j = 0; j < n; ++j) {
            const size_t k = (size_t)i * n + j;
            const u32 z = (u32)lo[k] | ((u32)hi[k] << 8);
            const i32 res = (i32)(z >> 1) ^ -(i32)(z & 1);
            i32 p;
            if (i == 0 && j == 0)      p = 0;
            else if (i == 0)           p = code[k - 1];
            else if (j == 0)           p = code[k - n];
            else {
                const i32 a = code[k - 1], b = code[k - n], cc = code[k - n - 1];
                const i32 mx = std::max(a, b), mn = std::min(a, b);
                p = cc >= mx ? mn : (cc <= mn ? mx : a + b - cc);
            }
            code[k] = p + res;
            const i32 cl = std::clamp(code[k], 0, (i32)m_codeToMeters.size() - 1);
            c->water[k]  = (wb[k >> 3] >> (7 - (k & 7))) & 1;
            // Fantasy-Gebirge: oberhalb ~1.200 m scharfe Grate und Spitzen
            // dazu (je höher, desto mehr), danach stark überhöhen.
            // Wasser bleibt eben (Seen behalten ihren Spiegel).
            f32 m = (f32)m_codeToMeters[(size_t)cl];
            if (!c->water[k] && m > 1200.f) {
                const f64 row = (f64)cy * n + i, col = (f64)cx * n + j;
                const f32 amp = std::min((m - 1200.f) * 0.26f, 1600.f);
                m += amp * ridges(col, row);
            }
            c->height[k] = (i16)std::clamp(exaggerate(m), -32000.f, 32000.f);
        }
    }
    return c;
}

WorldData::ChunkPtr WorldData::getChunk(u32 cx, u32 cy) {
    const u32 key = cy * m_info.chunksX + cx;
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        auto it = m_cache.find(key);
        if (it != m_cache.end()) {
            m_lru.splice(m_lru.begin(), m_lru, it->second.second);
            return it->second.first;
        }
    }
    ChunkPtr c = decodeChunk(cx, cy);   // ohne Lock (teuer)
    std::lock_guard<std::mutex> lk(m_mutex);
    auto it = m_cache.find(key);
    if (it != m_cache.end()) return it->second.first;   // anderer Thread war schneller
    m_lru.push_front(key);
    m_cache[key] = { c, m_lru.begin() };
    while (m_cache.size() > kCacheChunks) {
        m_cache.erase(m_lru.back());
        m_lru.pop_back();
    }
    return c;
}

void WorldData::sample(i64 row, i64 col, f32& heightM, bool& water) {
    const i64 W = m_info.width, H = m_info.height;
    row = std::clamp<i64>(row, 0, H - 1);
    col = ((col % W) + W) % W;
    const u32 n = m_info.chunk;
    ChunkPtr c = getChunk((u32)(col / n), (u32)(row / n));
    const size_t k = (size_t)(row % n) * n + (size_t)(col % n);
    heightM = c->height[k];
    water   = c->water[k] != 0;
}

Climate WorldData::climateCell(i64 row, i64 col) const {
    const i64 W = m_info.climateW, H = m_info.climateH;
    row = std::clamp<i64>(row, 0, H - 1);
    col = ((col % W) + W) % W;
    return (Climate)m_climate[(size_t)row * W + (size_t)col];
}

Vegetation WorldData::vegetationCell(i64 row, i64 col) const {
    const i64 W = m_info.vegW, H = m_info.vegH;
    row = std::clamp<i64>(row, 0, H - 1);
    col = ((col % W) + W) % W;
    return (Vegetation)m_veg[(size_t)row * W + (size_t)col];
}

bool WorldData::treeCover(f64 lat, f64 lon, f32& cover, f32& needle) const {
    if (m_trees.empty()) return false;
    // weich (bilinear) zwischen den Zellmitten
    const f64 deg = 180.0 / m_treesH;
    const f64 fr = (90.0 - lat) / deg - 0.5, fc = (lon + 180.0) / deg - 0.5;
    const i64 r0 = (i64)std::floor(fr), c0 = (i64)std::floor(fc);
    const f32 v = (f32)(fr - r0), u = (f32)(fc - c0);
    f32 cv = 0.f, nd = 0.f, wsum = 0.f;
    for (int dr = 0; dr <= 1; ++dr)
        for (int dc = 0; dc <= 1; ++dc) {
            const i64 r = std::clamp<i64>(r0 + dr, 0, (i64)m_treesH - 1);
            i64 c = (c0 + dc) % (i64)m_treesW; if (c < 0) c += m_treesW;
            const u8 b = m_trees[(size_t)r * m_treesW + (size_t)c];
            const f32 wgt = (dr ? v : 1.f - v) * (dc ? u : 1.f - u);
            const f32 cc = (f32)(b >> 4) / 15.f;
            cv += cc * wgt;
            nd += (f32)(b & 15) / 15.f * cc * wgt;   // nach Bedeckung gewichtet
            wsum += cc * wgt;
        }
    cover = cv;
    needle = wsum > 1e-4f ? nd / wsum : 0.f;
    return true;
}

f32 WorldData::oceanDepth(i64 row, i64 col) const {
    if (m_depth.empty()) return 0.f;
    // Zellmitte → Tiefenraster (bilinear, damit der Meeresgrund weich verläuft)
    const f64 lat = cellLat(row), lon = cellLon(col);
    const f64 dd = 180.0 / m_depthH;
    const f64 fr = (90.0 - lat) / dd - 0.5, fc = (lon + 180.0) / dd - 0.5;
    const i64 r = (i64)std::floor(fr), c = (i64)std::floor(fc);
    const f32 v = (f32)(fr - r), u = (f32)(fc - c);
    auto at = [&](i64 rr, i64 cc) {
        rr = std::clamp<i64>(rr, 0, (i64)m_depthH - 1);
        cc = ((cc % (i64)m_depthW) + m_depthW) % (i64)m_depthW;
        const f32 k = m_depth[(size_t)rr * m_depthW + (size_t)cc] / 255.f;
        return k * k * 6000.f;
    };
    const f32 a = at(r, c), b = at(r, c + 1), cc = at(r + 1, c), d = at(r + 1, c + 1);
    return (a + (b - a) * u) * (1.f - v) + (cc + (d - cc) * u) * v;
}

} // namespace wg
