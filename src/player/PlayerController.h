#pragma once
#include <cmath>
#include "core/Types.h"
#include "terrain/TerrainTile.h"

#include <glm/glm.hpp>

// ─────────────────────────────────────────────────────────────
//  PlayerController.h  –  Laufen und Verfolgerkamera wie in WoW
//
//  W / S          vorwärts / rückwärts
//  A / D          drehen (mit rechter Maustaste: seitwärts)
//  Q / E          seitwärts gehen
//  Leertaste      springen
//  linke Maus     Kamera um die Figur drehen
//  rechte Maus    Kamera drehen und Figur mitlenken
//  beide Maustasten  vorwärts laufen
//  Daumentaste / Num  automatisch laufen (an/aus)
//  Mausrad        heran-/wegzoomen (weich)
// ─────────────────────────────────────────────────────────────

namespace wg {

class Window;
class DetailPatch;
class Camera;
class RockField;
class TreeField;
class WorldData;
class VoxelWorld;

class PlayerController {
public:
    // Figur exakt hinstellen (stehend, ohne Fallen)
    void place(const glm::vec3& pos, f32 heading) {
        m_pos = pos; m_heading = heading; m_camYaw = heading; m_bodyYaw = heading;
        m_vy = 0.f; m_grounded = true; m_groundY = pos.y; m_stepOff = 0.f;
        // nach Einloggen und Teleport immer stehend ankommen, egal was vorher war
        m_speed = m_fwdSpeed = m_sideSpeed = 0.f; m_autoRun = false; m_waitRelease = true;
    }

    void update(Window& win, f32 dt, WorldData& world, const WorldOrigin& origin);
    void applyCamera(Camera& cam, WorldData& world, const WorldOrigin& origin) const;

    [[nodiscard]] glm::mat4 worldMatrix() const;
    // seitlich wegschieben (Tiere sind fest): nur, wenn dort keine Blöcke im Weg sind
    void nudge(const glm::vec2& d) {
        const glm::vec3 p = m_pos + glm::vec3(d.x, 0.f, d.y);
        if (!voxels || !hitsBlocks(p)) m_pos = p;
    }
    [[nodiscard]] glm::vec3 position() const { return m_pos; }
    [[nodiscard]] f32  speed()    const { return m_speed; }
    [[nodiscard]] f32  fwdSpeed() const { return m_fwdSpeed; }    // in Blickrichtung (m/s, − = rückwärts)
    [[nodiscard]] f32  sideSpeed() const { return m_sideSpeed; }  // seitlich (m/s, + = links)
    [[nodiscard]] f32  heading()  const { return m_heading; }
    [[nodiscard]] f32  camYaw()   const { return m_camYaw; }
    [[nodiscard]] glm::vec3 visualPos() const { return m_pos + glm::vec3(0.f, m_stepOff, 0.f); }
    [[nodiscard]] f32  floorY()   const { return m_groundY; }   // Boden unter der Figur
    [[nodiscard]] bool airborne() const { return !m_grounded && !m_swimming; }
    [[nodiscard]] bool swimming() const { return m_swimming; }

    const DetailPatch* ground = nullptr;   // feiner Boden (falls vorhanden)
    const RockField*   rocks  = nullptr;
    const TreeField*   trees  = nullptr;
    bool mouseBlocked = false;   // Maustasten gehören gerade der Oberfläche (Klick auf eine Leiste)
    const VoxelWorld*  voxels = nullptr;   // Blockwelt: Kollision mit Blöcken   // Stämme und Tafelberge sind fest   // Steine: fest, man kann draufspringen

    f32 runSpeed    = 6.0f;    // m/s (normales Laufen)
    f32 walkSpeed   = 2.2f;    // m/s (Gehen, mit „/“ umschalten)
    f32 sprintScale = 1.6f;    // Shift: Rennen
    f32 turnRate    = 3.0f;    // rad/s
    f32 mouseSens   = 0.004f;  // rad pro Pixel (20 % sanfter als zuvor)
    f32 maxCamDist  = 6.0f;
    bool firstPerson = false;  // Ich-Sicht wie in einem Egoshooter (Kamera im Kopf)    // höchstens so weit herauszoomen (Wunsch: ~6 m)

private:
    glm::vec3 m_pos{ 0.f };
    f32  m_heading  = 0.f;   // Blickrichtung der Figur: vorwärts = (sin, 0, cos)
    f32  m_bodyYaw  = 0.f;   // sichtbare Drehung des Körpers (folgt der Laufrichtung)
    f32  m_vy       = 0.f;
    bool m_grounded = true;
    f32  m_speed    = 0.f;
    f32  m_fwdSpeed = 0.f, m_sideSpeed = 0.f;
    f32  m_groundY  = 0.f;
    bool m_waitRelease = false;   // nach dem Ankommen: Lauftasten erst wieder, wenn losgelassen
    bool m_autoRun  = false;   // Daumentaste: läuft von allein

    f32 m_camYaw   = 0.f;    // gleiche Konvention wie m_heading
    f32 m_camPitch = 0.35f;  // > 0 = Kamera schaut von oben
    f32 m_camDist  = 7.0f;
    f32 m_camDistTarget = 4.5f;
    mutable f32 m_camTy = NAN, m_camDistS = -1.f;   // geglättete Kamera (Höhe, Abstand)
    mutable u64 m_camT = 0;
    bool m_walkMode = false;   // „/“: Gehen statt Laufen
    bool m_swimming = false;   // im tiefen Wasser
    f32  m_swimSink = 0.74f;   // so tief liegt die Figur unter der Oberfläche
    f32  m_bobT = 0.f;
    f32  m_stepOff = 0.f;      // Stufe hinauf: sichtbar weich nachziehen
    void moveVoxel(Window& win, f32 dt, const glm::vec3& move, f32 speed, const glm::vec3& fwd);
    [[nodiscard]] bool hitsBlocks(const glm::vec3& p) const;
    [[nodiscard]] f32 topUnder(const glm::vec3& p, f32 upTo) const;   // Oberkante der Blöcke unter der Figur (Halbblöcke)
};

} // namespace wg
