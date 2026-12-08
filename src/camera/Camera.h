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

    f32 moveSpeed  = 50.0f;   // metres/second
    f32 mouseSens  = 0.15f;   // degrees per pixel
    f32 nearPlane  = 0.5f;
    f32 farPlane   = 10000.0f;

private:
    glm::vec3 m_position = { 0.f, 200.f, 0.f };
    glm::vec3 m_target   = { 0.f,   0.f, 0.f };
    f32       m_yaw      = -90.f;  // degrees
    f32       m_pitch    = -30.f;  // degrees
    f32       m_fovDeg   = 60.f;
    f32       m_aspect   = 16.f / 9.f;
};

} // namespace wg
