#pragma once
#include "core/Types.h"
#include <string>
#include <cmath>

// ─────────────────────────────────────────────────────────────
//  TileCoord.h  –  Web Mercator tile coordinate (zoom/x/y)
//  Same tile system used by OpenStreetMap, Mapbox, etc.
// ─────────────────────────────────────────────────────────────

namespace wg {

struct TileCoord {
    int zoom = 0;
    int x    = 0;
    int y    = 0;

    bool operator==(const TileCoord& o) const {
        return zoom == o.zoom && x == o.x && y == o.y;
    }

    std::string toString() const {
        return std::to_string(zoom) + "_"
             + std::to_string(x)    + "_"
             + std::to_string(y);
    }

    // Convert geographic coordinates to tile at a given zoom level
    static TileCoord fromLatLon(double lat, double lon, int zoom) {
        int n = 1 << zoom;
        int tx = (int)std::floor((lon + 180.0) / 360.0 * n);
        double latRad = lat * M_PI / 180.0;
        int ty = (int)std::floor(
            (1.0 - std::log(std::tan(latRad) + 1.0 / std::cos(latRad)) / M_PI)
            / 2.0 * n
        );
        return { zoom, tx, ty };
    }

    // Bounding box of this tile in geographic coordinates
    struct BBox { double minLat, minLon, maxLat, maxLon; };
    BBox bbox() const {
        int n = 1 << zoom;
        auto tileToLon = [&](int tx) { return tx / (double)n * 360.0 - 180.0; };
        auto tileToLat = [&](int ty) {
            double n2 = M_PI - 2.0 * M_PI * ty / (double)n;
            return 180.0 / M_PI * std::atan(0.5 * (std::exp(n2) - std::exp(-n2)));
        };
        return { tileToLat(y+1), tileToLon(x), tileToLat(y), tileToLon(x+1) };
    }
};

} // namespace wg

// Hash for use in std::unordered_map
namespace std {
template<> struct hash<wg::TileCoord> {
    size_t operator()(const wg::TileCoord& t) const {
        return hash<int>()(t.zoom)
             ^ (hash<int>()(t.x) << 16)
             ^ (hash<int>()(t.y) << 32);
    }
};
}
