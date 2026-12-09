#include <cstdlib>
#include "Clouds.h"
#include "terrain/TerrainTile.h"

#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>
#include <vector>

namespace wg {

Clouds::~Clouds() { release(); }

void Clouds::init() {
    if (bgfx::isValid(m_vb)) return;
    // Gitter: in der Mitte fein, nach außen gröber (Ringe), damit der
    // Horizont weich bleibt und nahe Wolken nicht eckig wirken
    constexpr int N = 96;
    std::vector<WaterVertex> v;
    std::vector<u16> idx;
    v.reserve((N + 1) * (N + 1));
    for (int i = 0; i <= N; ++i)
        for (int j = 0; j <= N; ++j) {
            auto warp = [](f32 t) { return std::copysign(t * t, t); };   // -1..1, innen dichter
            const f32 x = warp(2.f * j / N - 1.f) * kRadius, z = warp(2.f * i / N - 1.f) * kRadius;
            v.push_back({ x, 0.f, z, 0.f, 0.f, 0.f, 0.f });
        }
    for (int i = 0; i < N; ++i)
        for (int j = 0; j < N; ++j) {
            const u16 a = (u16)(i * (N + 1) + j), b = (u16)(a + N + 1);
            idx.insert(idx.end(), { a, b, (u16)(a + 1), (u16)(a + 1), b, (u16)(b + 1) });
        }
    m_vb = bgfx::createVertexBuffer(bgfx::copy(v.data(), (u32)(v.size() * sizeof(WaterVertex))), WaterVertex::layout);
    m_ib = bgfx::createIndexBuffer(bgfx::copy(idx.data(), (u32)(idx.size() * sizeof(u16))));
}

void Clouds::release() {
    if (bgfx::isValid(m_vb)) bgfx::destroy(m_vb);
    if (bgfx::isValid(m_ib)) bgfx::destroy(m_ib);
    m_vb = BGFX_INVALID_HANDLE;
    m_ib = BGFX_INVALID_HANDLE;
}

void Clouds::update(f32 dt, const glm::vec3& camPos, f32 groundY, bool jump) {
    // gemächlicher Westwind mit leichtem Drehen
    m_wind += glm::vec2(9.f, 2.5f) * dt;
    m_wind = glm::mod(m_wind, glm::vec2(9000.f * 64.f));   // Zahlen klein halten (Muster wiederholt sich erst nach 576 km)

    // Wetter: die Bedeckung wechselt gemächlich (einige Minuten fast klar, dann wieder mehr Wolken,
    // die auch mal die Sonne verdecken)
    m_weatherT += dt;
    const f64 t = m_weatherT + 400.0;
    coverage = (f32)std::clamp(0.68 + 0.24 * std::sin(t * 0.0037) + 0.14 * std::sin(t * 0.0113 + 1.3), 0.3, 1.0);

    // Untergrenze sanft der Gegend nachführen (über Minuten, man sieht kein Springen)
    m_base += (m_baseWant - m_base) * std::min(dt * 0.03f, 1.f);
    if (jump) m_base = m_baseWant;

    // Wolken ~2,5 km über dem Boden, mind. 4 km über dem Meer und immer
    // deutlich über der Kamera (die ferne Ansicht beginnt erst bei 2 km)
    const f32 want = std::max({ 4200.f, groundY + 3800.f, camPos.y + 2600.f });
    if (!m_heightSet || jump) { m_height = want; m_heightSet = true; }
    else {
        m_height += (want - m_height) * std::min(dt * 0.15f, 1.f);   // sehr sanft nachführen
        m_height = std::max(m_height, camPos.y + 2400.f);
    }
}

void Clouds::draw(bgfx::ViewId view, bgfx::ProgramHandle program, bgfx::UniformHandle u_cloud,
                  const glm::vec3& camPos) const {
    if (!bgfx::isValid(m_vb) || !bgfx::isValid(program)) return;
    const glm::mat4 m = glm::translate(glm::mat4(1.f), glm::vec3(camPos.x, m_height, camPos.z));
    const float cp[4] = { m_wind.x, m_wind.y, coverage, kRadius };
    bgfx::setUniform(u_cloud, cp);
    bgfx::setTransform(&m[0][0]);
    bgfx::setVertexBuffer(0, m_vb);
    bgfx::setIndexBuffer(m_ib);
    bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_DEPTH_TEST_LESS | BGFX_STATE_BLEND_ALPHA | BGFX_STATE_MSAA);
    bgfx::submit(view, program);
}

void Clouds::setShadeUniforms(bgfx::UniformHandle u_cloud, bgfx::UniformHandle u_cloudSh, f32 time, bool on) const {
    const float cp[4] = { m_wind.x, m_wind.y, coverage, kRadius };
    const float sh[4] = { m_base, on ? 0.36f : 0.f, time, kThick };
    bgfx::setUniform(u_cloud, cp);
    bgfx::setUniform(u_cloudSh, sh);
}

void Clouds::setRegionGround(f32 y, bool jump) {
    m_baseWant = std::max(kBase, y + 1500.f);
    if (jump || !m_baseSet) { m_base = m_baseWant; m_baseSet = true; }
}

f32 Clouds::sunDim() const {
    return 1.f - 0.10f * std::clamp((coverage - 0.45f) / 0.45f, 0.f, 1.f);
}

} // namespace wg
