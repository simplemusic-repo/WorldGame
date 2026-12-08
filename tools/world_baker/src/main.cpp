#include "WorldFormat.h"
#include "BiomeClassifier.h"
#include "SrtmFetcher.h"

#include <zstd.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <vector>
#include <string>
#include <filesystem>
#include <chrono>
#include <thread>

namespace fs = std::filesystem;

// ─────────────────────────────────────────────────────────────────
//  Hilfsfunktionen
// ─────────────────────────────────────────────────────────────────

static double now_sec() {
    auto t = std::chrono::steady_clock::now();
    return std::chrono::duration<double>(t.time_since_epoch()).count();
}

static void printProgress(int row, int totalRows, double startTime) {
    if (row % 500 != 0) return;
    double elapsed = now_sec() - startTime;
    double pct = (double)row / totalRows;
    double eta = pct > 0.001 ? elapsed / pct * (1.0 - pct) : 0.0;
    printf("\r  Zeile %6d / %6d  (%5.1f%%)  ETA: %5.0f s   ",
           row, totalRows, pct * 100.0, eta);
    fflush(stdout);
}

// Komprimiert einen Buffer mit zstd
static std::vector<uint8_t> zstdCompress(const void* data, size_t size, int level = 15) {
    size_t bound = ZSTD_compressBound(size);
    std::vector<uint8_t> out(bound);
    size_t compressed = ZSTD_compress(out.data(), bound, data, size, level);
    if (ZSTD_isError(compressed)) {
        fprintf(stderr, "zstd error: %s\n", ZSTD_getErrorName(compressed));
        return {};
    }
    out.resize(compressed);
    return out;
}

// Schreibt Block in Datei, gibt Offset + Größe zurück
static bool writeBlock(FILE* f, const std::vector<uint8_t>& data,
                        uint64_t& outOffset, uint64_t& outSize) {
    outOffset = (uint64_t)ftell(f);
    outSize   = data.size();
    return fwrite(data.data(), 1, data.size(), f) == data.size();
}

// ─────────────────────────────────────────────────────────────────
//  Hauptprogramm
// ─────────────────────────────────────────────────────────────────

