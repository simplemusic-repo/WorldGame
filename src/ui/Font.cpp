#include "Font.h"
#include "UiRenderer.h"
#include "core/Log.h"
#include "renderer/Shaders.h"

#include <algorithm>
#include <cstdio>
#include <vector>

#define STB_TRUETYPE_IMPLEMENTATION
#include <stb_truetype.h>

namespace wg {

namespace {

// UTF-8 → Unicode-Codepunkte
std::vector<u32> decode(const std::string& s) {
    std::vector<u32> out;
    for (size_t i = 0; i < s.size();) {
        const u8 c = (u8)s[i];
        u32 cp = 0; int n = 0;
        if (c < 0x80)              { cp = c; n = 1; }
        else if ((c >> 5) == 0x6)  { cp = c & 0x1F; n = 2; }
        else if ((c >> 4) == 0xE)  { cp = c & 0x0F; n = 3; }
        else if ((c >> 3) == 0x1E) { cp = c & 0x07; n = 4; }
        else { ++i; continue; }
        for (int k = 1; k < n && i + k < s.size(); ++k) cp = (cp << 6) | ((u8)s[i + k] & 0x3F);
        out.push_back(cp);
        i += (size_t)n;
    }
    return out;
}

constexpr int kAtlas = 1024;

} // namespace

Font::~Font() { release(); }

void Font::release() {
    if (bgfx::isValid(m_tex)) bgfx::destroy(m_tex);
    if (bgfx::isValid(m_program)) bgfx::destroy(m_program);
    if (bgfx::isValid(u_outline)) bgfx::destroy(u_outline);
    if (bgfx::isValid(u_params)) bgfx::destroy(u_params);
    m_tex = BGFX_INVALID_HANDLE; m_program = BGFX_INVALID_HANDLE;
    u_outline = BGFX_INVALID_HANDLE; u_params = BGFX_INVALID_HANDLE;
    m_glyphs.clear();
}

bool Font::load(const std::string& path, f32 bakePx) {
    release();
    std::vector<u8> ttf;
    if (FILE* f = std::fopen(path.c_str(), "rb")) {
        std::fseek(f, 0, SEEK_END);
        ttf.resize((size_t)std::max(std::ftell(f), 0L));
        std::fseek(f, 0, SEEK_SET);
        if (std::fread(ttf.data(), 1, ttf.size(), f) != ttf.size()) ttf.clear();
        std::fclose(f);
    }
    stbtt_fontinfo info;
    if (ttf.empty() || !stbtt_InitFont(&info, ttf.data(), stbtt_GetFontOffsetForIndex(ttf.data(), 0))) {
        WG_LOG_WARN("Schrift fehlt: %s", path.c_str());
        return false;
    }
    m_bakePx = bakePx;
    const f32 scale = stbtt_ScaleForPixelHeight(&info, bakePx);
    int asc, desc, gap;
    stbtt_GetFontVMetrics(&info, &asc, &desc, &gap);
    m_ascent = asc * scale;
    m_lineScale = (asc - desc + gap) * scale / bakePx;

    constexpr int pad = 8;
    constexpr u8 onEdge = 128;
    const f32 distScale = 128.f / pad;   // Abstand pro Pixel
    m_distPerPx = distScale / 255.f;

    std::vector<u32> cps;
    for (u32 c = 32; c < 127; ++c) cps.push_back(c);
    for (u32 c : { 0xC4u, 0xD6u, 0xDCu, 0xE4u, 0xF6u, 0xFCu, 0xDFu, 0xB7u, 0x2013u, 0x2026u, 0xB0u, 0xA9u, 0x201Eu, 0x201Cu }) cps.push_back(c);   // … ©

    std::vector<u8> atlas((size_t)kAtlas * kAtlas, 0);
    int px = 2, py = 2, rowH = 0;
    for (u32 cp : cps) {
        int w = 0, h = 0, xo = 0, yo = 0;
        u8* sdf = stbtt_GetCodepointSDF(&info, scale, (int)cp, pad, onEdge, distScale, &w, &h, &xo, &yo);
        int adv, lsb;
        stbtt_GetCodepointHMetrics(&info, (int)cp, &adv, &lsb);
        Glyph g{};
        g.advance = adv * scale;
        if (sdf) {
            if (px + w + 2 > kAtlas) { px = 2; py += rowH + 2; rowH = 0; }
            if (py + h + 2 > kAtlas) { stbtt_FreeSDF(sdf, nullptr); break; }
            for (int y = 0; y < h; ++y)
                std::copy(sdf + y * w, sdf + y * w + w, atlas.begin() + (size_t)(py + y) * kAtlas + px);
            g.u0 = (f32)px / kAtlas; g.v0 = (f32)py / kAtlas;
            g.u1 = (f32)(px + w) / kAtlas; g.v1 = (f32)(py + h) / kAtlas;
            g.xoff = (f32)xo; g.yoff = (f32)yo; g.w = (f32)w; g.h = (f32)h;
            px += w + 2; rowH = std::max(rowH, h);
            stbtt_FreeSDF(sdf, nullptr);
        }
        m_glyphs[cp] = g;
    }
    m_tex = bgfx::createTexture2D(kAtlas, kAtlas, false, 1, bgfx::TextureFormat::R8,
                                  BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP,
                                  bgfx::copy(atlas.data(), (u32)atlas.size()));
    m_program = createTextProgram();
    u_outline = bgfx::createUniform("u_textOutline", bgfx::UniformType::Vec4);
    u_params  = bgfx::createUniform("u_textParams",  bgfx::UniformType::Vec4);
    return true;
}

f32 Font::measure(const std::string& s, f32 px) const {
    const f32 k = px / m_bakePx;
    f32 w = 0.f;
    for (u32 cp : decode(s)) {
        auto it = m_glyphs.find(cp);
        if (it != m_glyphs.end()) w += it->second.advance * k;
    }
    return w;
}

void Font::draw(UiRenderer& ui, f32 x, f32 y, f32 px, const std::string& s, const TextStyle& st) const {
    if (!valid()) return;
    const f32 k = px / m_bakePx;
    std::vector<glm::vec4> rects, uvs;
    f32 pen = x;
    const f32 base = y + m_ascent * k;
    for (u32 cp : decode(s)) {
        auto it = m_glyphs.find(cp);
        if (it == m_glyphs.end()) continue;
        const Glyph& g = it->second;
        if (g.w > 0) {
            rects.push_back({ pen + g.xoff * k, base + g.yoff * k, g.w * k, g.h * k });
            uvs.push_back({ g.u0, g.v0, g.u1, g.v1 });
        }
        pen += g.advance * k;
    }
    // Kantenweichheit: etwa ein Bildschirmpixel
    const f32 soft = std::clamp(m_distPerPx / std::max(k, 0.05f) * 0.7f, 0.01f, 0.25f);
    if (st.shadowOffset != glm::vec2(0.f)) {
        std::vector<glm::vec4> sr(rects);
        for (auto& r : sr) { r.x += st.shadowOffset.x; r.y += st.shadowOffset.y; }
        const float o[4] = { st.shadow.r, st.shadow.g, st.shadow.b, st.shadow.a };
        const float p[4] = { st.outlineWidth, soft * 2.5f, 0, 0 };
        bgfx::setUniform(u_outline, o);
        bgfx::setUniform(u_params, p);
        ui.batch(sr.data(), uvs.data(), (u32)sr.size(),
                 { st.shadow.r, st.shadow.g, st.shadow.b, st.shadow.a * st.color.a }, m_tex, m_program);
    }
    const float o[4] = { st.outline.r, st.outline.g, st.outline.b, st.outline.a };
    const float p[4] = { st.outlineWidth, soft, 0, 0 };
    bgfx::setUniform(u_outline, o);
    bgfx::setUniform(u_params, p);
    ui.batch(rects.data(), uvs.data(), (u32)rects.size(), st.color, m_tex, m_program);
}

void Font::drawCentered(UiRenderer& ui, f32 cx, f32 cy, f32 px, const std::string& s, const TextStyle& st) const {
    const f32 w = measure(s, px);
    // optische Mitte: Großbuchstaben (≈ 0,7 × px hoch) sitzen mittig auf cy
    draw(ui, cx - w * 0.5f, cy + px * 0.35f - m_ascent * px / m_bakePx, px, s, st);
}

} // namespace wg
