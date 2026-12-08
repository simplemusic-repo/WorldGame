#pragma once
#include "core/Types.h"

#include <bgfx/bgfx.h>
#include <glm/glm.hpp>
#include <vector>

// ─────────────────────────────────────────────────────────────
//  MeshBuilder.h  –  einfache, runde Grundformen für Figuren
//  (Ellipsoide, Kegelstümpfe) – weiche Formen passen zum BotW-Look
// ─────────────────────────────────────────────────────────────

namespace wg {

struct CharVertex {
    f32 x, y, z;
    f32 nx, ny, nz;
    u32 abgr;

    static bgfx::VertexLayout layout;
    static void initLayout();
};

struct MeshData {
    std::vector<CharVertex> verts;
    std::vector<u16>        idx;
    [[nodiscard]] bool empty() const { return idx.empty(); }
};

u32 packColor(const glm::vec3& rgb01, f32 alpha = 1.f);

// Einheitskugel, transformiert mit m (Skalierung = Radien)
void addEllipsoid(MeshData& md, const glm::mat4& m, const glm::vec3& color,
                  int rings = 12, int segs = 18);

// Kegelstumpf entlang +y von 0 bis h, Radius r0 unten, r1 oben
void addFrustum(MeshData& md, const glm::mat4& m, f32 r0, f32 r1, f32 h,
                const glm::vec3& color, int segs = 18,
                bool capBottom = true, bool capTop = true);

// Flache Scheibe in der xz-Ebene (z. B. Schatten unter der Figur)
void addDisc(MeshData& md, const glm::mat4& m, const glm::vec3& color, f32 alpha, int segs = 24);

} // namespace wg
