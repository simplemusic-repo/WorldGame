#include "Character.h"

#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>

namespace wg {

using namespace joints;
using glm::mat4;
using glm::vec3;

namespace {

constexpr f32 kPi = 3.14159265358979f;

mat4 T(const vec3& p) { return glm::translate(mat4(1.f), p); }
mat4 S(const vec3& s) { return glm::scale(mat4(1.f), s); }
mat4 Rx(f32 a) { return glm::rotate(mat4(1.f), a, vec3(1, 0, 0)); }
mat4 Rz(f32 a) { return glm::rotate(mat4(1.f), a, vec3(0, 0, 1)); }

ItemPart upload(Bone bone, const MeshData& md) {
    ItemPart p;
    p.bone = bone;
    p.vb = bgfx::createVertexBuffer(
        bgfx::copy(md.verts.data(), (u32)(md.verts.size() * sizeof(CharVertex))), CharVertex::layout);
    p.ib = bgfx::createIndexBuffer(
        bgfx::copy(md.idx.data(), (u32)(md.idx.size() * sizeof(u16))));
    return p;
}


} // namespace

void Item::destroy() {
    for (auto& p : parts) {
        if (bgfx::isValid(p.vb)) bgfx::destroy(p.vb);
        if (bgfx::isValid(p.ib)) bgfx::destroy(p.ib);
    }
    parts.clear();
}

Item makeItem(const std::string& name, Slot slot, const gnome::Meshes& meshes) {
    Item it;
    it.name = name;
    it.slot = slot;
    for (size_t b = 0; b < meshes.size(); ++b)
        if (!meshes[b].empty()) it.parts.push_back(upload((Bone)b, meshes[b]));
    return it;
}

// ── Gnom-Teile als Items ─────────────────────────────────────
namespace gnome {
Item body()                                   { return makeItem("Gnom",    Slot::Body, bodyMeshes()); }
Item hair(const vec3& c)                      { return makeItem("Zoepfe",  Slot::Hair, hairMeshes(c)); }
Item maleHair(const vec3& c)                  { return makeItem("Bart",    Slot::Hair, maleHairMeshes(c)); }
Item robe(const vec3& m, const vec3& t)       { return makeItem("Robe",    Slot::Robe, robeMeshes(m, t)); }
Item boots(const vec3& c)                     { return makeItem("Stiefel", Slot::Feet, bootsMeshes(c)); }
} // namespace gnome

// ── Character ────────────────────────────────────────────────

Character::~Character() { release(); }

void Character::release() {
    for (auto& it : m_items) it.destroy();
    if (bgfx::isValid(m_shadow.vb)) bgfx::destroy(m_shadow.vb);
    if (bgfx::isValid(m_shadow.ib)) bgfx::destroy(m_shadow.ib);
    m_shadow.vb = BGFX_INVALID_HANDLE;
    m_shadow.ib = BGFX_INVALID_HANDLE;
}

void Character::equip(Item item) {
    auto& slot = m_items[(size_t)item.slot];
    slot.destroy();
    slot = std::move(item);
}

void Character::unequip(Slot s) { m_items[(size_t)s].destroy(); }

void Character::update(f32 dt, f32 speed, bool airborne) {
    m_time += dt;
    const f32 target = airborne ? 0.f : std::min(speed / 6.f, 1.f);   // Schwung je nach Tempo
    m_swing += (target - m_swing) * std::min(dt * 8.f, 1.f);
    m_phase += dt * (4.f + speed * 1.6f);

    const f32 sw  = std::sin(m_phase) * m_swing;
    const f32 bob = std::abs(std::sin(m_phase)) * 0.035f * m_swing
                  + std::sin(m_time * 2.2f) * 0.004f;            // Atmen im Stand
    const mat4 root = T({ 0, bob, 0 }) * Rz(std::sin(m_phase) * 0.04f * m_swing);

    auto joint = [&](const vec3& p, const mat4& r) { return root * T(p) * r * T(-p); };
    m_bones[(size_t)Bone::Root]  = root;
    m_bones[(size_t)Bone::Head]  = joint(kNeck, Rx(std::sin(m_time * 1.7f) * 0.03f + sw * 0.05f));
    m_bones[(size_t)Bone::ArmL]  = joint(kShoulderL, Rx(-sw * 0.8f) * Rz(airborne ? -0.6f : 0.f));
    m_bones[(size_t)Bone::ArmR]  = joint(kShoulderR, Rx( sw * 0.8f) * Rz(airborne ?  0.6f : 0.f));
    m_bones[(size_t)Bone::FootL] = joint(kHipL, Rx( sw * 0.7f));
    m_bones[(size_t)Bone::FootR] = joint(kHipR, Rx(-sw * 0.7f));
}

void Character::draw(bgfx::ViewId view, bgfx::ProgramHandle program, const mat4& world, f32 groundY) {
    const u64 solid = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_WRITE_Z
                    | BGFX_STATE_DEPTH_TEST_LESS | BGFX_STATE_MSAA;

    // weicher Kreisschatten unter den Füßen
    if (!bgfx::isValid(m_shadow.vb)) {
        MeshData md;
        addDisc(md, T({ 0, 0.015f, 0 }) * S({ 0.3f, 1, 0.3f }), { 0.08f, 0.10f, 0.12f }, 0.45f);
        m_shadow = upload(Bone::Root, md);
    }
    // Schatten liegt auf dem Boden; je höher die Figur, desto kleiner wird er
    const f32 height = std::max(world[3][1] - groundY, 0.f);
    const f32 shrink = 1.f - std::min(height / 3.f, 1.f) * 0.55f;
    const mat4 shadow = T({ world[3][0], groundY, world[3][2] }) * S({ shrink, 1.f, shrink });
    bgfx::setTransform(&shadow[0][0]);
    bgfx::setVertexBuffer(0, m_shadow.vb);
    bgfx::setIndexBuffer(m_shadow.ib);
    bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_DEPTH_TEST_LESS | BGFX_STATE_BLEND_ALPHA);
    bgfx::submit(view, program);

    for (const auto& item : m_items)
        for (const auto& p : item.parts) {
            const mat4 m = world * m_bones[(size_t)p.bone];
            bgfx::setTransform(&m[0][0]);
            bgfx::setVertexBuffer(0, p.vb);
            bgfx::setIndexBuffer(p.ib);
            bgfx::setState(solid);
            bgfx::submit(view, program);
        }
}

} // namespace wg
