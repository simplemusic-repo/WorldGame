#pragma once
#include "core/Types.h"

#include <bgfx/bgfx.h>
#include <glm/glm.hpp>
#include <string>
#include <unordered_set>
#include <vector>

// ─────────────────────────────────────────────────────────────
//  Animals.h  –  Tiere aus Blöcken: Schaf, Pferd, Katze, Hund
//
//  Bemalt mit assets/skins/animal_skins.jpg (vier Viertel: Schaf,
//  Pferd, Katze, Hund; je Kopf als Kreuz, Rumpf von der Seite,
//  Bein, Schwanz). Größen wie echte Tiere neben der 1,30-m-Figur.
//
//  Verteilung (fest je Weltzelle, beim Wiederkommen gleich):
//   - Schafe und Pferde in Grüppchen auf offenen Wiesen (selten)
//   - Katzen und Hunde einzeln überall an Land: geradeaus laufend
//     etwa einmal pro Minute eins
//  Verhalten: grasen, stehen, umherlaufen (Herde bleibt beisammen),
//  Hunde kommen neugierig näher und wedeln, Katzen weichen aus.
// ─────────────────────────────────────────────────────────────

namespace wg {

class VoxelWorld;

class Animals {
public:
    enum Species : int { Sheep, Horse, Cat, Dog, SpeciesCount };
    enum Part : int { PBody, PHead, PNeck, PLegFL, PLegFR, PLegBL, PLegBR, PTail, PartCount };

    ~Animals();
    bool init(const std::string& skinFile);   // Tileset laden, Modelle bauen
    void release();
    void clear() { m_list.clear(); m_cells.clear(); }

    // originKey: wechselt der Ursprung der Welt (Teleport), fängt alles neu an
    void update(f32 dt, const glm::vec3& player, const VoxelWorld& vox, f64 originKey);
    // Figur (Radius r) gegen die Tiere: Verschiebung, die die Figur aus den Tieren herausschiebt;
    // berührte Tiere machen 1–2 Schritte zur Seite
    glm::vec2 collide(const glm::vec3& p, f32 r);
    void draw(bgfx::ViewId view, bgfx::ProgramHandle prog, const glm::vec3& cam, f32 maxDist) const;
    void drawDepth(bgfx::ViewId view, bgfx::ProgramHandle prog, const glm::vec3& center, f32 radius) const;
    [[nodiscard]] size_t count() const { return m_list.size(); }
    // Test: je Art ein paar Tiere vor die Figur setzen (heading: Blickrichtung der Figur)
    void spawnTest(const glm::vec3& player, f32 heading, const VoxelWorld& vox, int only = -1);
    // vorerst zum Ansehen: eine Schaf- und eine Pferdeherde, ein Hund und eine Katze rund um den Startpunkt
    void spawnShowcase(const glm::vec3& player, const VoxelWorld& vox);

private:
    struct Mesh { bgfx::VertexBufferHandle vb = BGFX_INVALID_HANDLE; u32 quads = 0; glm::vec3 pivot{ 0.f }; f32 pitch = 0.f; };
    struct Model { Mesh part[PartCount]; f32 walk = 1.f, run = 2.f, stride = 0.5f, legAmp = 0.5f; };
    enum State : int { Idle, Graze, Walk, Run };
    struct Animal {
        int sp = Sheep;
        glm::vec3 pos{ 0.f };
        f32 yaw = 0.f, speed = 0.f, phase = 0.f, amp = 0.f, t = 0.f;
        int state = Idle;
        f32 timer = 0.f, seed = 0.f;
        glm::vec3 target{ 0.f };
        glm::vec3 home{ 0.f };       // Mitte der Herde bzw. Revier
        f32 range = 10.f;            // so weit läuft es von home weg
        f32 headDown = 0.f, headYaw = 0.f, wag = 0.f;
        i64 cell = 0;
        int herd = -1;
        int coat = -1;         // Pferd: 0 Brauner, 1 Rappe, 2 Schecke (−1 = nach seed)
        f32 sidestepT = 0.f;   // gerade ausgewichen (nicht sofort wieder)
    };

    void spawnCell(i64 key, int kind, i32 cx, i32 cz, const VoxelWorld& vox);
    void think(Animal& a, const glm::vec3& player, const VoxelWorld& vox);
    [[nodiscard]] glm::mat4 partMatrix(const Animal& a, int p) const;
    void submit(bgfx::ViewId view, bgfx::ProgramHandle prog, const Animal& a, u64 state) const;

    Model m_model[SpeciesCount];
    bgfx::IndexBufferHandle m_ib = BGFX_INVALID_HANDLE;
    bgfx::TextureHandle m_tex = BGFX_INVALID_HANDLE;
    bgfx::TextureHandle m_horseTex[2] = { BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE };   // Rappe, Schecke (m_tex: Brauner)
    bgfx::UniformHandle m_sampler = BGFX_INVALID_HANDLE;
    std::vector<Animal> m_list;
    std::unordered_set<i64> m_cells;   // Zellen, deren Tiere gerade leben (Art im obersten Bit)
    f64 m_origin = 0.0;
    f32 m_scanT = 0.f;
    u32 m_rng = 12345u;
};

} // namespace wg
