#pragma once
#include "core/Types.h"
#include "terrain/TerrainTile.h"
#include "voxel/Blocks.h"

#include <bgfx/bgfx.h>
#include <glm/glm.hpp>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// ─────────────────────────────────────────────────────────────
//  VoxelWorld.h  –  die Welt aus Blöcken (wie Minecraft)
//
//  Die Erde bleibt die Vorlage: jede 1-m-Säule bekommt ihre Höhe,
//  ihr Wasser und ihr Material (Gras, Waldboden, Sand, Schnee, Fels …)
//  aus den Weltdaten und dem Biom. Bäume wachsen aus Stamm- und
//  Laubblöcken, je nach Biom Laubbaum, Birke, Fichte, Kiefer, Palme,
//  Akazie oder Dschungelbaum.
//
//  Weite Sicht wie bei „Distant Horizons“: um die Figur 1-m-Blöcke,
//  weiter weg immer größere Blöcke (2, 4, 8 … m) in einem Viertelbaum,
//  so bleibt die Zahl der Dreiecke klein.
//
//  Spieler können Blöcke abbauen und setzen; die Änderungen werden
//  mit Länge/Breite gespeichert (Datei bloecke.bin, später Server).
//  Alles wird in Hintergrund-Threads gebaut; der Hauptthread lädt
//  nur fertige Netze hoch.
// ─────────────────────────────────────────────────────────────

namespace wg {

class WorldData;
struct Frustum;

struct BlockVertex {
    f32 x, y, z;
    u32 tint;                       // rgb = Biomfarbe (×2 im Shader), a = Umgebungsverdeckung
    u8  layer, face, flags, edgeSize;
    static bgfx::VertexLayout layout;
    static void initLayout();
};

struct RayHit {
    glm::ivec3 block{ 0 };   // getroffener Block
    glm::ivec3 normal{ 0 };  // Seite, an der der Strahl eintrat
    f32 dist = 0.f;
    u8  id = 0;
};

class VoxelWorld {
public:
    static constexpr i32 kChunk    = 16;   // Blöcke je Chunk-Kante
    static constexpr i32 kMaxLevel = 8;    // größte Blöcke: 256 m

    VoxelWorld() = default;
    ~VoxelWorld();

    // (neu) starten für einen Ursprung; Änderungen der Spieler werden geladen
    void start(WorldData* world, const WorldOrigin& origin);
    // Threads anhalten, Grafikdaten freigeben (vor dem Abschalten der Grafik)
    void shutdown();

    // lod0 = Radius mit 1-m-Blöcken, maxDist = Sichtweite der Blockwelt (m)
    void setView(f32 lod0, f32 maxDist) { m_lod0 = lod0; m_maxDist = maxDist; m_forceDesired = true; }
    void setCoast(const class CoastMask* c) { m_coast = c; }
    void setRivers(const class RiverNet* r) { m_rivers = r; }
    // Gebiet (Weltmeter x0, z0, x1, z1) neu bauen
    void invalidateArea(const glm::vec4& area);

    void update(const glm::vec3& focus);
    void draw(bgfx::ViewId view, bgfx::ProgramHandle prog, const Frustum& fr, const glm::vec3& cam, f32 dMin, f32 dMax) const;
    void drawWater(bgfx::ViewId view, bgfx::ProgramHandle prog, const Frustum& fr, const glm::vec3& cam, f32 dMin, f32 dMax) const;
    void drawShadow(bgfx::ViewId view, bgfx::ProgramHandle prog, const glm::vec3& c, f32 r) const;

