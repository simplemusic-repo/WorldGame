#pragma once
#include "core/Types.h"
#include "terrain/TerrainTile.h"

#include <bgfx/bgfx.h>
#include <glm/glm.hpp>
#include <unordered_map>
#include <vector>

// ─────────────────────────────────────────────────────────────
//  Rocks.h  –  verstreute Steine und Felsbrocken um die Figur
//
//  Wüste: vereinzelt kleine Steine, selten große Brocken (Sandstein).
//  Steppe: halb so viele. Wiesen/Wälder: ab und zu ein grauer Stein.
//  Lage und Form ergeben sich nur aus dem Ort (0 Byte Speicher).
//  In der Ferne schrumpfen die Steine stufenlos (vs_rock.sc).
// ─────────────────────────────────────────────────────────────

namespace wg {

class WorldData;

struct RockVertex {
    f32 x, y, z;
    f32 nx, ny, nz;
    u32 abgr;
    f32 cx, cy, cz;      // Mittelpunkt des Steins (zum Ausblenden)

    static bgfx::VertexLayout layout;
    static void initLayout();
};

class RockField {
public:
    static constexpr f32 kChunk  = 24.f;   // m
    static constexpr i32 kRadius = 6;      // ±156 m

    ~RockField();
    void release();

    void update(const glm::vec3& focus, WorldData& world, const WorldOrigin& origin);

    // Oberkante eines Steins an (x,z); pad vergrößert die Grundfläche (Körperbreite).
    // normal (optional) = Flächennormale dort → zu steil zum Draufstehen?
    bool surfaceAt(f32 x, f32 z, f32 pad, f32& top, glm::vec3* normal = nullptr) const;

    // genaue Form wie das Mesh: Kugel geschnitten von ebenen Facetten
    // (Normale + Abstand in Einheitskoordinaten), gedreht um die Hochachse
    static constexpr int kMaxCuts = 15;
    struct Collider {
        glm::vec3 c, r; f32 cs = 1.f, sn = 0.f;
        glm::vec4 cut[kMaxCuts]; int cuts = 0;
        // Oberkante an Weltpunkt (x,z); false = nicht über dem Stein
        bool top(f32 x, f32 z, f32& y, glm::vec3& n) const;
    };
    // cull = nur, was im Kamerabild liegt (für den Schatten aus)
    void draw(bgfx::ViewId view, bgfx::ProgramHandle program, bool cull = true) const;

    // Ausblenden: Beginn/Ende (m)
    static constexpr f32 fadeStart() { return kRadius * kChunk - 50.f; }
    static constexpr f32 fadeEnd()   { return kRadius * kChunk - 10.f; }

private:
    struct Chunk {
        bgfx::VertexBufferHandle vb = BGFX_INVALID_HANDLE;
        bgfx::IndexBufferHandle  ib = BGFX_INVALID_HANDLE;
        std::vector<Collider> colliders;
        glm::vec3 mn{ 0.f }, mx{ 0.f };   // Umriss (Weglassen außerhalb des Bildes)
    };
    static i64 key(i32 cx, i32 cz) { return ((i64)cx << 32) ^ (u32)cz; }
    Chunk build(i32 cx, i32 cz, WorldData& world, const WorldOrigin& origin) const;
    void destroy(Chunk& c);

    std::unordered_map<i64, Chunk> m_chunks;
};

} // namespace wg
