#pragma once
#include "core/Types.h"

#include <bgfx/bgfx.h>
#include <glm/glm.hpp>
#include <string>
#include <unordered_map>

// ─────────────────────────────────────────────────────────────
//  Font.h  –  Schrift aus einer TTF-Datei als Abstandsfeld (SDF)
//  → in jeder Größe scharf, mit weicher Kontur. Text in UTF-8
//  (Umlaute und ß werden unterstützt).
// ─────────────────────────────────────────────────────────────

namespace wg {

class UiRenderer;

struct TextStyle {
    glm::vec4 color   { 1, 1, 1, 1 };
    glm::vec4 outline { 0, 0, 0, 0.9f };   // a = Deckkraft (0 = keine Kontur)
    f32 outlineWidth = 0.12f;              // 0 … 0.4
    glm::vec2 shadowOffset { 0, 0 };       // Pixel; (0,0) = kein Schatten
    glm::vec4 shadow { 0, 0, 0, 0.45f };
};

class Font {
public:
    ~Font();
    bool load(const std::string& ttfPath, f32 bakePx = 56.f);
    void release();
    [[nodiscard]] bool valid() const { return bgfx::isValid(m_tex); }

    [[nodiscard]] f32 measure(const std::string& utf8, f32 px) const;
    // y = Oberkante der Zeile
    void draw(UiRenderer& ui, f32 x, f32 y, f32 px, const std::string& utf8, const TextStyle& st) const;
    void drawCentered(UiRenderer& ui, f32 cx, f32 cy, f32 px, const std::string& utf8, const TextStyle& st) const;
    [[nodiscard]] f32 lineHeight(f32 px) const { return px * m_lineScale; }

private:
    struct Glyph { f32 u0, v0, u1, v1; f32 xoff, yoff, w, h, advance; };   // Maße in Bake-Pixeln
    bgfx::TextureHandle m_tex = BGFX_INVALID_HANDLE;
    bgfx::ProgramHandle m_program = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle u_outline = BGFX_INVALID_HANDLE, u_params = BGFX_INVALID_HANDLE;
    std::unordered_map<u32, Glyph> m_glyphs;
    f32 m_bakePx = 56.f, m_ascent = 0.f, m_lineScale = 1.2f;
    f32 m_distPerPx = 0.f;   // Abstandsfeld: Änderung pro Bake-Pixel (0..1)
};

} // namespace wg