    // Blockabfragen (Hauptthread): Änderungen > geladenes Stück > Rechnung
    [[nodiscard]] u8 blockAt(i32 x, i32 y, i32 z) const;
    [[nodiscard]] bool solidAt(i32 x, i32 y, i32 z) const { return isSolid(blockAt(x, y, z)); }
    // oberster fester Block einer Säule (Rechnung, ohne Bäume)
    [[nodiscard]] i32 groundTop(i32 x, i32 z) const;
    // Oberfläche einer Säule (Rechnung): oberster fester Block, Wasser darüber?, Bodenart, Waldanteil
    struct Surface { i32 top = 0; bool water = false; u8 surf = 0; f32 forest = 0.f; bool desert = false; };
    [[nodiscard]] Surface surfaceAt(i32 x, i32 z) const;
    // Höhlen: ist der Block (unter der Oberfläche top) ausgehöhlt? Boden einer Höhle in dieser Säule (INT_MIN: keine)
    // (Gänge, Kammern, schräge Eingänge, waagerechte Stollen in Hängen; nie mehr als 3 Blöcke Luft übereinander)
    [[nodiscard]] bool caveAir(i32 x, i32 y, i32 z, i32 top) const;
    [[nodiscard]] i32 caveFloor(i32 x, i32 z, i32 top) const;
    [[nodiscard]] static f32 ravineAt(i32 x, i32 z);   // Tiefe einer Schlucht unter der Oberfläche (0: keine)
    // schräger Höhleneingang einer 80-m-Zelle (Mund an der Oberfläche, Richtung hinab)
    static constexpr i32 kRampCellSize = 80;
    static bool rampMouth(i32 cx, i32 cz, glm::vec2& mouth, glm::vec2& dir);
    // Stollen einer 96-m-Zelle (Mund: Boden am Eingang, Richtung hinein)
    static constexpr i32 kAditCellSize = 96;
    [[nodiscard]] bool aditInCell(i32 cx, i32 cz, glm::vec3& mouth, glm::vec2& dir) const {
        const Adit a = aditOf(cx, cz);
        if (!a.has) return false;
        mouth = { a.ex, (f32)a.floorY, a.ez }; dir = { a.ux, a.uz };
        return true;
    }
    // Test: Mund eines Stollens in der Nähe (Boden am Eingang, Richtung hinein)
    [[nodiscard]] bool findAdit(const glm::vec3& near, glm::vec3& mouth, glm::vec2& dir) const {
        const i32 cx0 = (i32)std::floor(near.x / (f32)kAditCell), cz0 = (i32)std::floor(near.z / (f32)kAditCell);
        for (i32 r = 0; r < 6; ++r)
            for (i32 cz = cz0 - r; cz <= cz0 + r; ++cz)
                for (i32 cx = cx0 - r; cx <= cx0 + r; ++cx) {
                    if (std::max(std::abs(cx - cx0), std::abs(cz - cz0)) != r) continue;
                    const Adit a = aditOf(cx, cz);
                    if (!a.has) continue;
                    mouth = { a.ex, (f32)a.floorY, a.ez }; dir = { a.ux, a.uz };
                    return true;
                }
        return false;
    }
    // Standhöhe (Welt-y) an einer Stelle: oberster fester Block unter yFrom
    // Ladefortschritt der Sicht: Anteil der gewünschten Stücke in der Nähe, die fertig sind (0…1)
    [[nodiscard]] f32 viewReady() const { return m_viewReady.load(); }
    // Karte: mittlere Farbe je Texturebene setzen; Farbe der Welt von oben an (x, z) aus dem feinsten fertigen Stück
    void setLayerColors(std::vector<glm::vec3> c) { m_layerCol = std::move(c); }
    bool sampleTop(f32 x, f32 z, u32& rgba) const;
    [[nodiscard]] f32 standY(f32 x, f32 z, f32 yFrom) const;
    bool setBlock(i32 x, i32 y, i32 z, u8 b);
    bool raycast(const glm::vec3& o, const glm::vec3& d, f32 maxD, RayHit& hit) const;
    [[nodiscard]] bool nearReady(const glm::vec3& p) const;   // 1-m-Stück unter der Figur fertig?

    std::function<void()> bind;        // Texturen binden (Blockliste, Schatten, Pfade) vor jedem Zeichnen
    std::function<void()> bindWater;   // Texturen des Wassers (Wasserbild, Meerestiefe, Schaum)

    void debugColumn(i32 x, i32 z) const;   // Test: Werte einer Säule ins Log
    void saveEdits() const;
    [[nodiscard]] size_t chunkCount() const { return m_chunks.size(); }
    [[nodiscard]] u64 triangles() const { return m_tris; }
    [[nodiscard]] i32 pendingJobs() const { return m_pendingJobs.load(); }

    // ── intern (öffentlich für den Generator in VoxelWorld.cpp) ──
    struct Volume {
        i32 bx0 = 0, bz0 = 0, ymin = 0, ymax = 0, H = 0;   // Blockkoordinaten der Ecke (ohne Rand)
        std::vector<u8> data;                               // (kChunk+2)² × H, mit 1 Block Rand
        [[nodiscard]] u8 get(i32 lx, i32 y, i32 lz) const {
            if (y < ymin) return BStone;
            if (y > ymax) return BAir;
            return data[((size_t)(y - ymin) * (kChunk + 2) + (lz + 1)) * (kChunk + 2) + (lx + 1)];
        }
        u8& at(i32 lx, i32 y, i32 lz) { return data[((size_t)(y - ymin) * (kChunk + 2) + (lz + 1)) * (kChunk + 2) + (lx + 1)]; }
    };
    struct EditPt { i32 x, y, z; u8 b; };

private:
    struct Mesh {
        bgfx::VertexBufferHandle vb = BGFX_INVALID_HANDLE, wvb = BGFX_INVALID_HANDLE;
        bgfx::IndexBufferHandle  ib = BGFX_INVALID_HANDLE, wib = BGFX_INVALID_HANDLE;
        glm::vec3 mn{ 0.f }, mx{ 0.f };
        u32 tris = 0;
    };
    struct Chunk {
        i32 L = 0, cx = 0, cz = 0;
        Mesh mesh;
        bool ready = false;      // Netz vorhanden
        bool pending = false;    // Auftrag läuft
        u32 version = 0;         // erhöht bei Änderungen (Abbauen/Setzen)
        u32 meshVersion = 0;
        f64 lastUsed = 0.0;
        std::vector<u32> top;    // Farbe jeder Säule von oben (Karte), C×C, RGBA
    };
    struct Job {
        i32 L = 0, cx = 0, cz = 0;
        u32 version = 0;
        f32 prio = 0.f;
        std::vector<EditPt> edits;
    };
    struct Built {
        i32 L = 0, cx = 0, cz = 0;
        u32 version = 0;
        std::vector<BlockVertex> v;
        std::vector<WaterVertex> wv;   // Wasseroberfläche (gemaltes Wasser wie zuvor)
        std::vector<u32> idx, widx;
        glm::vec3 mn{ 0.f }, mx{ 0.f };
        std::shared_ptr<Volume> vol;
        std::vector<u32> top;
    };
    struct EditRec { f64 lat, lon; i32 y; u8 b; };

