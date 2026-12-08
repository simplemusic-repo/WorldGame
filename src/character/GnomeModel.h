#pragma once
#include "core/Types.h"

#include <bgfx/bgfx.h>
#include <glm/glm.hpp>
#include <functional>
#include <string>

// ─────────────────────────────────────────────────────────────
//  GnomeModel.h  –  die Spielfigur als echtes 3D-Modell mit Skelett
//
//  Modell + Textur kommen aus assets/models (<id>.wgm, <id>_color.jpg),
//  erzeugt von tools/models/convert_gnome.py. Das Skelett ist einfach
//  (Becken, Oberkörper, Kopf, Beine mit Knie, Arme mit Ellbogen); alle
//  Bewegungen werden hier berechnet und gehen weich ineinander über:
//  Stehen (Atmen, Umschauen) → Gehen → Rennen → Springen.
// ─────────────────────────────────────────────────────────────

namespace wg {

class GnomeModel {
public:
    enum Bone : u8 { Pelvis, Spine, Head, ThighL, ShinL, ThighR, ShinR,
                     UpperArmL, ForeArmL, UpperArmR, ForeArmR, FootL, FootR, Hair, BoneCount };

    ~GnomeModel();
    // id = Dateiname der Figur (z. B. "gnome", "gnomin")
    bool load(const std::string& assetsDir, const std::string& id);
    void release();
    [[nodiscard]] bool valid() const { return bgfx::isValid(m_vb); }

    // Geschwindigkeit der Figur (m/s) in Blickrichtung und seitlich (+ = links),
    // runSpeed = normales Lauftempo
    void update(f32 dt, f32 fwdSpeed, f32 sideSpeed, f32 runSpeed, bool airborne, bool swimming = false);
    // world: Position + Blickrichtung der Figur; groundY: Boden für den Schatten
    void draw(bgfx::ViewId view, bgfx::ProgramHandle skinProgram, bgfx::ProgramHandle shadowProgram,
              const glm::mat4& world, f32 groundY);
    // Füße auf dem Boden (inverse Kinematik): Boden unter beiden Füßen
    // messen; Becken senkt sich, das höhere Bein winkelt sich an
    void footIK(const glm::mat4& world, const std::function<f32(f32, f32)>& groundY, f32 dt, bool airborne);

    // nur Tiefe (für die Schattenkarte)
    void drawDepth(bgfx::ViewId view, bgfx::ProgramHandle program, const glm::mat4& world);

    f32 height = 1.05f;   // Größe der Figur (m)

private:
    bgfx::VertexBufferHandle m_vb = BGFX_INVALID_HANDLE;
    bgfx::IndexBufferHandle  m_ib = BGFX_INVALID_HANDLE;
    bgfx::TextureHandle      m_tex = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle      m_sampler = BGFX_INVALID_HANDLE;
    bgfx::VertexBufferHandle m_shadowVb = BGFX_INVALID_HANDLE;
    bgfx::IndexBufferHandle  m_shadowIb = BGFX_INVALID_HANDLE;

    glm::mat4 m_bones[BoneCount];
    glm::vec3 m_pivot[BoneCount];

    // Jede Figur steht auf ihre eigene Art herum (nie ganz steif)
    struct IdleStyle {
        f32 swayFreq = 0.7f, swayAmp = 0.03f;       // Hüfte seitlich wiegen
        f32 shiftFreq = 0.23f, shiftAmp = 0.012f;   // Gewicht von Bein zu Bein verlagern
        f32 breatheFreq = 1.9f, breatheAmp = 0.02f;
        f32 lookFreq = 0.37f, lookAmp = 0.22f;      // umschauen
        f32 tiltAmp = 0.0f;                         // Kopf neigen
        f32 bounceFreq = 0.f, bounceAmp = 0.f;      // federn in den Knien
        f32 armAmp = 0.04f;
    } m_idle;

    // Animationszustand (alles weich nachgeführt)
    f32 m_time = 0.f;
    f32 m_phase = 0.f;      // Schrittzyklus 0…1 (0 = Fersenaufsatz links)
    f32 m_side = 0.f;       // 0 = vorwärts … 1 = seitwärts
    f32 m_sideDir = 1.f;    // +1 = nach links, -1 = nach rechts
    f32 m_backward = 0.f;   // 1 = rückwärts
    f32 m_walk = 0.f;       // 0 = steht … 1 = läuft
    f32 m_pace = 0.f;       // Tempo relativ zum Laufen (0 … ~1,6)
    f32 m_air = 0.f;        // 0 = am Boden … 1 = in der Luft
    f32 m_jumpT = 0.f;      // Zeit seit dem Absprung (Sprung-Animation)
    f32 m_swim = 0.f;       // 0 = an Land … 1 = schwimmt
    f32 m_swimMove = 0.f;   // schwimmt vorwärts (statt Wassertreten)
    f32 m_swimT = 0.f;      // Schwimmtakt
    f32 m_hairX = 0.f, m_hairZ = 0.f, m_hairVX = 0.f, m_hairVZ = 0.f;   // Haare federn nach
    // inverse Kinematik (Modelleinheiten, weich nachgeführt)
    f32 m_ikPelvis = 0.f, m_ikRaiseL = 0.f, m_ikRaiseR = 0.f;
    // Bodenneigung unter jedem Fuß (Bogenmaß; Pitch + = Spitze bergauf, Roll + = außen höher)
    f32 m_gPitchL = 0.f, m_gPitchR = 0.f, m_gRollL = 0.f, m_gRollR = 0.f;
    glm::vec3 m_groundNormal{ 0.f, 1.f, 0.f };
};

} // namespace wg
