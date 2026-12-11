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
    static constexpr int kMaxLights = 12;

    ~Chests();
    bool init(const std::string& atlasFile);
    void release();
    void clear() { m_pending.clear(); m_chests.clear(); m_torches.clear(); m_fires.clear(); m_glows.clear(); m_crystals.clear(); m_cells.clear(); }

    // Zellen um die Figur erzeugen bzw. vergessen; originKey: wechselt der Ursprung, fängt alles neu an
    void update(f32 dt, const glm::vec3& player, const VoxelWorld& vox, const WorldOrigin& origin, f64 originKey);
    // Figur (Radius r) gegen die Kisten: Verschiebung aus den Kisten heraus
    [[nodiscard]] glm::vec2 collide(const glm::vec3& p, f32 r) const;
    void draw(bgfx::ViewId view, bgfx::ProgramHandle prog, const glm::vec3& cam, f32 maxDist) const;
    void drawDepth(bgfx::ViewId view, bgfx::ProgramHandle prog, const glm::vec3& center, f32 radius) const;
    // Feuer als Partikel (nach allem Festen zeichnen); ambient: Tageslicht 0…1 für die Farbe des Rauchs
    void drawParticles(bgfx::ViewId view, const glm::vec3& cam, const glm::vec3& camFwd, f32 ambient) const;
    // Lichter für die Shader: bis kMaxLights nahe Fackeln und Feuer (xyz, Stärke mit Flackern)
    int lights(const glm::vec3& cam, glm::vec4* out, glm::vec4* col) const;
    // Fackel in der Hand (Flammenpunkt, Blickrichtung), Glühwürmchen, Luftzug zum Ausgang
    void setHandTorch(bool on, const glm::vec3& flame, f32 yaw, bool showMesh = true) { m_handOn = on; m_handPos = flame; m_handYaw = yaw; m_handMesh = showMesh; }
    void setWisp(bool on, const glm::vec3& pos) { m_wispOn = on; m_wispPos = pos; }
    void setDraft(bool on, const glm::vec3& dir, const glm::vec3& around) { m_draftOn = on; m_draft = dir; m_draftAt = around; }   // col: Farbe je Licht

    // Kiste unter dem Mauszeiger (in Reichweite der Figur), −1: keine
    [[nodiscard]] int pick(f32 mx, f32 my, const glm::mat4& viewProj, f32 sw, f32 sh, const glm::vec3& player) const;
    [[nodiscard]] bool inReach(int idx, const glm::vec3& player) const;
    [[nodiscard]] glm::vec3 chestPos(int idx) const { return idx >= 0 && idx < (int)m_chests.size() ? m_chests[(size_t)idx].pos : glm::vec3(0.f); }
    // öffnen (Deckel klappt auf, Beute liegt drin, bis man sie nimmt)
    void open(int idx);
    [[nodiscard]] bool isOpened(int idx) const { return idx >= 0 && idx < (int)m_chests.size() && m_chests[(size_t)idx].opened; }
    [[nodiscard]] const std::vector<u8>& items(int idx) const { static const std::vector<u8> none; return idx >= 0 && idx < (int)m_chests.size() ? m_chests[(size_t)idx].items : none; }
    u8 take(int idx, int k);   // ein Stück herausnehmen (0: nichts)
    void setViewing(int idx) { m_viewing = idx; }
    void dissolve(int idx);   // leere Kiste: löst sich in Pixel auf und ist weg   // diese Kiste steht offen (Beutefenster), alle anderen klappen zu
    [[nodiscard]] int materialOf(int idx) const { return idx >= 0 && idx < (int)m_chests.size() ? m_chests[(size_t)idx].mat : 0; }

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
        std::vector<u8> items;                // Inhalt, solange er nicht herausgenommen ist
        f32 gone = -1.f;                      // ≥ 0: löst sich gerade auf (Sekunden)
        i64 cell = 0;
    };
    struct Torch { glm::vec3 pos{ 0.f }; glm::vec3 dir{ 0.f }; f32 seed = 0.f; i64 cell = 0; f32 acc = 0.f, acc2 = 0.f; };   // dir: weg von der Wand (0: frei stehend)
    struct Fire  { glm::vec3 pos{ 0.f }; f32 seed = 0.f; i64 cell = 0; f32 acc = 0.f, acc2 = 0.f, acc3 = 0.f; };
    struct Particle { glm::vec3 p{ 0.f }, v{ 0.f }; f32 age = 0.f, life = 1.f, size = 0.1f, seed = 0.f; int kind = 0; glm::vec3 col{ 1.f }; };   // 0 Flamme, 1 Rauch, 2 Funke, 3 Pixel
    void updateParticles(f32 dt, const glm::vec3& cam);

    void genCell(i32 cx, i32 cz, const VoxelWorld& vox, const WorldOrigin& origin);
    // Kiste in den Gängen: erst gesetzt, wenn die Blöcke geladen sind und die Stelle erreichbar ist
    struct PendingChest { i64 cell = 0; std::vector<glm::ivec3> cands; int mat = 0; u32 seed = 0; };
    std::vector<PendingChest> m_pending;
    int placeTunnelChest(const PendingChest& pc, const VoxelWorld& vox, const WorldOrigin& origin);   // 1 gesetzt, 0 nirgends erreichbar, -1 noch nicht geladen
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
    struct Glow { glm::vec3 pos{ 0.f }; f32 seed = 0.f; i64 cell = 0; f32 acc = 0.f; };   // glühende Lava (Licht, Funken)
    std::vector<Glow> m_glows;
    struct CrystalProp { glm::vec3 pos{ 0.f }; f32 yaw = 0.f; int color = 0, variant = 0; bool hang = false; f32 seed = 0.f; i64 cell = 0; };   // leuchtende Kristalle
    std::vector<CrystalProp> m_crystals;
    static constexpr int kCrystalColors = 5, kCrystalVariants = 4;
    Mesh m_crystal[kCrystalColors][kCrystalVariants];
    void addCrystals(const glm::vec3& at, bool hang, u32& r, i64 cell);
    std::vector<Particle> m_parts;
    bool m_handOn = false, m_handMesh = true; glm::vec3 m_handPos{ 0.f }; f32 m_handYaw = 0.f, m_handAcc = 0.f, m_handAcc2 = 0.f;
    bool m_wispOn = false; glm::vec3 m_wispPos{ 0.f }; f32 m_wispAcc = 0.f;
    bool m_draftOn = false; glm::vec3 m_draft{ 0.f }, m_draftAt{ 0.f }; f32 m_draftAcc = 0.f;
    u32 m_prng = 0x2F6E2B1u;
    bgfx::ProgramHandle m_pProg = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle m_pSampler = BGFX_INVALID_HANDLE;
    bgfx::TextureHandle m_dotAdd = BGFX_INVALID_HANDLE, m_dotAlpha = BGFX_INVALID_HANDLE, m_square = BGFX_INVALID_HANDLE;
    std::unordered_set<i64> m_cells;
    std::unordered_map<std::string, std::vector<u8>> m_opened;   // geöffnete Kisten und was noch drin ist
    f64 m_originKey = 0.0;
    f32 m_time = 0.f;
    int m_viewing = -1;
};

} // namespace wg