    static u64 key(i32 L, i32 cx, i32 cz) {
        return ((u64)L << 58) ^ ((u64)(u32)(cx + (1 << 27)) << 29) ^ (u64)(u32)(cz + (1 << 27));
    }
    static u64 bkey(i32 x, i32 y, i32 z) {
        return ((u64)(u32)(x + (1 << 23)) << 40) ^ ((u64)(u32)(z + (1 << 23)) << 16) ^ (u64)(u32)(y + 32768);
    }
    static i32 fdiv(i32 a, i32 b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

    void worker();
    Built build(const Job& job) const;
    void computeDesired(const glm::vec3& focus);
    void refine(i32 L, i32 cx, i32 cz, const glm::vec3& f, f32 hMin, f32 hMax, std::vector<u64>& out);
    void rebuildDrawList();
    void upload(Built& b);
    void destroyMesh(Mesh& m);
    void markDirty(i32 bx, i32 bz);
    void loadEdits();
    std::vector<EditPt> editsAround(i32 cx, i32 cz) const;

    WorldData* m_world = nullptr;
    WorldOrigin m_origin;
    f32 m_lod0 = 128.f, m_maxDist = 20000.f;
    static constexpr i32 kAditCell = 96;
    struct Adit { bool has = false; f32 ex = 0.f, ez = 0.f, ux = 0.f, uz = 1.f, len = 0.f; i32 floorY = 0; };
    [[nodiscard]] Adit aditOf(i32 cx, i32 cz) const;
    [[nodiscard]] bool caveAirRaw(i32 x, i32 y, i32 z, i32 top) const;
public:
    static constexpr i32 kCavernCell = 200, kCavernCellSmall = 110;
    struct Cavern { bool has = false; f32 x = 0.f, z = 0.f, R = 0.f, H = 0.f, ea = 0.f; i32 floorY = 0; };
    // Halle einer Zelle (layer 0: große Hallen je 200 m, 1: kleine tiefe Höhlen je 110 m)
    [[nodiscard]] Cavern cavernOf(i32 cx, i32 cz, int layer = 0) const;
    // 0 Fels, 1 Luft der Halle, 2 Luft des Eingangstunnels, 3 Lava
    [[nodiscard]] int cavernAt(i32 x, i32 y, i32 z, i32 top) const;
    [[nodiscard]] int cavernAtL(i32 x, i32 y, i32 z, i32 top, int layer) const;
private:
    f32 m_alt = 0.f;
    std::atomic<f32> m_viewReady{ 0.f };
    std::vector<glm::vec3> m_layerCol;   // Höhe des Blickpunkts über dem Boden (Fliegen)

    std::unordered_map<u64, Chunk> m_chunks;
    std::unordered_map<u64, std::shared_ptr<Volume>> m_vol;   // 1-m-Stücke (Kollision, Abbauen)
    std::vector<u64> m_desired;
    std::unordered_set<u64> m_refined, m_refinedNext;   // zuletzt verfeinerte Stücke (Hysterese: kein Hin- und Herspringen)
    std::vector<u64> m_drawList;
    glm::vec2 m_lastFocus{ 1e30f };
    f32 m_lastFocusY = 1e30f;
    f64 m_lastDesiredT = 0.0;   // Höhen neu fertiger grober Stücke fließen in die Detailwahl ein
    bool m_forceDesired = true;
    f64 m_clock = 0.0;
    u64 m_tris = 0;

    // Änderungen der Spieler
    std::vector<EditRec> m_editList;                       // alle (gespeichert)
    std::unordered_map<u64, size_t> m_editIndex;           // Block → Eintrag in m_editList (nur hier geladene)
    std::unordered_map<u64, std::unordered_map<u64, u8>> m_edits;   // 1-m-Chunk → Block → Art
    mutable bool m_editsDirty = false;

    // Hintergrund-Threads
    std::vector<std::thread> m_threads;
    std::mutex m_jobMutex, m_resMutex;
    std::condition_variable m_jobCv;
    std::deque<Job> m_jobs;
    std::vector<Built> m_results;
    std::atomic<bool> m_stop{ false };
    const class CoastMask* m_coast = nullptr;
    const class RiverNet* m_rivers = nullptr;
    std::atomic<i32> m_pendingJobs{ 0 };
};

} // namespace wg
