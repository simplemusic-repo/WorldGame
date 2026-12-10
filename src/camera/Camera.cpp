#include "Camera.h"
#include <glm/gtc/matrix_transform.hpp>
#include <cmath>

namespace wg {

Camera::Camera() = default;

glm::vec3 Camera::forward() const {
    float yawR   = glm::radians(m_yaw);
    float pitchR = glm::radians(m_pitch);
    return glm::normalize(glm::vec3{
        std::cos(pitchR) * std::cos(yawR),
        std::sin(pitchR),
        std::cos(pitchR) * std::sin(yawR)
    });
}

void Camera::processKeyboard(bool fwd, bool bwd,
                              bool left, bool right,
                              bool up,   bool down,
                              f32 dt)
{
    glm::vec3 f = forward();
    if (levelMove) {   // waagerecht fliegen (Blick nach oben/unten ändert die Höhe nicht)
        f.y = 0.f;
        f = glm::length(f) > 1e-4f ? glm::normalize(f) : glm::vec3(0.f, 0.f, -1.f);
    }
    glm::vec3 worldUp{ 0.f, 1.f, 0.f };
    glm::vec3 r = glm::normalize(glm::cross(f, worldUp));
    glm::vec3 u = worldUp;

    float speed = moveSpeed * dt;
    if (fwd)   m_position += f * speed;
    if (bwd)   m_position -= f * speed;
    if (right) m_position += r * speed;
    if (left)  m_position -= r * speed;
    if (up)    m_position += u * speed;
    if (down)  m_position -= u * speed;
}

void Camera::processMouse(i32 dx, i32 dy) {
    m_yaw   += (f32)dx * mouseSens;
    m_pitch -= (f32)dy * mouseSens;
    // clamp pitch so camera doesn't flip
    if (m_pitch >  89.f) m_pitch =  89.f;
    if (m_pitch < -89.f) m_pitch = -89.f;
}

void Camera::lookAt(const glm::vec3& pos, const glm::vec3& target) {
    m_position = pos;
    const glm::vec3 d = glm::normalize(target - pos);
    m_pitch = glm::degrees(std::asin(glm::clamp(d.y, -1.f, 1.f)));
    m_yaw   = glm::degrees(std::atan2(d.z, d.x));
}

glm::mat4 Camera::viewMatrix() const {
    return glm::lookAt(m_position,
                       m_position + forward(),
                       glm::vec3{ 0.f, 1.f, 0.f });
}

glm::mat4 Camera::projectionMatrix() const {
    return homogeneousDepth
        ? glm::perspectiveRH_NO(glm::radians(m_fovDeg), m_aspect, nearPlane, farPlane)
        : glm::perspectiveRH_ZO(glm::radians(m_fovDeg), m_aspect, nearPlane, farPlane);
}

} // namespace wg
