#include "MeshBuilder.h"

#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_inverse.hpp>

namespace wg {

bgfx::VertexLayout CharVertex::layout;

void CharVertex::initLayout() {
    layout.begin()
        .add(bgfx::Attrib::Position, 3, bgfx::AttribType::Float)
        .add(bgfx::Attrib::Normal,   3, bgfx::AttribType::Float)
        .add(bgfx::Attrib::Color0,   4, bgfx::AttribType::Uint8, true)
        .end();
}

u32 packColor(const glm::vec3& c, f32 a) {
    auto b = [](f32 v) { return (u32)std::clamp(v * 255.f + 0.5f, 0.f, 255.f); };
    return b(a) << 24 | b(c.b) << 16 | b(c.g) << 8 | b(c.r);
}

namespace {

constexpr f32 kPi = 3.14159265358979f;

void push(MeshData& md, const glm::mat4& m, const glm::mat3& nm,
          const glm::vec3& p, const glm::vec3& n, u32 col) {
    const glm::vec3 wp = glm::vec3(m * glm::vec4(p, 1.f));
    glm::vec3 wn = nm * n;
    const f32 len = glm::length(wn);
    wn = len > 1e-6f ? wn / len : glm::vec3(0, 1, 0);
    md.verts.push_back({ wp.x, wp.y, wp.z, wn.x, wn.y, wn.z, col });
}

} // namespace

void addEllipsoid(MeshData& md, const glm::mat4& m, const glm::vec3& color, int rings, int segs) {
    const glm::mat3 nm = glm::inverseTranspose(glm::mat3(m));
    const u32 col = packColor(color);
    const u16 base = (u16)md.verts.size();
    for (int r = 0; r <= rings; ++r) {
        const f32 th = kPi * (f32)r / (f32)rings;      // 0 = oben
        for (int s = 0; s <= segs; ++s) {
            const f32 ph = 2.f * kPi * (f32)s / (f32)segs;
            const glm::vec3 p(std::sin(th) * std::cos(ph), std::cos(th), std::sin(th) * std::sin(ph));
            push(md, m, nm, p, p, col);
        }
    }
    for (int r = 0; r < rings; ++r)
        for (int s = 0; s < segs; ++s) {
            const u16 a = (u16)(base + r * (segs + 1) + s);
            const u16 b = (u16)(a + segs + 1);
            md.idx.insert(md.idx.end(), { a, b, (u16)(a + 1), (u16)(a + 1), b, (u16)(b + 1) });
        }
}

void addFrustum(MeshData& md, const glm::mat4& m, f32 r0, f32 r1, f32 h,
                const glm::vec3& color, int segs, bool capBottom, bool capTop) {
    const glm::mat3 nm = glm::inverseTranspose(glm::mat3(m));
    const u32 col = packColor(color);
    const f32 slope = (r0 - r1) / h;   // Normalen-y-Anteil der Mantelfläche

    const u16 side = (u16)md.verts.size();
    for (int s = 0; s <= segs; ++s) {
        const f32 ph = 2.f * kPi * (f32)s / (f32)segs;
        const f32 c = std::cos(ph), sn = std::sin(ph);
        const glm::vec3 n = glm::normalize(glm::vec3(c, slope, sn));
        push(md, m, nm, { r0 * c, 0.f, r0 * sn }, n, col);
        push(md, m, nm, { r1 * c, h,   r1 * sn }, n, col);
    }
    for (int s = 0; s < segs; ++s) {
        const u16 a = (u16)(side + s * 2);
        md.idx.insert(md.idx.end(), { a, (u16)(a + 1), (u16)(a + 2), (u16)(a + 2), (u16)(a + 1), (u16)(a + 3) });
    }

    auto cap = [&](f32 y, f32 r, f32 ny) {
        if (r <= 1e-5f) return;
        const u16 c0 = (u16)md.verts.size();
        push(md, m, nm, { 0.f, y, 0.f }, { 0.f, ny, 0.f }, col);
        for (int s = 0; s <= segs; ++s) {
            const f32 ph = 2.f * kPi * (f32)s / (f32)segs;
            push(md, m, nm, { r * std::cos(ph), y, r * std::sin(ph) }, { 0.f, ny, 0.f }, col);
        }
        for (int s = 0; s < segs; ++s)
            md.idx.insert(md.idx.end(), { c0, (u16)(c0 + 1 + s), (u16)(c0 + 2 + s) });
    };
    if (capBottom) cap(0.f, r0, -1.f);
    if (capTop)    cap(h,   r1,  1.f);
}

void addDisc(MeshData& md, const glm::mat4& m, const glm::vec3& color, f32 alpha, int segs) {
    const glm::mat3 nm = glm::inverseTranspose(glm::mat3(m));
    const u16 c0 = (u16)md.verts.size();
    push(md, m, nm, { 0, 0, 0 }, { 0, 1, 0 }, packColor(color, alpha));
    for (int s = 0; s <= segs; ++s) {
        const f32 ph = 2.f * kPi * (f32)s / (f32)segs;
        push(md, m, nm, { std::cos(ph), 0, std::sin(ph) }, { 0, 1, 0 }, packColor(color, 0.f));
    }
    for (int s = 0; s < segs; ++s)
        md.idx.insert(md.idx.end(), { c0, (u16)(c0 + 1 + s), (u16)(c0 + 2 + s) });
}

} // namespace wg
