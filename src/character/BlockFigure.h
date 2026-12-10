#pragma once
#include "core/Types.h"
#include "character/Look.h"

#include <bgfx/bgfx.h>
#include <glm/glm.hpp>
#include <string>

// ─────────────────────────────────────────────────────────────
//  BlockFigure.h  –  Spielfigur aus Blöcken (wie in Minecraft)
//
//  Kopf, Rumpf, zwei Arme, zwei Beine – jeder Teil ein Quader,
//  bemalt mit dem Haut-Tileset des Spielers (assets/skins/
//  gnome_skins.jpg: links Gnom, rechts Gnomin, als ausgeklappte
//  Würfel). Die Teile drehen sich um Hüfte, Schulter und Hals:
//  Stehen (atmen), Gehen, Rennen, Springen, Schwimmen, Abbauen.
// ─────────────────────────────────────────────────────────────

namespace wg {

struct FigVertex {
    f32 x, y, z;
    f32 nx, ny, nz;
    f32 u, v;
    static bgfx::VertexLayout layout;
    static void initLayout();
};

class BlockFigure {
public:
    ~BlockFigure();
    void release();
    // skinFile = Haut-Tileset (Theme), look.skin: 0 = Gnom (linke Hälfte), 1 = Gnomin (rechte Hälfte);
    // Frisur, Haar- und Bartfarbe, Bart aus look. reloadTexture: Tileset neu von der Platte lesen
    bool load(const std::string& skinFile, const Look& look, bool reloadTexture = false);
    bool load(const std::string& skinFile, int skin, bool reloadTexture = false) { return load(skinFile, Look::defaults(skin), reloadTexture); }
    [[nodiscard]] bool valid() const { return bgfx::isValid(m_tex) && bgfx::isValid(m_vb[0]); }
    // Wesen mit eigenem Tileset in der Anordnung der Spielfiguren (links Mann, rechts Frau), ohne Frisur und Kleidung:
    // ears 0 keine, 1 große spitze Ohren waagerecht (Goblin), 2 runde Ohren (Monster); glowEyes: gelbe Augen leuchten
    bool loadCreature(const std::string& skinFile, bool female, int ears, bool glowEyes, f32 scale);
    // Bewegung von außen setzen (mehrere Wesen teilen sich ein Modell)
    void setAnim(f32 phase, f32 amp, f32 time, f32 run, f32 air) { m_phase = phase; m_amp = amp; m_time = time; m_run = run; m_air = air; m_swim = 0.f; m_swingT = 10.f; }

    // fwd/side: Geschwindigkeit (m/s) relativ zur Körperrichtung
    void update(f32 dt, f32 fwd, f32 side, f32 runSpeed, bool airborne, bool swimming);
    void swing() { m_swingT = 0.f; }
    void setRolling(bool on) { m_rollOn = on; }
    void setTorch(bool on) { m_torchOn = on; }   // Fackel in der linken Hand (Arm angewinkelt vorn)
    [[nodiscard]] f32 torchAmount() const { return m_torch; }
    [[nodiscard]] glm::vec3 handPoint(const glm::mat4& world) const;   // Welt: linke Hand (Faust)   // Kiste öffnen: mit beiden Händen vorn kreisen (wie einen Schneeball rollen)
    void resetPose() { m_phase = m_amp = m_run = m_air = m_swim = 0.f; m_swingT = 10.f; }   // stehend, ohne Nachschwingen   // Arm schwingen (Abbauen / Setzen)

    void draw(bgfx::ViewId view, bgfx::ProgramHandle prog, const glm::mat4& world) const;
    void drawDepth(bgfx::ViewId view, bgfx::ProgramHandle prog, const glm::mat4& world) const;

    static constexpr f32 kHeight = 1.30f;   // Größe der Figur (m)

private:
    enum Part { Head, Body, ArmR, ArmL, LegR, LegL, Count };
    u32 m_quads[Count] = { 6, 6, 6, 6, 6, 6 };   // Flächen je Teil (Kopf: mit Frisur und Bart)
    void submit(bgfx::ViewId view, bgfx::ProgramHandle prog, const glm::mat4& world, u64 state) const;
    [[nodiscard]] glm::mat4 partMatrix(int p) const;

    bgfx::VertexBufferHandle m_vb[Count] = { BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE,
                                             BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE };
    bgfx::IndexBufferHandle  m_ib = BGFX_INVALID_HANDLE;
    bgfx::TextureHandle      m_tex = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle      m_sampler = BGFX_INVALID_HANDLE;
    Look m_look{ -1 };
    glm::vec3 m_scale{ 1.f };   // Zwerge größer und breiter
    bool m_loaded = false;

    // Animation
    f32 m_phase = 0.f, m_amp = 0.f, m_time = 0.f, m_run = 0.f;
    f32 m_air = 0.f, m_swim = 0.f;
    f32 m_swingT = 10.f;
    f32 m_roll = 0.f; bool m_rollOn = false;
    f32 m_torch = 0.f; bool m_torchOn = false;
};

} // namespace wg
