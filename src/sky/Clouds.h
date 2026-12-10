#pragma once
#include "core/Types.h"

#include <bgfx/bgfx.h>
#include <glm/glm.hpp>

// ─────────────────────────────────────────────────────────────
//  Clouds.h  –  zarte Wolkenschicht hoch über der Landschaft
//
//  Ein flaches Gitter wird mit der Kamera mitgeführt; das Wolkenmuster
//  selbst entsteht im Shader (fs_cloud.sc) aus der Weltposition und
//  zieht langsam mit dem Wind. Die Höhe der Schicht folgt dem Gelände
//  nur ganz gemächlich (nie ein Sprung).
// ─────────────────────────────────────────────────────────────

namespace wg {

class Clouds {
public:
    static constexpr f32 kRadius = 150000.f;   // m, Ausdehnung der Schicht
    // Wolken mit Volumen: Untergrenze ~1.800 m echte Höhe (×1,5 Überhöhung), gut 500 m dick
    static constexpr f32 kBase = 2700.f, kThick = 800.f;

    ~Clouds();
    void init();
    void release();

    // groundY: Bodenhöhe unter der Kamera (lokale Einheiten); jump = sofort setzen
    void update(f32 dt, const glm::vec3& camPos, f32 groundY, bool jump = false);
    void draw(bgfx::ViewId view, bgfx::ProgramHandle program, bgfx::UniformHandle u_cloud,
              const glm::vec3& camPos) const;

    f32 coverage = 0.55f;   // 0 = klar … 1 = stark bewölkt (wechselt langsam: Wetter)

    // Werte für die Wolkenschatten am Boden (u_cloud, u_cloudSh) – vor den Blöcken setzen
    void setShadeUniforms(bgfx::UniformHandle u_cloud, bgfx::UniformHandle u_cloudSh, f32 time, bool on) const;
    // Dämpfung des Sonnenlichts durch die Bewölkung (1 = klar)
    f32 sunDim() const;
    // Wolken und Gelände: auf der Wetterseite von Bergen stauen sich Wolken, im Lee lösen sie sich auf.
    // Karte 64 × 64 km um die Kamera (1 km je Bildpunkt), neu berechnet, wenn man sich weit entfernt
    void updateOro(class WorldData& world, const struct WorldOrigin& origin, const glm::vec3& camPos);
    static void bindOro();   // vor jedem Zeichnen mit Wolken-Shader (Stufe 12)
    // mittlere Bodenhöhe der Gegend (Welt-y): die Wolken liegen über ihr statt fest auf 2.700 m
    // (sonst stecken sie auf Hochebenen im Boden und verschwinden beim Näherkommen)
    void setRegionGround(f32 y, bool jump = false);
    f32  base() const { return m_base; }

private:
    bgfx::VertexBufferHandle m_vb = BGFX_INVALID_HANDLE;
    bgfx::IndexBufferHandle  m_ib = BGFX_INVALID_HANDLE;
    glm::vec2 m_wind{ 0.f };      // aufsummierter Windversatz (m)
    f32  m_height = 4200.f;       // Höhe der Schicht (lokale Einheiten)
    bool m_heightSet = false;
    f32  m_base = kBase, m_baseWant = kBase;
    bool m_baseSet = false;
    f64  m_weatherT = 0.0;       // Uhr des Wetters (s)
};

} // namespace wg
