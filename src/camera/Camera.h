#pragma once
#include "core/Types.h"
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

// ─────────────────────────────────────────────────────────────
//  Camera.h  –  free-roam camera (BotW-style third-person ready)
// ─────────────────────────────────────────────────────────────

namespace wg {

class Camera {
public:
    Camera();

    void setPosition(const glm::vec3& pos) { m_position = pos; }
    void setTarget  (const glm::vec3& tgt) { m_target   = tgt; }
    void setFov     (f32 fovDeg)           { m_fovDeg   = fovDeg; }
    void setAspect  (f32 aspect)           { m_aspect   = aspect; }

    // Input-driven movement (called each frame)
    void processKeyboard(bool forward, bool backward,
                         bool left,    bool right,
                         bool up,      bool down,
                         f32  deltaTime);

    void processMouse(i32 dx, i32 dy);

    [[nodiscard]] glm::mat4 viewMatrix()       const;
    [[nodiscard]] glm::mat4 projectionMatrix() const;
    [[nodiscard]] glm::vec3 position()         const { return m_position; }
    [[nodiscard]] glm::vec3 forward()          const;

    bool levelMove = false;       // Flug: nur waagerecht bewegen
    f32 moveSpeed  = 600.0f;      // Meter pro Sekunde
    f32 mouseSens  = 0.12f;       // Grad pro Pixel (20 % sanfter)
    f32 nearPlane  = 30.0f;
    f32 farPlane   = 600000.0f;   // 600 km Sichtweite
    bool homogeneousDepth = true; // aus bgfx::getCaps(): GL -1..1, Metal/DX/Vulkan 0..1

    void setYawPitch(f32 yawDeg, f32 pitchDeg) { m_yaw = yawDeg; m_pitch = pitchDeg; }
    // Kamera an pos setzen und auf target ausrichten (Verfolgerkamera)
    void lookAt(const glm::vec3& pos, const glm::vec3& target);
    [[nodiscard]] f32 yaw()   const { return m_yaw; }
    [[nodiscard]] f32 pitch() const { return m_pitch; }
    [[nodiscard]] glm::vec3& positionRef() { return m_position; }

private:
    glm::vec3 m_position = { 0.f, 200.f, 0.f };
    glm::vec3 m_target   = { 0.f,   0.f, 0.f };
    f32       m_yaw      = -90.f;  // degrees
    f32       m_pitch    = -30.f;  // degrees
    f32       m_fovDeg   = 60.f;
    f32       m_aspect   = 16.f / 9.f;
};

} // namespace wg
