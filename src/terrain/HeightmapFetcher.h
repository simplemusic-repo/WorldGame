#pragma once
#include "TileCoord.h"
#include "core/Types.h"
#include <string>
#include <vector>
#include <functional>

// ─────────────────────────────────────────────────────────────
//  HeightmapFetcher.h
//  Downloads SRTM/Mapbox Terrain-RGB tiles and stores them
//  in the local disk cache.
//
//  First run:  fetches from internet → saves to cache
//  Later runs: loads straight from cache (< 1ms per tile)
// ─────────────────────────────────────────────────────────────

namespace wg {

// 16-bit height values in metres (0–8848)
struct HeightmapData {
    std::vector<u16> heights;  // row-major, [row * width + col]
    u32 width  = 0;
    u32 height = 0;

    // Sample bilinearly at normalised (u,v) ∈ [0,1]
    float sample(float u, float v) const;
};

class HeightmapFetcher {
public:
    explicit HeightmapFetcher(std::string cacheDir);

    // Synchronous fetch (call from worker thread)
    // Returns true on success, fills `out`
    bool fetch(const TileCoord& tile, HeightmapData& out);

    // Progress callback: called with bytes downloaded / total
    std::function<void(size_t done, size_t total)> onProgress;

private:
    bool loadFromCache (const TileCoord& tile, HeightmapData& out);
    bool downloadSRTM  (const TileCoord& tile, HeightmapData& out);
    bool saveToCache   (const TileCoord& tile, const HeightmapData& data);

    std::string cacheDir_;
    std::string cachePath(const TileCoord& tile) const;

    // Decode Mapbox Terrain-RGB PNG: height = -10000 + (R*256*256 + G*256 + B)*0.1
    static bool decodeTerainRGB(const std::vector<u8>& pngBytes,
                                HeightmapData& out);
};

} // namespace wg
