#pragma once
#include "core/Types.h"
#include "terrain/TerrainTile.h"
#include "vegetation/Rocks.h"   // RockVertex (gleiches Ecken-Format)

#include <bgfx/bgfx.h>
#include <glm/glm.hpp>
#include <unordered_map>
#include <vector>

// ─────────────────────────────────────────────────────────────
//  Trees.h  –  Bäume und Sträucher im BotW-Stil
//
//  Laubbäume (dick/dünn, Birken), Nadelbäume (einfache gestufte
//  Kegel), Schirmbäume in der Savanne und bunte Sträucher. Kronen aus
//  weichen „Wattebäuschen“, im Wind wiegend. Welche Art wo wächst,
//  hängt von Vegetation, Breitengrad und Höhe ab; Wälder, Haine und
//  einzelne Bäume entstehen aus großflächigem Rauschen.
//
//  Zwei Stufen: nah (fein, ±240 m) und fern (schlicht, bis ~1,2 km).
//  Lage und Form ergeben sich nur aus dem Ort (0 Byte Speicher).
// ─────────────────────────────────────────────────────────────

namespace wg {

class WorldData;

// Waldboden an einem Ort (0 … 1), passend zu den Bäumen; needle = Nadelanteil
void forestStats(const WorldData& world);   // WG_FORESTSTAT: Waldanteil prüfen
f32 forestFloorAt(const WorldData& world, f64 lat, f64 lon, f32 x, f32 z, f32* needle = nullptr);
// Biom an einem Ort (für die Blockwelt): Waldbedeckung, Nadelanteil, Savanne/Tropen/Wüste, Schneegrenze (m)
struct BiomeSpot { f32 cover = 0.f, needle = 0.f, lone = 0.f, bush = 0.f; bool savanna = false, tropical = false, desert = false; f32 snowM = 3000.f; };
BiomeSpot biomeAt(const WorldData& world, f64 lat, f64 lon);
f32 forestCoverAt(f32 cover, f32 x, f32 z);     // Wald (0…1) mit Lichtungen und Hainen
f32 standNeedleAt(f32 x, f32 z, f32 needle);    // Bestand: eher Nadel- oder Laubwald

class TreeField {
public:
    static constexpr f32 kNearChunk = 96.f;    // m (Blatt-Detail nur bis ~140 m)
    static constexpr i32 kNearRadius = 4;     // ±384 m
    static constexpr f32 kFarChunk = 576.f;
    static constexpr i32 kFarRadius = 4;      // ±2,3 km
    static constexpr i32 kLeafRing = 1;       // bis ±220 m: Kronen aus einzelnen Blättern
    static constexpr f32 nearEnd() { return kNearRadius * kNearChunk - 20.f; }

    ~TreeField();
    void release();
    void update(const glm::vec3& focus, WorldData& world, const WorldOrigin& origin);
    // far = ferne Stufe; shadow = Schattenkarte (nur nah, ohne Bildausschnitt-Test)
    void draw(bgfx::ViewId view, bgfx::ProgramHandle program, bool far, bool cull = true) const;

    // Schattenkarte: nur Stücke im Umkreis um die Figur
    void drawShadow(bgfx::ViewId view, bgfx::ProgramHandle program, const glm::vec3& center, f32 radius) const;
    // Stämme sind fest: versperrt ein Stamm den Weg? (pad = Körperbreite)
    [[nodiscard]] bool blocked(f32 x, f32 z, f32 pad, glm::vec2* push = nullptr) const;

    f32 density = 1.f;   // Grafikeinstellung (0 … 1)
    void printStats() const;   // Test: Dreiecke je Stufe
    // Test: nächster Stamm (dicker als minR) zu (x,z); false wenn keiner
    bool nearestTrunk(f32 x, f32 z, f32 minR, glm::vec2& out) const;

private:
    struct Trunk { f32 x, z, r; };
    struct Chunk {
        bgfx::VertexBufferHandle vb = BGFX_INVALID_HANDLE;
        bgfx::IndexBufferHandle  ib = BGFX_INVALID_HANDLE;
        glm::vec3 mn{ 0.f }, mx{ 0.f };
        std::vector<Trunk> trunks;
        bool leafy = false;
        u32 tris = 0;   // Messung
    };
    static i64 key(i32 cx, i32 cz) { return ((i64)cx << 32) ^ (u32)cz; }
    Chunk build(i32 cx, i32 cz, bool far, bool leafy, WorldData& world, const WorldOrigin& origin) const;
    void destroy(Chunk& c);
    void updateLevel(std::unordered_map<i64, Chunk>& map, f32 chunk, i32 radius, bool far,
                     const glm::vec3& focus, WorldData& world, const WorldOrigin& origin, f64 budget);

    std::unordered_map<i64, Chunk> m_near, m_far;
};

} // namespace wg
