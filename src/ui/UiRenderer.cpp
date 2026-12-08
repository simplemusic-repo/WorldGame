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
