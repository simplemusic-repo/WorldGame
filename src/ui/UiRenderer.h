#pragma once
#include <vector>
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
    // Beliebiges Viereck (Ecken im Uhrzeigersinn ab oben links), optional eigenes Programm
    // viele einfarbige Vierecke auf einmal (je 4 Ecken im Umlauf, Farbe je Viereck) – z. B. Straßen auf der Karte
    void polys(const std::vector<glm::vec2>& corners, const std::vector<glm::vec4>& colors);
    void quad(const glm::vec2 pos[4], const glm::vec2 uv[4], const glm::vec4& color,
              bgfx::TextureHandle tex, bgfx::ProgramHandle program = BGFX_INVALID_HANDLE);
    // Gedrehtes Bild um seinen Mittelpunkt
    void image(glm::vec2 center, glm::vec2 size, f32 angle, bgfx::TextureHandle tex, const glm::vec4& color);
    // 9-Teile-Bild: Ecken bleiben unverzerrt, Kanten/Mitte werden gedehnt
    // texBorder = Randbreite in Texturpixeln, texSize = Texturgröße, border = Randbreite am Bildschirm
    void nineSlice(f32 x, f32 y, f32 w, f32 h, bgfx::TextureHandle tex, glm::vec2 texSize,
                   f32 texBorder, f32 border, const glm::vec4& color);
    // Viele Rechtecke mit einer Textur und eigenem Programm auf einmal (z. B. Schrift)
    // je Eintrag: rect = x, y, w, h; uv = u0, v0, u1, v1
    void batch(const glm::vec4* rects, const glm::vec4* uvs, u32 count, const glm::vec4& color,
               bgfx::TextureHandle tex, bgfx::ProgramHandle program);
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
