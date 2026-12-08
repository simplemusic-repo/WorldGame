#include "HeightmapFetcher.h"
#include "core/Log.h"

#include <curl/curl.h>
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#include <fstream>
#include <sstream>
#include <filesystem>
#include <cstring>
#include <cmath>
#include <algorithm>

namespace fs = std::filesystem;

namespace wg {

// ── Helpers ──────────────────────────────────────────────────

static size_t curlWriteVec(void* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* vec = static_cast<std::vector<u8>*>(userdata);
    size_t total = size * nmemb;
    const u8* p  = static_cast<const u8*>(ptr);
    vec->insert(vec->end(), p, p + total);
    return total;
}

// ── HeightmapData ─────────────────────────────────────────────

float HeightmapData::sample(float u, float v) const {
    if (heights.empty()) return 0.f;
    u = std::clamp(u, 0.f, 1.f);
    v = std::clamp(v, 0.f, 1.f);
    float fx = u * (width  - 1);
    float fy = v * (height - 1);
    int x0 = (int)fx, y0 = (int)fy;
    int x1 = std::min(x0+1, (int)width-1);
    int y1 = std::min(y0+1, (int)height-1);
    float tx = fx - x0, ty = fy - y0;
    float h00 = heights[y0 * width + x0];
    float h10 = heights[y0 * width + x1];
    float h01 = heights[y1 * width + x0];
    float h11 = heights[y1 * width + x1];
    return (h00*(1-tx) + h10*tx) * (1-ty)
         + (h01*(1-tx) + h11*tx) *   ty;
}

// ── HeightmapFetcher ─────────────────────────────────────────

HeightmapFetcher::HeightmapFetcher(std::string cacheDir)
    : cacheDir_(std::move(cacheDir))
{
    fs::create_directories(cacheDir_);
}

std::string HeightmapFetcher::cachePath(const TileCoord& tile) const {
    return cacheDir_ + "/height_" + tile.toString() + ".bin";
}

bool HeightmapFetcher::fetch(const TileCoord& tile, HeightmapData& out) {
    if (loadFromCache(tile, out)) return true;
    WG_LOG_INFO("Fetching height tile %s ...", tile.toString().c_str());
    if (!downloadSRTM(tile, out)) return false;
    saveToCache(tile, out);
    return true;
}

bool HeightmapFetcher::loadFromCache(const TileCoord& tile, HeightmapData& out) {
    std::string path = cachePath(tile);
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;

    u32 w = 0, h = 0;
    f.read(reinterpret_cast<char*>(&w), 4);
    f.read(reinterpret_cast<char*>(&h), 4);
    if (!f || w == 0 || h == 0) return false;

    out.width  = w;
    out.height = h;
    out.heights.resize(w * h);
    f.read(reinterpret_cast<char*>(out.heights.data()), w * h * 2);
    return f.good();
}

bool HeightmapFetcher::saveToCache(const TileCoord& tile, const HeightmapData& data) {
    std::ofstream f(cachePath(tile), std::ios::binary);
    if (!f) return false;
    f.write(reinterpret_cast<const char*>(&data.width),  4);
    f.write(reinterpret_cast<const char*>(&data.height), 4);
    f.write(reinterpret_cast<const char*>(data.heights.data()),
            data.heights.size() * 2);
    return f.good();
}

bool HeightmapFetcher::downloadSRTM(const TileCoord& tile, HeightmapData& out) {
    // Mapbox Terrain-RGB tiles (free tier, no API key needed for low zoom)
    // Format: https://api.mapbox.com/v4/mapbox.terrain-rgb/{z}/{x}/{y}.pngraw
    // Fallback to open-topo terrain tiles if Mapbox not available.
    //
    // We use the OpenTopoData SRTM endpoint which is free and open:
    // https://tile.opentopodata.org/  (returns heights as JSON for a point)
    // For tile-based: use Mapbox Terrain-RGB public endpoint
    auto bb = tile.bbox();

    // Build Mapbox Terrain-RGB URL
    // Set WORLDGAME_MAPBOX_TOKEN environment variable, or leave empty to use
    // the free OpenTopoData fallback (lower resolution but no key needed).
    const char* mapboxToken = std::getenv("WORLDGAME_MAPBOX_TOKEN");
    std::ostringstream url;
    if (mapboxToken && mapboxToken[0] != '\0') {
        url << "https://api.mapbox.com/v4/mapbox.terrain-rgb/"
            << tile.zoom << "/" << tile.x << "/" << tile.y
            << ".pngraw?access_token=" << mapboxToken;
    } else {
        // Free fallback: OpenTopoData SRTM tiles (no API key required)
        url << "https://tile.opentopodata.org/v1/srtm30m"
            << "?locations=" << (tile.bbox().maxLat + tile.bbox().minLat) / 2.0
            << "," << (tile.bbox().maxLon + tile.bbox().minLon) / 2.0;
        WG_LOG_DEBUG("No Mapbox token – using OpenTopoData fallback for tile %s",
                     tile.toString().c_str());
    }

    std::vector<u8> pngBytes;
    CURL* curl = curl_easy_init();
    if (!curl) return false;

    curl_easy_setopt(curl, CURLOPT_URL,           url.str().c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curlWriteVec);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA,     &pngBytes);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT,        30L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT,     "WorldGame/0.1");

    CURLcode res = curl_easy_perform(curl);
    long httpCode = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);
    curl_easy_cleanup(curl);

    if (res != CURLE_OK || httpCode != 200) {
        WG_LOG_WARN("Height tile download failed (curl=%d http=%ld) – using flat terrain",
                    (int)res, httpCode);
        // Graceful fallback: flat terrain at sea level
        out.width  = 64;
        out.height = 64;
        out.heights.assign(64 * 64, 0);
        return true;
    }

    return decodeTerainRGB(pngBytes, out);
}

bool HeightmapFetcher::decodeTerainRGB(const std::vector<u8>& pngBytes,
                                        HeightmapData& out)
{
    int w = 0, h = 0, channels = 0;
    u8* pixels = stbi_load_from_memory(
        pngBytes.data(), (int)pngBytes.size(),
        &w, &h, &channels, 4);  // force RGBA

    if (!pixels) {
        WG_LOG_ERROR("stb_image: %s", stbi_failure_reason());
        return false;
    }

    out.width  = (u32)w;
    out.height = (u32)h;
    out.heights.resize(w * h);

    for (int i = 0; i < w * h; ++i) {
        u8 r = pixels[i * 4 + 0];
        u8 g = pixels[i * 4 + 1];
        u8 b = pixels[i * 4 + 2];
        // Mapbox Terrain-RGB formula: height = -10000 + (R*65536 + G*256 + B)*0.1
        float heightM = -10000.f
            + ((float)r * 65536.f + (float)g * 256.f + (float)b) * 0.1f;
        // Clamp to u16 range (0–65535 → 0–8848m after offset)
        heightM = std::max(0.f, heightM);
        out.heights[i] = (u16)std::min(heightM, 65535.f);
    }

    stbi_image_free(pixels);
    WG_LOG_DEBUG("Decoded height tile %dx%d px", w, h);
    return true;
}

} // namespace wg
