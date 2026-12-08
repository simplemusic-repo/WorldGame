#include "Character.h"

#include <cmath>
#include <glm/gtc/matrix_transform.hpp>

// ─────────────────────────────────────────────────────────────
//  GnomeParts.cpp  –  reine Geometrie des Gnoms (ohne Grafik-API)
//  Maße in Metern, Gesicht zeigt nach +z, Füße bei y = 0.
// ─────────────────────────────────────────────────────────────

namespace wg {

using glm::mat4;
using glm::vec3;

namespace {
constexpr f32 kPi = 3.14159265358979f;
mat4 T(const vec3& p) { return glm::translate(mat4(1.f), p); }
mat4 S(const vec3& s) { return glm::scale(mat4(1.f), s); }
mat4 Rx(f32 a) { return glm::rotate(mat4(1.f), a, vec3(1, 0, 0)); }
mat4 Rz(f32 a) { return glm::rotate(mat4(1.f), a, vec3(0, 0, 1)); }
MeshData& M(gnome::Meshes& m, Bone b) { return m[(size_t)b]; }
mat4 sleeveMat(const vec3& shoulder, f32 side) {
    return T(shoulder) * Rz(side > 0 ? kPi + 0.35f : kPi - 0.35f);
}
} // namespace

// ── Gnom-Teile ───────────────────────────────────────────────
namespace gnome {

using namespace joints;


const vec3 kSkin  { 1.00f, 0.82f, 0.70f };
const vec3 kBlush { 1.00f, 0.58f, 0.58f };

Meshes bodyMeshes() {
    Meshes m;
    MeshData& head = M(m, Bone::Head);
    addEllipsoid(head, T({ 0, 0.74f, 0 }) * S({ 0.21f, 0.20f, 0.20f }), kSkin, 16, 22);
    for (f32 sx : { 1.f, -1.f }) {
        // große, spitze Ohren – leicht nach oben und hinten
        addEllipsoid(head, T({ sx * 0.23f, 0.77f, -0.03f }) * Rz(sx * 0.45f) * S({ 0.12f, 0.035f, 0.055f }), kSkin);
        // Kulleraugen mit Glanzpunkt
        addEllipsoid(head, T({ sx * 0.075f, 0.765f, 0.172f }) * S({ 0.034f, 0.047f, 0.02f }), { 0.13f, 0.10f, 0.16f });
        addEllipsoid(head, T({ sx * 0.064f, 0.782f, 0.19f }) * S(vec3(0.012f)), { 1, 1, 1 }, 6, 8);
        // rosige Bäckchen
        addEllipsoid(head, T({ sx * 0.125f, 0.70f, 0.148f }) * S({ 0.042f, 0.024f, 0.014f }), kBlush, 6, 10);
    }
    addEllipsoid(head, T({ 0, 0.71f, 0.198f }) * S({ 0.042f, 0.036f, 0.04f }), { 1.0f, 0.70f, 0.62f }); // Knubbelnase
    addEllipsoid(head, T({ 0, 0.655f, 0.183f }) * S({ 0.028f, 0.009f, 0.01f }), { 0.48f, 0.22f, 0.22f }, 6, 10); // Lächeln

    addEllipsoid(M(m, Bone::ArmL), T({  0.20f, 0.335f, 0.02f }) * S(vec3(0.046f)), kSkin);
    addEllipsoid(M(m, Bone::ArmR), T({ -0.20f, 0.335f, 0.02f }) * S(vec3(0.046f)), kSkin);
    return m;
}

Meshes hairMeshes(const vec3& color) {
    Meshes m;
    MeshData& h = M(m, Bone::Head);
    addEllipsoid(h, T({ 0, 0.79f, -0.05f }) * S({ 0.226f, 0.19f, 0.205f }), color, 16, 24);   // Haarkappe
    addEllipsoid(h, T({ 0.05f, 0.895f, 0.085f }) * Rz(-0.35f) * Rx(0.35f) * S({ 0.15f, 0.06f, 0.085f }), color); // Pony
    for (f32 sx : { 1.f, -1.f }) {                                                             // Zöpfe
        addEllipsoid(h, T({ sx * 0.2f, 0.85f, -0.11f }) * S(vec3(0.07f)), color);
        addEllipsoid(h, T({ sx * 0.25f, 0.76f, -0.15f }) * S(vec3(0.058f)), color);
        addEllipsoid(h, T({ sx * 0.215f, 0.81f, -0.125f }) * S(vec3(0.03f)), { 0.30f, 0.72f, 0.70f }, 6, 10);
    }
    return m;
}

// Männlicher Gnom: türkises Stachelhaar, buschige Brauen, Schnauzer und Bart
Meshes maleHairMeshes(const vec3& color) {
    Meshes m;
    MeshData& h = M(m, Bone::Head);
    addEllipsoid(h, T({ 0, 0.80f, -0.035f }) * S({ 0.224f, 0.175f, 0.2f }), color, 16, 24);   // Haarkappe
    // Stacheln: nach oben-hinten, in der Mitte am höchsten (wie ein frecher Kamm)
    const f32 sp[][4] = { { 0.00f, 0.10f, 0.14f, -0.35f }, { 0.00f, 0.00f, 0.17f, -0.55f },
                          { 0.00f,-0.10f, 0.15f, -0.85f }, { 0.08f, 0.05f, 0.11f, -0.45f },
                          {-0.08f, 0.05f, 0.11f, -0.45f }, { 0.10f,-0.06f, 0.10f, -0.75f },
                          {-0.10f,-0.06f, 0.10f, -0.75f } };
    for (const auto& s : sp)
        addFrustum(h, T({ s[0], 0.88f, s[1] }) * Rx(s[3]) * glm::rotate(mat4(1.f), s[0] * 3.f, vec3(0, 0, 1)),
                   0.06f, 0.004f, s[2], color, 10, false, false);
    for (f32 sx : { 1.f, -1.f }) {
        // buschige Augenbrauen
        addEllipsoid(h, T({ sx * 0.08f, 0.825f, 0.168f }) * Rz(sx * -0.25f) * S({ 0.05f, 0.017f, 0.02f }), color, 6, 10);
        // Schnauzer: zwei geschwungene Hälften unter der Nase
        addEllipsoid(h, T({ sx * 0.062f, 0.684f, 0.196f }) * Rz(sx * 0.22f) * S({ 0.072f, 0.024f, 0.028f }), color, 8, 12);
        addEllipsoid(h, T({ sx * 0.135f, 0.708f, 0.176f }) * Rz(sx * 1.05f) * S({ 0.036f, 0.018f, 0.02f }), color, 6, 10);   // gezwirbelte Enden
    }
    addEllipsoid(h, T({ 0, 0.60f, 0.125f }) * S({ 0.105f, 0.07f, 0.08f }), color, 12, 16);   // Bart
    addEllipsoid(h, T({ 0, 0.555f, 0.15f }) * S({ 0.05f, 0.05f, 0.045f }), color, 8, 12);    // Bartspitze
    return m;
}

Meshes robeMeshes(const vec3& main, const vec3& trim) {
    Meshes m;
    const vec3 belt{ 0.45f, 0.28f, 0.15f }, gold{ 0.98f, 0.80f, 0.32f };
    MeshData& r = M(m, Bone::Root);
    addFrustum(r, T({ 0, 0.11f, 0 }), 0.205f, 0.12f, 0.44f, main, 32);    // Robe
    addFrustum(r, T({ 0, 0.10f, 0 }), 0.212f, 0.20f, 0.045f, trim, 32, true, false);   // Saum
    addFrustum(r, T({ 0, 0.34f, 0 }), 0.162f, 0.15f, 0.045f, belt, 32, false, false);  // Gürtel
    addEllipsoid(r, T({ 0, 0.362f, 0.157f }) * S({ 0.03f, 0.026f, 0.014f }), gold, 6, 10);   // Schnalle
    addFrustum(r, T({ 0, 0.53f, 0 }), 0.13f, 0.085f, 0.06f, trim);         // Kragen
    for (f32 sx : { 1.f, -1.f }) {
        const vec3 sh = sx > 0 ? kShoulderL : kShoulderR;
        MeshData& arm = M(m, sx > 0 ? Bone::ArmL : Bone::ArmR);
        addFrustum(arm, sleeveMat(sh, sx), 0.06f, 0.078f, 0.17f, main);    // Glockenärmel
        addFrustum(arm, sleeveMat(sh, sx) * T({ 0, 0.155f, 0 }), 0.076f, 0.081f, 0.025f, trim, 18, false, false);
        addEllipsoid(r, T(sh) * S(vec3(0.065f)), main);                    // Schulter
    }
    return m;
}

Meshes bootsMeshes(const vec3& color) {
    Meshes m;
    for (f32 sx : { 1.f, -1.f }) {
        MeshData& f = M(m, sx > 0 ? Bone::FootL : Bone::FootR);
        addEllipsoid(f, T({ sx * 0.09f, 0.05f, 0.05f }) * S({ 0.075f, 0.055f, 0.115f }), color);
        addFrustum(f, T({ sx * 0.09f, 0.05f, 0.0f }), 0.06f, 0.065f, 0.07f, color, 16, false, true);  // Schaft
        addEllipsoid(f, T({ sx * 0.09f, 0.09f, 0.16f }) * S(vec3(0.032f)), color, 8, 12);   // Ringelspitze
    }
    return m;
}

} // namespace gnome


} // namespace wg
