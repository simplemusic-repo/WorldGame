#pragma once
#include "core/Types.h"
#include "character/BlockFigure.h"

#include <bgfx/bgfx.h>
#include <glm/glm.hpp>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// ─────────────────────────────────────────────────────────────
//  Monsters.h  –  Wesen der Höhlen
//
//  Goblins (assets/skins/goblin_skins.jpg, Mann und Frau): klein,
//  große 3D-Ohren, leuchtende Augen. Sie lauern in Höhlen, springen
//  einen plötzlich an, erschrecken – und rennen sofort ins Dunkle.
//
//  Wächter (assets/skins/monster_skins.jpg, türkis und magenta):
//  stehen an den Stolleneingängen in den Bergen. Vorerst lieb: sie
//  schauen einem nach und winken.
// ─────────────────────────────────────────────────────────────

namespace wg {

class VoxelWorld;

class Monsters {
public:
    bool init(const std::string& goblinSkin, const std::string& monsterSkin);
    void release();
    void clear() { m_list.clear(); m_cells.clear(); }

    // skyF: Himmelslicht an der Figur (0 = tief in der Höhle) – dort lauern Goblins
    void update(f32 dt, const glm::vec3& player, f32 skyF, const VoxelWorld& vox, f64 originKey);
    [[nodiscard]] glm::vec2 collide(const glm::vec3& p, f32 r) const;
    void draw(bgfx::ViewId view, bgfx::ProgramHandle prog, const glm::vec3& cam, f32 maxDist);
    void drawDepth(bgfx::ViewId view, bgfx::ProgramHandle prog, const glm::vec3& center, f32 radius);
    // vorerst zum Ansehen: ein Wächterpaar und ein lauernder Goblin rund um den Startpunkt
    void spawnShowcase(const glm::vec3& player, f32 heading, const VoxelWorld& vox);
    [[nodiscard]] size_t count() const { return m_list.size(); }

private:
    enum Kind : int { Goblin, Guardian };
    enum State : int { Lurk, Approach, Scare, Flee, Stand };
    struct Mon {
        int kind = Goblin, model = 0, state = Lurk;
        glm::vec3 pos{ 0.f }; f32 yaw = 0.f, faceYaw = 0.f;
        f32 phase = 0.f, amp = 0.f, t = 0.f, run = 0.f, air = 0.f, vy = 0.f;
        f32 timer = 0.f, seed = 0.f;
        glm::vec3 flee{ 0.f };
        glm::vec3 target{ 0.f };     // Eingangs-Goblin: bis hierher heraus (vor den Eingang)
        bool doorway = false;        // kommt aus einem Höhleneingang und läuft wieder hinein
        i64 cell = 0;
        bool grounded = true;
    };
    bool moveTo(Mon& m, const glm::vec3& dir, f32 speed, f32 dt, const VoxelWorld& vox);
    void physics(Mon& m, f32 dt, const VoxelWorld& vox);
    void drawAll(bgfx::ViewId view, bgfx::ProgramHandle prog, const glm::vec3& c, f32 maxDist, bool depth);

    BlockFigure m_model[4];   // 0 Goblin, 1 Goblinfrau, 2 Wächter türkis, 3 Wächterin magenta
    std::vector<Mon> m_list;
    std::unordered_set<i64> m_cells;
    f64 m_originKey = 0.0;
    f32 m_goblinCool = 12.f;   // bis der nächste Goblin lauert
    f32 m_doorCheck = 0.f;
    std::unordered_map<i64, f32> m_doorUsed;   // Eingang → Zeit bis wieder ein Goblin herauskommt
    u32 m_rng = 0x6B1D5u;
};

} // namespace wg