int main(int argc, char* argv[]) {
    printf("╔════════════════════════════════════════╗\n");
    printf("║   WorldGame — World Baker v1.0          ║\n");
    printf("║   Erstellt world.bin (~40 MB)           ║\n");
    printf("╚════════════════════════════════════════╝\n\n");

    // Output-Pfad
    fs::path outputPath = "world.bin";
    if (argc > 1) outputPath = argv[1];

    // Cache-Verzeichnis für SRTM-Daten
    fs::path cacheDir = "baker_cache";
    if (argc > 2) cacheDir = argv[2];

    printf("Output:     %s\n", outputPath.string().c_str());
    printf("SRTM-Cache: %s\n\n", cacheDir.string().c_str());

    // ── Weltgitter ───────────────────────────────────────────────
    const int   COLS     = WORLD_COLS;
    const int   ROWS     = WORLD_ROWS;
    const double CSIZE   = CELL_SIZE_DEG;
    const size_t TOTAL   = (size_t)COLS * ROWS;

    printf("Weltgitter: %d × %d Zellen\n", COLS, ROWS);
    printf("Auflösung:  %.0f m / Punkt\n", CSIZE * 111320.0);
    printf("Gesamt:     %.1f Mrd. Punkte\n\n", TOTAL / 1e9);

    // ── Daten-Arrays ─────────────────────────────────────────────
    // Land-Maske: 1 bit pro Zelle → uint8_t Array, Bit i = Bit (i%8) in Byte (i/8)
    size_t maskBytes = (TOTAL + 7) / 8;
    std::vector<uint8_t> landMask(maskBytes, 0);

    // Höhen + Biome werden nur für Landpunkte gespeichert
    // Wir schätzen ~30% Land → ~1.8 Mrd Punkte
    // Pre-allozieren mit Reserve
    size_t landReserve = (size_t)(TOTAL * 0.32);
    std::vector<int16_t> heights;   heights.reserve(landReserve);
    std::vector<uint8_t> biomes;    biomes.reserve(landReserve); // 4 bit gepackt → /2

    uint32_t landCount = 0;

    SrtmFetcher fetcher(cacheDir);

    // ── Verarbeitung Zeile für Zeile ─────────────────────────────
    printf("Verarbeite Weltkarte...\n");
    double startTime = now_sec();

    // Batch-Größe für SRTM-API: 100 Punkte pro Request
    const int BATCH = 100;
    std::vector<SrtmFetcher::LatLon> batch;
    batch.reserve(BATCH);

    // Zwischenspeicher für einen Batch
    struct PendingPoint {
        int col, row;
        double lat, lon;
    };
    std::vector<PendingPoint> pending;
    pending.reserve(BATCH);

    int16_t prevHeight = 0; // Für Delta-Kodierung

    auto flushBatch = [&]() {
        if (batch.empty()) return;

        // Rate-Limiting: OpenTopoData erlaubt ~1 req/s
        static double lastRequest = 0.0;
        double t = now_sec();
        double wait = 1.1 - (t - lastRequest);
        if (wait > 0.0) {
            std::this_thread::sleep_for(
                std::chrono::milliseconds((int)(wait * 1000)));
        }
        lastRequest = now_sec();

        auto batchHeights = fetcher.fetchBatch(batch);

        for (size_t i = 0; i < pending.size(); ++i) {
            int16_t h = batchHeights[i];
            const PendingPoint& p = pending[i];
            size_t cellIdx = (size_t)p.row * COLS + p.col;

            bool isLand = (h > -50); // Küstenlinien etwas großzügig

            if (isLand) {
                // Land-Bit setzen
                landMask[cellIdx / 8] |= (uint8_t)(1 << (cellIdx % 8));

                // Delta-Höhe (relativ zum vorherigen Landpunkt)
                int16_t delta = (int16_t)(h - prevHeight);
                heights.push_back(delta);
                prevHeight = h;

                // Biom klassifizieren
                uint8_t biome = BiomeClassifier::classify(p.lat, p.lon, h);

                // 4-bit Biome packen: 2 Biome pro Byte
                if (landCount % 2 == 0) {
                    biomes.push_back(biome & 0x0F);  // Low nibble
                } else {
                    biomes.back() |= (uint8_t)((biome & 0x0F) << 4); // High nibble
                }

                ++landCount;
            }
        }

        batch.clear();
        pending.clear();
    };

    for (int row = 0; row < ROWS; ++row) {
        printProgress(row, ROWS, startTime);

        double lat = 90.0 - row * CSIZE - CSIZE * 0.5;

        for (int col = 0; col < COLS; ++col) {
            double lon = -180.0 + col * CSIZE + CSIZE * 0.5;

            batch.push_back({lat, lon});
            pending.push_back({col, row, lat, lon});

            if ((int)batch.size() >= BATCH) {
                flushBatch();
            }
        }
    }
    flushBatch(); // Letzten Batch verarbeiten

    printf("\n\nVerarbeitung abgeschlossen.\n");
    printf("Landpunkte: %u (%.1f%% der Welt)\n",
           landCount, (double)landCount / TOTAL * 100.0);

    // ── Komprimierung ─────────────────────────────────────────────
    printf("\nKomprimiere Daten (zstd Level 15)...\n");

    printf("  Land-Maske (%zu MB)...", maskBytes / 1024 / 1024);
    auto compMask = zstdCompress(landMask.data(), maskBytes);
    printf(" → %.1f MB\n", compMask.size() / 1e6);

    size_t heightBytes = heights.size() * sizeof(int16_t);
    printf("  Höhendaten (%zu MB)...", heightBytes / 1024 / 1024);
    auto compHeight = zstdCompress(heights.data(), heightBytes);
    printf(" → %.1f MB\n", compHeight.size() / 1e6);

    size_t biomeBytes = biomes.size();
    printf("  Biom-Daten (%zu MB)...", biomeBytes / 1024 / 1024);
    auto compBiome = zstdCompress(biomes.data(), biomeBytes);
    printf(" → %.1f MB\n", compBiome.size() / 1e6);

    double totalMB = (compMask.size() + compHeight.size() + compBiome.size() + sizeof(WBHeader)) / 1e6;
    printf("\nGesamt komprimiert: %.1f MB\n\n", totalMB);

    // ── Datei schreiben ───────────────────────────────────────────
    printf("Schreibe %s...\n", outputPath.string().c_str());

    FILE* f = fopen(outputPath.string().c_str(), "wb");
    if (!f) {
        fprintf(stderr, "Fehler: Kann %s nicht öffnen!\n", outputPath.string().c_str());
        return 1;
    }

    // Header-Platzhalter
    WBHeader hdr{};
    hdr.magic        = WB_MAGIC;
    hdr.version      = WB_VERSION;
    hdr.cols         = (uint32_t)COLS;
    hdr.rows         = (uint32_t)ROWS;
    hdr.cell_size_deg = (float)CSIZE;
    hdr.land_count   = landCount;
    fwrite(&hdr, sizeof(hdr), 1, f);

    // Blöcke schreiben
    writeBlock(f, compMask,   hdr.mask_offset,   hdr.mask_size);
    writeBlock(f, compHeight, hdr.height_offset, hdr.height_size);
    writeBlock(f, compBiome,  hdr.biome_offset,  hdr.biome_size);

    // Header mit korrekten Offsets überschreiben
    rewind(f);
    fwrite(&hdr, sizeof(hdr), 1, f);
    fclose(f);

    double elapsed = now_sec() - startTime;
    printf("\n✅ Fertig! world.bin erstellt.\n");
    printf("   Größe:    %.1f MB\n", fs::file_size(outputPath) / 1e6);
    printf("   Dauer:    %.0f Minuten\n", elapsed / 60.0);
    printf("\nLege world.bin in denselben Ordner wie WorldGame.\n");

    return 0;
}
