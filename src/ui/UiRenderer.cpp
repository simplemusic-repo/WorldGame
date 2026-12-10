#include "UiRenderer.h"
#include "renderer/Shaders.h"

#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>

namespace wg {

namespace {

struct UiVertex {
    f32 x, y, z;
    u32 abgr;
    f32 u, v;
};

bgfx::VertexLayout& uiLayout() {
    static bgfx::VertexLayout l;
    static bool init = false;
    if (!init) {
        l.begin()
            .add(bgfx::Attrib::Position,  3, bgfx::AttribType::Float)
            .add(bgfx::Attrib::Color0,    4, bgfx::AttribType::Uint8, true)
            .add(bgfx::Attrib::TexCoord0, 2, bgfx::AttribType::Float)
            .end();
        init = true;
    }
    return l;
}

u32 pack(const glm::vec4& c) {
    auto b = [](f32 v) { return (u32)std::clamp(v * 255.f + 0.5f, 0.f, 255.f); };
    return b(c.a) << 24 | b(c.b) << 16 | b(c.g) << 8 | b(c.r);
}

constexpr u64 kState = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_BLEND_ALPHA;

} // namespace

void UiRenderer::init() {
    m_program = createUiProgram();
    m_sampler = bgfx::createUniform("s_tex", bgfx::UniformType::Sampler);
    const u32 white = 0xFFFFFFFFu;
    m_white = bgfx::createTexture2D(1, 1, false, 1, bgfx::TextureFormat::RGBA8, 0, bgfx::copy(&white, 4));
}

void UiRenderer::shutdown() {
    if (bgfx::isValid(m_program)) bgfx::destroy(m_program);
    if (bgfx::isValid(m_sampler)) bgfx::destroy(m_sampler);
    if (bgfx::isValid(m_white))   bgfx::destroy(m_white);
    m_program = BGFX_INVALID_HANDLE;
    m_sampler = BGFX_INVALID_HANDLE;
    m_white   = BGFX_INVALID_HANDLE;
}

void UiRenderer::begin(bgfx::ViewId view, u32 width, u32 height) {
    m_view = view;
    const glm::mat4 id(1.f);
    const bool hd = bgfx::getCaps()->homogeneousDepth;
    const glm::mat4 proj = hd ? glm::orthoRH_NO(0.f, (f32)width, (f32)height, 0.f, -1.f, 1.f)
                              : glm::orthoRH_ZO(0.f, (f32)width, (f32)height, 0.f, -1.f, 1.f);
    bgfx::setViewRect(view, 0, 0, (u16)width, (u16)height);
    bgfx::setViewTransform(view, &id[0][0], &proj[0][0]);
    bgfx::setViewMode(view, bgfx::ViewMode::Sequential);   // in Aufrufreihenfolge zeichnen
    bgfx::touch(view);
}

void UiRenderer::rect(f32 x, f32 y, f32 w, f32 h, const glm::vec4& color,
                      bgfx::TextureHandle tex, glm::vec2 uv0, glm::vec2 uv1) {
    if (bgfx::getAvailTransientVertexBuffer(4, uiLayout()) < 4) return;
    bgfx::TransientVertexBuffer tvb;
    bgfx::TransientIndexBuffer  tib;
    bgfx::allocTransientVertexBuffer(&tvb, 4, uiLayout());
    bgfx::allocTransientIndexBuffer(&tib, 6);
    auto* v = (UiVertex*)tvb.data;
    const u32 c = pack(color);
    v[0] = { x,     y,     0, c, uv0.x, uv0.y };
    v[1] = { x + w, y,     0, c, uv1.x, uv0.y };
    v[2] = { x,     y + h, 0, c, uv0.x, uv1.y };
    v[3] = { x + w, y + h, 0, c, uv1.x, uv1.y };
    auto* i = (u16*)tib.data;
    i[0] = 0; i[1] = 1; i[2] = 2; i[3] = 2; i[4] = 1; i[5] = 3;
    bgfx::setVertexBuffer(0, &tvb);
    bgfx::setIndexBuffer(&tib);
    bgfx::setTexture(0, m_sampler, bgfx::isValid(tex) ? tex : m_white);
    bgfx::setState(kState);
    bgfx::submit(m_view, m_program);
}

void UiRenderer::rectCustom(f32 x, f32 y, f32 w, f32 h, const glm::vec4& color, glm::vec2 uv0, glm::vec2 uv1,
                            bgfx::ProgramHandle program, bgfx::TextureHandle tex0,
                            bgfx::UniformHandle sampler1, bgfx::TextureHandle tex1) {
    if (!bgfx::isValid(program)) return;
    if (bgfx::getAvailTransientVertexBuffer(4, uiLayout()) < 4) return;
    bgfx::TransientVertexBuffer tvb;
    bgfx::TransientIndexBuffer  tib;
    bgfx::allocTransientVertexBuffer(&tvb, 4, uiLayout());
    bgfx::allocTransientIndexBuffer(&tib, 6);
    auto* v = (UiVertex*)tvb.data;
    const u32 c = pack(color);
    v[0] = { x,     y,     0, c, uv0.x, uv0.y };
    v[1] = { x + w, y,     0, c, uv1.x, uv0.y };
    v[2] = { x,     y + h, 0, c, uv0.x, uv1.y };
    v[3] = { x + w, y + h, 0, c, uv1.x, uv1.y };
    auto* i = (u16*)tib.data;
    i[0] = 0; i[1] = 1; i[2] = 2; i[3] = 2; i[4] = 1; i[5] = 3;
    bgfx::setVertexBuffer(0, &tvb);
    bgfx::setIndexBuffer(&tib);
    bgfx::setTexture(0, m_sampler, bgfx::isValid(tex0) ? tex0 : m_white);
    if (bgfx::isValid(sampler1)) bgfx::setTexture(1, sampler1, bgfx::isValid(tex1) ? tex1 : m_white);
    bgfx::setState(kState);
    bgfx::submit(m_view, program);
}

void UiRenderer::quad(const glm::vec2 pos[4], const glm::vec2 uv[4], const glm::vec4& color,
                      bgfx::TextureHandle tex, bgfx::ProgramHandle program) {
    if (bgfx::getAvailTransientVertexBuffer(4, uiLayout()) < 4) return;
    bgfx::TransientVertexBuffer tvb;
    bgfx::TransientIndexBuffer  tib;
    bgfx::allocTransientVertexBuffer(&tvb, 4, uiLayout());
    bgfx::allocTransientIndexBuffer(&tib, 6);
    auto* v = (UiVertex*)tvb.data;
    const u32 c = pack(color);
    for (int k = 0; k < 4; ++k) v[k] = { pos[k].x, pos[k].y, 0, c, uv[k].x, uv[k].y };
    auto* i = (u16*)tib.data;
    i[0] = 0; i[1] = 1; i[2] = 3; i[3] = 0; i[4] = 3; i[5] = 2;   // 0 oben links, 1 oben rechts, 2 unten links, 3 unten rechts
    bgfx::setVertexBuffer(0, &tvb);
    bgfx::setIndexBuffer(&tib);
    bgfx::setTexture(0, m_sampler, bgfx::isValid(tex) ? tex : m_white);
    bgfx::setState(kState);
    bgfx::submit(m_view, bgfx::isValid(program) ? program : m_program);
}

void UiRenderer::polys(const std::vector<glm::vec2>& corners, const std::vector<glm::vec4>& colors) {
    const u32 total = (u32)colors.size();
    for (u32 start = 0; start < total;) {
        const u32 n = std::min<u32>(total - start, 16000);   // 16-Bit-Indizes: höchstens 64000 Ecken je Aufruf
        if (bgfx::getAvailTransientVertexBuffer(n * 4, uiLayout()) < n * 4 || bgfx::getAvailTransientIndexBuffer(n * 6) < n * 6) return;
        bgfx::TransientVertexBuffer tvb;
        bgfx::TransientIndexBuffer  tib;
        bgfx::allocTransientVertexBuffer(&tvb, n * 4, uiLayout());
        bgfx::allocTransientIndexBuffer(&tib, n * 6);
        auto* v = (UiVertex*)tvb.data;
        auto* ix = (u16*)tib.data;
        for (u32 q = 0; q < n; ++q) {
            const u32 c = pack(colors[start + q]);
            for (u32 k = 0; k < 4; ++k) { const glm::vec2 p = corners[(start + q) * 4 + k]; v[q * 4 + k] = { p.x, p.y, 0, c, 0.5f, 0.5f }; }
            const u16 b = (u16)(q * 4);
            const u16 t[6] = { b, (u16)(b + 1), (u16)(b + 2), b, (u16)(b + 2), (u16)(b + 3) };
            for (u32 k = 0; k < 6; ++k) ix[q * 6 + k] = t[k];
        }
        bgfx::setVertexBuffer(0, &tvb);
        bgfx::setIndexBuffer(&tib);
        bgfx::setTexture(0, m_sampler, m_white);
        bgfx::setState(kState);
        bgfx::submit(m_view, m_program);
        start += n;
    }
}

void UiRenderer::image(glm::vec2 c, glm::vec2 size, f32 angle, bgfx::TextureHandle tex, const glm::vec4& color) {
    const f32 cs = std::cos(angle), sn = std::sin(angle);
    auto pt = [&](f32 fx, f32 fy) {
        const glm::vec2 d(fx * size.x * 0.5f, fy * size.y * 0.5f);
        return glm::vec2(c.x + d.x * cs - d.y * sn, c.y + d.x * sn + d.y * cs);
    };
    const glm::vec2 p[4] = { pt(-1, -1), pt(1, -1), pt(-1, 1), pt(1, 1) };
    const glm::vec2 uv[4] = { { 0, 0 }, { 1, 0 }, { 0, 1 }, { 1, 1 } };
    quad(p, uv, color, tex);
}

void UiRenderer::nineSlice(f32 x, f32 y, f32 w, f32 h, bgfx::TextureHandle tex, glm::vec2 ts,
                           f32 tb, f32 b, const glm::vec4& color) {
    b = std::min({ b, w * 0.5f, h * 0.5f });
    const f32 xs[4] = { x, x + b, x + w - b, x + w }, ys[4] = { y, y + b, y + h - b, y + h };
    const f32 us[4] = { 0.f, tb / ts.x, 1.f - tb / ts.x, 1.f }, vs[4] = { 0.f, tb / ts.y, 1.f - tb / ts.y, 1.f };
    for (int j = 0; j < 3; ++j)
        for (int i = 0; i < 3; ++i)
            rect(xs[i], ys[j], xs[i + 1] - xs[i], ys[j + 1] - ys[j], color, tex, { us[i], vs[j] }, { us[i + 1], vs[j + 1] });
}

void UiRenderer::batch(const glm::vec4* rects, const glm::vec4* uvs, u32 count, const glm::vec4& color,
                       bgfx::TextureHandle tex, bgfx::ProgramHandle program) {
    if (count == 0 || count * 4 > 65000) return;
    if (bgfx::getAvailTransientVertexBuffer(count * 4, uiLayout()) < count * 4) return;
    bgfx::TransientVertexBuffer tvb;
    bgfx::TransientIndexBuffer  tib;
    bgfx::allocTransientVertexBuffer(&tvb, count * 4, uiLayout());
    bgfx::allocTransientIndexBuffer(&tib, count * 6);
    auto* v = (UiVertex*)tvb.data;
    auto* ix = (u16*)tib.data;
    const u32 c = pack(color);
    for (u32 k = 0; k < count; ++k) {
        const glm::vec4& r = rects[k];
        const glm::vec4& t = uvs[k];
        v[k * 4 + 0] = { r.x,       r.y,       0, c, t.x, t.y };
        v[k * 4 + 1] = { r.x + r.z, r.y,       0, c, t.z, t.y };
        v[k * 4 + 2] = { r.x,       r.y + r.w, 0, c, t.x, t.w };
        v[k * 4 + 3] = { r.x + r.z, r.y + r.w, 0, c, t.z, t.w };
        const u16 b0 = (u16)(k * 4);
        const u16 q[6] = { b0, (u16)(b0 + 1), (u16)(b0 + 2), (u16)(b0 + 2), (u16)(b0 + 1), (u16)(b0 + 3) };
        std::copy(q, q + 6, ix + k * 6);
    }
    bgfx::setVertexBuffer(0, &tvb);
    bgfx::setIndexBuffer(&tib);
    bgfx::setTexture(0, m_sampler, bgfx::isValid(tex) ? tex : m_white);
    bgfx::setState(kState);
    bgfx::submit(m_view, program);
}

void UiRenderer::triangle(glm::vec2 a, glm::vec2 b, glm::vec2 c, const glm::vec4& color) {
    if (bgfx::getAvailTransientVertexBuffer(3, uiLayout()) < 3) return;
    bgfx::TransientVertexBuffer tvb;
    bgfx::allocTransientVertexBuffer(&tvb, 3, uiLayout());
    auto* v = (UiVertex*)tvb.data;
    const u32 col = pack(color);
    v[0] = { a.x, a.y, 0, col, 0, 0 };
    v[1] = { b.x, b.y, 0, col, 0, 0 };
    v[2] = { c.x, c.y, 0, col, 0, 0 };
    bgfx::setVertexBuffer(0, &tvb);
    bgfx::setTexture(0, m_sampler, m_white);
    bgfx::setState(kState);
    bgfx::submit(m_view, m_program);
}

void UiRenderer::arrow(glm::vec2 p, f32 ang, f32 size, const glm::vec4& fill, const glm::vec4& outline) {
    auto pt = [&](f32 fx, f32 fy, f32 s) {   // fy: nach vorne (oben = -y)
        const f32 cs = std::cos(ang), sn = std::sin(ang);
        return glm::vec2(p.x + (fx * cs - (-fy) * sn) * s, p.y + (fx * sn + (-fy) * cs) * s);
    };
    const f32 o = size * 1.35f;
    triangle(pt(0, 1, o), pt(-0.7f, -0.8f, o), pt(0, -0.35f, o), outline);
    triangle(pt(0, 1, o), pt(0, -0.35f, o), pt(0.7f, -0.8f, o), outline);
    triangle(pt(0, 1, size), pt(-0.7f, -0.8f, size), pt(0, -0.35f, size), fill);
    triangle(pt(0, 1, size), pt(0, -0.35f, size), pt(0.7f, -0.8f, size), fill);
}

} // namespace wg
