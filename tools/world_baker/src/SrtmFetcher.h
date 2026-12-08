#pragma once
#include <string>
#include <vector>
#include <filesystem>
#include <cstdint>
#include <cmath>
#include <curl/curl.h>

// ─────────────────────────────────────────────────────────────────
//  SrtmFetcher
//
//  Lädt SRTM-Höhendaten (30m Auflösung) von OpenTopoData
//  Kein API-Key nötig.
//
//  API: https://api.opentopodata.org/v1/srtm30m?locations=lat,lon|lat,lon...
//  Limit: 100 Punkte pro Request, ~1 Request/Sekunde
//
//  Für den World Baker samplen wir bei 100m Auflösung, also
//  nutzen wir die SRTM-30m Daten direkt ohne Upsampling.
// ─────────────────────────────────────────────────────────────────

namespace fs = std::filesystem;

class SrtmFetcher {
public:
    explicit SrtmFetcher(const fs::path& cacheDir) : m_cacheDir(cacheDir) {
        fs::create_directories(cacheDir);
        curl_global_init(CURL_GLOBAL_DEFAULT);
    }

    ~SrtmFetcher() {
        curl_global_cleanup();
    }

    // Holt Höhen für ein Batch von (lat,lon) Paaren
    // Gibt int16_t Höhen zurück (-500..9000 m), -9999 = kein Daten
    struct LatLon { double lat, lon; };

    std::vector<int16_t> fetchBatch(const std::vector<LatLon>& points) {
        // Cache-Key aus Koordinaten-Hash
        std::string cacheKey = makeCacheKey(points);
        fs::path cachePath = m_cacheDir / (cacheKey + ".bin");

        // Aus Cache laden falls vorhanden
        if (fs::exists(cachePath)) {
            return loadCache(cachePath, points.size());
        }

        // Baue URL
        std::string url = "https://api.opentopodata.org/v1/srtm30m?locations=";
        for (size_t i = 0; i < points.size(); ++i) {
            if (i > 0) url += "|";
            char buf[64];
            snprintf(buf, sizeof(buf), "%.6f,%.6f", points[i].lat, points[i].lon);
            url += buf;
        }

        // HTTP-Request
        std::string response = httpGet(url);
        if (response.empty()) {
            return std::vector<int16_t>(points.size(), -9999);
        }

        // Parse JSON response
        // Format: {"results":[{"elevation":1234.5,...},...],"status":"OK"}
        std::vector<int16_t> heights = parseResponse(response, points.size());

        // In Cache speichern
        saveCache(cachePath, heights);

        return heights;
    }

private:
    fs::path m_cacheDir;

    static size_t writeCallback(void* contents, size_t size,
                                 size_t nmemb, std::string* out) {
        out->append(static_cast<char*>(contents), size * nmemb);
        return size * nmemb;
    }

    std::string httpGet(const std::string& url) {
        CURL* curl = curl_easy_init();
        if (!curl) return "";

        std::string response;
        curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeCallback);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
        curl_easy_setopt(curl, CURLOPT_USERAGENT, "WorldGame-Baker/1.0");

        CURLcode res = curl_easy_perform(curl);
        curl_easy_cleanup(curl);

        if (res != CURLE_OK) return "";
        return response;
    }

    std::vector<int16_t> parseResponse(const std::string& json, size_t count) {
        std::vector<int16_t> heights(count, -9999);

        // Einfaches JSON-Parsing ohne externe Library
        // Sucht nach "elevation": Zahlen
        size_t pos = 0;
        size_t idx = 0;
        while (idx < count) {
            pos = json.find("\"elevation\":", pos);
            if (pos == std::string::npos) break;
            pos += 12; // skip "elevation":

            // Skip whitespace
            while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\n'))
                ++pos;

            // Null-Wert (kein Daten für Ozean etc.)
            if (json.substr(pos, 4) == "null") {
                heights[idx] = 0; // Ozean = 0m
                ++idx;
                ++pos;
                continue;
            }

            // Parse Zahl
            char* end;
            double val = std::strtod(json.c_str() + pos, &end);
            if (end != json.c_str() + pos) {
                // Clamp auf int16_t Range
                heights[idx] = static_cast<int16_t>(
                    std::max(-500.0, std::min(9000.0, val)));
            }
            ++idx;
        }
        return heights;
    }

    std::string makeCacheKey(const std::vector<LatLon>& points) {
        // Hash aus erstem + letztem Punkt + Anzahl
        char buf[64];
        snprintf(buf, sizeof(buf), "%.3f_%.3f_%zu",
                 points[0].lat, points[0].lon, points.size());
        return std::string(buf);
    }

    std::vector<int16_t> loadCache(const fs::path& path, size_t count) {
        std::vector<int16_t> heights(count, -9999);
        FILE* f = fopen(path.string().c_str(), "rb");
        if (!f) return heights;
        fread(heights.data(), sizeof(int16_t), count, f);
        fclose(f);
        return heights;
    }

    void saveCache(const fs::path& path, const std::vector<int16_t>& heights) {
        FILE* f = fopen(path.string().c_str(), "wb");
        if (!f) return;
        fwrite(heights.data(), sizeof(int16_t), heights.size(), f);
        fclose(f);
    }
};
