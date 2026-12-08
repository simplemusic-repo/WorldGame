// Vorschau-Szene: echtes Gelände (inkl. feiner Unebenheiten) + Gnom
// Ausgabe je Dreieck: 3 × (x y z nx ny nz) r g b material(0=Figur,1=Boden)
#include "character/Character.h"
#include "terrain/DetailPatch.h"
#include "terrain/TerrainTile.h"
#include "world/WorldData.h"
#include <cmath>
#include <cstdio>
#include <vector>
using namespace wg;

int main(int argc, char** argv) {
    if (argc < 4) { std::fprintf(stderr, "dump_scene welt.bin lat lon\n"); return 1; }
    WorldData world;
    if (!world.load(argv[1])) return 1;
    WorldOrigin o;
    o.set(std::atof(argv[2]), std::atof(argv[3]));

    // Boden: 5-m-Raster wie DetailPatch (ohne Randüberblendung, Figur steht mittig)
    const f32 S = DetailPatch::kSpacing;
    const int nx = 160, z0 = -6, nz = 160;  // x: ±400 m, z: -30 … +770 m (Blick nach Süden)
    auto H = [&](f32 x, f32 z, glm::vec3* col) {
        f64 lat, lon; o.toLatLon({ x, 0, z }, lat, lon);
        bool water = false;
        const f32 h = detailedHeight(world, o, x, z, 1.f, &water);
        if (col) {
            *col = water ? glm::vec3(41, 128, 199) : groundTint(x, z, terrainColorAt(world, lat, lon));
        }
        return h;
    };
    auto N = [&](f32 x, f32 z) {
        const f32 e = 1.0f;
        return glm::normalize(glm::vec3(-(H(x + e, z, nullptr) - H(x - e, z, nullptr)) / (2 * e), 1.f,
                                        -(H(x, z + e, nullptr) - H(x, z - e, nullptr)) / (2 * e)));
    };
    auto emitV = [&](f32 x, f32 z) {
        glm::vec3 n = N(x, z);
        std::printf("%f %f %f %f %f %f ", x, H(x, z, nullptr), z, n.x, n.y, n.z);
    };
    for (int i = z0; i < z0 + nz; ++i)
        for (int j = -nx / 2; j < nx / 2; ++j) {
            const f32 xa = j * S, za = i * S, xb = xa + S, zb = za + S;
            glm::vec3 c; H(xa + S / 2, za + S / 2, &c);
            emitV(xa, za); emitV(xa, zb); emitV(xb, za);
            std::printf("%d %d %d 1\n", (int)c.r, (int)c.g, (int)c.b);
            emitV(xb, za); emitV(xa, zb); emitV(xb, zb);
            std::printf("%d %d %d 1\n", (int)c.r, (int)c.g, (int)c.b);
        }

    // Gnom am Ursprung, Blick nach Süden (+z)
    const f32 gy = H(0, 0, nullptr);
    gnome::Meshes sets[] = { gnome::bodyMeshes(), gnome::hairMeshes({ 0.88f, 0.42f, 0.22f }),
                             gnome::robeMeshes({ 0.20f, 0.56f, 0.60f }, { 0.96f, 0.90f, 0.74f }),
                             gnome::bootsMeshes({ 0.45f, 0.29f, 0.18f }) };
    for (auto& set : sets)
        for (auto& md : set)
            for (size_t i = 0; i + 2 < md.idx.size(); i += 3) {
                for (int k = 0; k < 3; ++k) {
                    const CharVertex& v = md.verts[md.idx[i + k]];
                    std::printf("%f %f %f %f %f %f ", v.x, v.y + gy, v.z, v.nx, v.ny, v.nz);
                }
                const u32 c = md.verts[md.idx[i]].abgr;
                std::printf("%u %u %u 0\n", c & 255, (c >> 8) & 255, (c >> 16) & 255);
            }
    std::fprintf(stderr, "Boden unter der Figur: %.1f m (Welt-y)\n", gy);
}
