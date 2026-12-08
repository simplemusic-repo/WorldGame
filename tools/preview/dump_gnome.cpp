// Gibt die Gnom-Geometrie als Text aus (für Vorschaubilder ohne Grafikkarte):
// je Dreieck eine Zeile: 3 × (x y z nx ny nz) r g b
#include "character/Character.h"
#include <cstdio>
using namespace wg;
int main(int argc, char**) {
    const glm::vec3 robes[][2] = { { { 0.20f, 0.56f, 0.60f }, { 0.96f, 0.90f, 0.74f } } };
    const bool male = argc > 1;
    gnome::Meshes sets[] = { gnome::bodyMeshes(),
                             male ? gnome::maleHairMeshes({ 0.18f, 0.62f, 0.66f }) : gnome::hairMeshes({ 0.88f, 0.42f, 0.22f }),
                             male ? gnome::robeMeshes({ 0.52f, 0.34f, 0.20f }, { 0.95f, 0.82f, 0.55f }) : gnome::robeMeshes(robes[0][0], robes[0][1]),
                             gnome::bootsMeshes({ 0.45f, 0.29f, 0.18f }) };
    for (auto& set : sets)
        for (auto& md : set)
            for (size_t i = 0; i + 2 < md.idx.size(); i += 3) {
                const CharVertex* v[3] = { &md.verts[md.idx[i]], &md.verts[md.idx[i + 1]], &md.verts[md.idx[i + 2]] };
                for (auto* p : v) std::printf("%f %f %f %f %f %f ", p->x, p->y, p->z, p->nx, p->ny, p->nz);
                const u32 c = v[0]->abgr;
                std::printf("%u %u %u\n", c & 255, (c >> 8) & 255, (c >> 16) & 255);
            }
}
