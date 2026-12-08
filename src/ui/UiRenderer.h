#pragma once
#include "core/Types.h"

#include <bgfx/bgfx.h>
#include <glm/glm.hpp>

// ─────────────────────────────────────────────────────────────
//  UiRenderer.h  –  einfache 2D-Oberfläche (Karten, Markierungen)
//  Koordinaten in Bildschirm-Pixeln, (0,0) = oben links.
// ─────────────────────────────────────────────────────────────

namespace wg {

class UiRenderer {
public:
    void init();
    void shutdown();

    void begin(bgfx::ViewId view, u32 width, u32 height);

    // Rechteck mit Textur (uv0 → uv1); ohne Textur: einfarbig
    void rect(f32 x, f32 y, f32 w, f32 h, const glm::vec4& color,
              bgfx::TextureHandle tex = BGFX_INVALID_HANDLE,
              glm::vec2 uv0 = { 0, 0 }, glm::vec2 uv1 = { 1, 1 });
    // Rechteck mit eigenem Programm und bis zu zwei Texturen (Stufe 0 und 1)
    void rectCustom(f32 x, f32 y, f32 w, f32 h, const glm::vec4& color, glm::vec2 uv0, glm::vec2 uv1,
                    bgfx::ProgramHandle program, bgfx::TextureHandle tex0,
                    bgfx::UniformHandle sampler1 = BGFX_INVALID_HANDLE,
                    bgfx::TextureHandle tex1 = BGFX_INVALID_HANDLE);
    void triangle(glm::vec2 a, glm::vec2 b, glm::vec2 c, const glm::vec4& color);

    // Pfeil (Spielerposition), zeigt in Richtung angleRad (0 = nach oben/Norden, im Uhrzeigersinn)
    void arrow(glm::vec2 pos, f32 angleRad, f32 size, const glm::vec4& fill, const glm::vec4& outline);

private:
    bgfx::ViewId        m_view = 0;
    bgfx::ProgramHandle m_program = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle m_sampler = BGFX_INVALID_HANDLE;
    bgfx::TextureHandle m_white = BGFX_INVALID_HANDLE;
};

} // namespace wg
