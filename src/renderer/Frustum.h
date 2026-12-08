#pragma once
#include <glm/glm.hpp>

// ─────────────────────────────────────────────────────────────
//  Frustum.h  –  Sichtpyramide der Kamera: was außerhalb liegt,
//  wird gar nicht erst gezeichnet (Gelände, Wasser, Gras, Steine).
//  Nur die vier Seitenflächen – nah/fern regeln die Ansichten selbst.
// ─────────────────────────────────────────────────────────────

namespace wg {

struct Frustum {
    glm::vec4 plane[4];
    bool enabled = false;

    void set(const glm::mat4& viewProj) {
        auto row = [&](int i) { return glm::vec4(viewProj[0][i], viewProj[1][i], viewProj[2][i], viewProj[3][i]); };
        plane[0] = row(3) + row(0);   // links
        plane[1] = row(3) - row(0);   // rechts
        plane[2] = row(3) + row(1);   // unten
        plane[3] = row(3) - row(1);   // oben
        for (auto& p : plane) p /= glm::length(glm::vec3(p));
        enabled = true;
    }
    // Quader sichtbar? (etwas Rand, damit nichts am Bildrand aufploppt)
    [[nodiscard]] bool visible(const glm::vec3& mn, const glm::vec3& mx, float margin = 2.f) const {
        if (!enabled) return true;
        for (const auto& p : plane) {
            const glm::vec3 v(p.x >= 0 ? mx.x : mn.x, p.y >= 0 ? mx.y : mn.y, p.z >= 0 ? mx.z : mn.z);
            if (glm::dot(glm::vec3(p), v) + p.w < -margin) return false;
        }
        return true;
    }
};

// gemeinsame Sichtpyramide für dieses Bild (in main gesetzt)
inline Frustum& cullFrustum() { static Frustum f; return f; }

} // namespace wg
