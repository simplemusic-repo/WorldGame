#pragma once
#include "core/Types.h"

#include <bgfx/bgfx.h>
#include <glm/glm.hpp>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// ─────────────────────────────────────────────────────────────
//  Chests.h  –  Kisten, Fackeln und Lagerfeuer in der Welt
//
//  Kisten aus den eigenen Kisten-Tilesets (assets/skins/chests.png,
//  tools/textures_make_chests.py): 8 Materialien (Holz, Eisen, Stein,
//  Gold, Silber, Kupfer, Kristall, Strandgut), je als Einzelkiste
//  (ein Block) und als Doppelkiste (zwei Blöcke). Gewölbter Deckel,
//  der sich beim Öffnen (F) nach hinten aufklappt.
//
//  Verteilung (fest je Zelle, überall auf der Welt): ab und zu eine
//  Kiste in einer Mulde, öfter in Höhlen – dort am Ende eines Gangs,
//  manchmal mit Lagerfeuer daneben. Fackeln an den Höhlenwänden.
//  Fackeln und Feuer leuchten in Echtzeit (bis 8 nahe Lichter).
//
//  Beute: Einzelkiste 1–2, Doppelkiste 2–4 Kleidungsstücke, nie zwei
//  Teile desselben Sets in einer Kiste. Seltenheit nach Material.
// ─────────────────────────────────────────────────────────────

namespace wg {

class VoxelWorld;
struct WorldOrigin;

class Chests {
public:
    static constexpr int kMaterials = 8;
    enum Material : int { Wood, Iron, Stone, Gold, Silver, Copper, Crystal, Beach };   // Zeilen im Tileset
    // Seltenheit (Rang 1 … 8): Holz, Strandgut, Eisen, Stein, Kupfer, Silber, Gold, Kristall
    static constexpr int kMaxLights = 8;

    ~Chests();
    bool init(const std::string& atlasFile);
    void release();
    void clear() { m_chests.clear(); m_torches.clear(); m_fires.clear(); m_cells.clear(); }

    // Zellen um die Figur erzeugen bzw. vergessen; originKey: wechselt der Ursprung, fängt alles neu an
    void update(f32 dt, const glm::vec3& player, const VoxelWorld& vox, const WorldOrigin& origin, f64 originKey);
    // Figur (Radius r) gegen die Kisten: Verschiebung aus den Kisten heraus
    [[nodiscard]] glm::vec2 collide(const glm::vec3& p, f32 r) const;
    void draw(bgfx::ViewId view, bgfx::ProgramHandle prog, const glm::vec3& cam, f32 maxDist) const;
    void drawDepth(bgfx::ViewId view, bgfx::ProgramHandle prog, const glm::vec3& center, f32 radius) const;
    // Lichter für die Shader: bis kMaxLights nahe Fackeln und Feuer (xyz, Stärke mit Flackern)
    int lights(const glm::vec3& cam, glm::vec4* out) const;

    // Kiste in Reichweite (−1: keine) und öffnen: liefert die Beute (Gegenstands-Nummern)
    [[nodiscard]] int nearby(const glm::vec3& p, f32 heading) const;
    std::vector<u8> open(int idx);
    [[nodiscard]] bool isOpened(int idx) const { return idx >= 0 && idx < (int)m_chests.size() && m_chests[(size_t)idx].opened; }

    // vorerst zum Ansehen: alle Kisten im Halbkreis vor dem Startpunkt, dazu Fackeln und ein Lagerfeuer
    void spawnShowcase(const glm::vec3& player, f32 heading, const VoxelWorld& vox, const WorldOrigin& origin);
    [[nodiscard]] size_t count() const { return m_chests.size(); }
    [[nodiscard]] size_t torchCount() const { return m_torches.size(); }
    // Test: Lage einer Fackel (Wandpunkt, Richtung vom Wand weg) bzw. einer Kiste in einer Höhle
    [[nodiscard]] bool torchAt(size_t i, glm::vec3& pos, glm::vec3& dir) const {
        if (i >= m_torches.size()) return false;
        pos = m_torches[i].pos; dir = m_torches[i].dir; return true;
    }

    // Beute einer Kiste (fest aus dem Schlüssel): Material, breit
    static std::vector<u8> rollLoot(u64 seed, int material, bool wide);

private:
    struct Chest {
        glm::vec3 pos{ 0.f }; f32 yaw = 0.f; int mat = 0; bool wide = false;
        bool opened = false; f32 lid = 0.f;   // 0 zu … 1 offen
        u64 seed = 0; std::string key;        // Schlüssel (Ort) für „schon geöffnet“
        i64 cell = 0;
    };
    struct Torch { glm::vec3 pos{ 0.f }; glm::vec3 dir{ 0.f }; f32 seed = 0.f; i64 cell = 0; };   // dir: weg von der Wand (0: frei stehend)
    struct Fire  { glm::vec3 pos{ 0.f }; f32 seed = 0.f; i64 cell = 0; };

    void genCell(i32 cx, i32 cz, const VoxelWorld& vox, const WorldOrigin& origin);
    void addChest(const glm::vec3& pos, f32 yaw, int mat, bool wide, const WorldOrigin& origin, i64 cell);
    void submitMesh(bgfx::ViewId view, bgfx::ProgramHandle prog, bgfx::VertexBufferHandle vb, u32 quads, const glm::mat4& m, u64 state) const;
    void drawAll(bgfx::ViewId view, bgfx::ProgramHandle prog, const glm::vec3& c, f32 maxDist, u64 state, bool flames) const;
    void loadOpened();
    void saveOpened() const;

    struct Mesh { bgfx::VertexBufferHandle vb = BGFX_INVALID_HANDLE; u32 quads = 0; };
    Mesh m_body[2][kMaterials], m_lid[2][kMaterials];
    Mesh m_torchWall, m_torchStand, m_fireBase, m_flame[3];
    bgfx::IndexBufferHandle  m_ib = BGFX_INVALID_HANDLE;
    bgfx::TextureHandle      m_tex = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle      m_sampler = BGFX_INVALID_HANDLE;

    std::vector<Chest> m_chests;
    std::vector<Torch> m_torches;
    std::vector<Fire>  m_fires;
    std::unordered_set<i64> m_cells;
    std::unordered_set<std::string> m_opened;
    f64 m_originKey = 0.0;
    f32 m_time = 0.f;
};

} // namespace wg
