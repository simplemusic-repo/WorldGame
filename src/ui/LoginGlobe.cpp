#include "ui/LoginGlobe.h"
#include "ui/WorldMap.h"
#include "world/WorldData.h"
#include "character/BlockFigure.h"   // FigVertex: gleiche Vertexform und derselbe Shader wie die Figuren
#include "renderer/Shaders.h"
#include "sky/Clouds.h"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdio>

namespace wg {

namespace {

constexpr int kN = 64;           // Säulen je Würfelseite und Richtung
constexpr f32 kStep = 0.0065f;   // Höhenstufe (Kugelradius 1) – blockig wie die Welt

// Würfelseiten: Normale, u-, v-Achse
const glm::vec3 kFace[6][3] = {
    { { 1, 0, 0 }, { 0, 0, -1 }, { 0, 1, 0 } }, { { -1, 0, 0 }, { 0, 0, 1 }, { 0, 1, 0 } },
    { { 0, 1, 0 }, { 1, 0, 0 }, { 0, 0, -1 } }, { { 0, -1, 0 }, { 1, 0, 0 }, { 0, 0, 1 } },
    { { 0, 0, 1 }, { 1, 0, 0 }, { 0, 1, 0 } },  { { 0, 0, -1 }, { -1, 0, 0 }, { 0, 1, 0 } },
};

// Punkt auf der Würfelseite → Richtung (gleichwinklig verteilt: Zellen überall etwa gleich groß)
glm::vec3 cubeDir(int f, f32 a, f32 b) {
    const f32 ta = std::tan(a * 0.78539816f), tb = std::tan(b * 0.78539816f);
    return glm::normalize(kFace[f][0] + kFace[f][1] * ta + kFace[f][2] * tb);
}
// Richtung → Breite/Länge (y = Nordpol, von oben gesehen dreht die Erde gegen den Uhrzeigersinn)
void dirLatLon(const glm::vec3& d, f64& lat, f64& lon) {
    lat = std::asin(std::clamp((f64)d.y, -1.0, 1.0)) * 57.29577951308232;
    lon = std::atan2(-(f64)d.z, (f64)d.x) * 57.29577951308232;
}

} // namespace

LoginGlobe::~LoginGlobe() { release(); }

void LoginGlobe::release() {
    if (m_job.valid()) m_job.wait();
    if (bgfx::isValid(m_vb)) bgfx::destroy(m_vb);
    if (bgfx::isValid(m_ib)) bgfx::destroy(m_ib);
    if (bgfx::isValid(m_tex)) bgfx::destroy(m_tex);
    if (bgfx::isValid(m_sampler)) bgfx::destroy(m_sampler);
    m_vb = BGFX_INVALID_HANDLE; m_ib = BGFX_INVALID_HANDLE; m_tex = BGFX_INVALID_HANDLE; m_sampler = BGFX_INVALID_HANDLE;
}

LoginGlobe::Mesh LoginGlobe::makeMesh(const std::vector<u32>& colors, const std::vector<f32>& lift, int N) {
    Mesh m;
    const int cells = 6 * N * N;
    m.texW = (u32)std::ceil(std::sqrt((f64)cells));
    m.texH = (u32)((cells + (int)m.texW - 1) / (int)m.texW);
    m.tex.assign((size_t)m.texW * m.texH, 0xFF804020u);
    std::vector<FigVertex> v;
    v.reserve((size_t)cells * 8);
    auto quad = [&](const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, const glm::vec3& p3, const glm::vec3& n, const glm::vec2& uv) {
        const u32 base = (u32)v.size();
        for (const glm::vec3& p : { p0, p1, p2, p3 }) v.push_back({ p.x, p.y, p.z, n.x, n.y, n.z, uv.x, uv.y });
        for (u32 k : { 0u, 1u, 2u, 0u, 2u, 3u }) m.idx.push_back(base + k);
    };
    for (int f = 0; f < 6; ++f)
        for (int j = 0; j < N; ++j)
            for (int i = 0; i < N; ++i) {
                const int k = (f * N + j) * N + i;
                m.tex[(size_t)k] = colors[(size_t)k];
                const glm::vec2 uv(((f32)(k % (int)m.texW) + 0.5f) / (f32)m.texW, ((f32)(k / (int)m.texW) + 0.5f) / (f32)m.texH);
                const f32 a0 = -1.f + 2.f * (f32)i / (f32)N, a1 = -1.f + 2.f * (f32)(i + 1) / (f32)N;
                const f32 b0 = -1.f + 2.f * (f32)j / (f32)N, b1 = -1.f + 2.f * (f32)(j + 1) / (f32)N;
                const glm::vec3 c[4] = { cubeDir(f, a0, b0), cubeDir(f, a1, b0), cubeDir(f, a1, b1), cubeDir(f, a0, b1) };
                const glm::vec3 mid = glm::normalize(c[0] + c[1] + c[2] + c[3]);
                const f32 r = 1.f + lift[(size_t)k];
                // oben (Umlauf nach außen gerichtet)
                glm::vec3 t[4];
                for (int q = 0; q < 4; ++q) t[q] = c[q] * r;
                const glm::vec3 nTop = glm::normalize(glm::cross(t[1] - t[0], t[3] - t[0]));
                if (glm::dot(nTop, mid) >= 0.f) quad(t[0], t[1], t[2], t[3], mid, uv);
                else quad(t[0], t[3], t[2], t[1], mid, uv);
                // Seiten bis zum Meeresspiegel (nur, wo Land aufragt)
                if (lift[(size_t)k] > 1e-4f)
                    for (int e = 0; e < 4; ++e) {
                        const glm::vec3 lo0 = c[e] * 0.995f, lo1 = c[(e + 1) % 4] * 0.995f, hi0 = t[e], hi1 = t[(e + 1) % 4];
                        glm::vec3 n = glm::normalize((c[e] + c[(e + 1) % 4]) * 0.5f - mid * glm::dot((c[e] + c[(e + 1) % 4]) * 0.5f, mid));
                        const glm::vec3 fn = glm::cross(hi1 - hi0, lo0 - hi0);
                        if (glm::dot(fn, n) >= 0.f) quad(hi0, hi1, lo1, lo0, n, uv);
                        else quad(hi0, lo0, lo1, hi1, n, uv);
                    }
            }
    m.verts.resize(v.size() * sizeof(FigVertex));
    std::memcpy(m.verts.data(), v.data(), m.verts.size());
    return m;
}

void LoginGlobe::upload(Mesh&& m) {
    if (m.verts.empty()) return;
    if (bgfx::isValid(m_vb)) bgfx::destroy(m_vb);
    if (bgfx::isValid(m_ib)) bgfx::destroy(m_ib);
    if (bgfx::isValid(m_tex)) bgfx::destroy(m_tex);
    m_vb = bgfx::createVertexBuffer(bgfx::copy(m.verts.data(), (u32)m.verts.size()), FigVertex::layout);
    m_ib = bgfx::createIndexBuffer(bgfx::copy(m.idx.data(), (u32)(m.idx.size() * sizeof(u32))), BGFX_BUFFER_INDEX32);
    m_tex = bgfx::createTexture2D((u16)m.texW, (u16)m.texH, false, 1, bgfx::TextureFormat::RGBA8,
                                  BGFX_SAMPLER_POINT | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP,
                                  bgfx::copy(m.tex.data(), (u32)(m.tex.size() * 4)));
    if (!bgfx::isValid(m_sampler)) m_sampler = bgfx::createUniform("s_skin", bgfx::UniformType::Sampler);
}

void LoginGlobe::init() {
    // Platzhalter, bis die Welt da ist: Meer mit leichter Unruhe
    const int cells = 6 * kN * kN;
    std::vector<u32> col((size_t)cells);
    for (int k = 0; k < cells; ++k) {
        const u32 h = (u32)k * 2654435761u;
        const int d = (int)((h >> 24) & 15);
        col[(size_t)k] = 0xFF000000u | ((u32)(150 + d) << 16) | ((u32)(96 + d) << 8) | (u32)(38 + d / 2);   // ABGR: blau
    }
    upload(makeMesh(col, std::vector<f32>((size_t)cells, 0.f), kN));
}

void LoginGlobe::computeCells(WorldData* world, std::vector<u32>& col, std::vector<f32>& lift) {
    const u32 W = 512, H = 256;   // reicht für 64 Säulen je Würfelseite
    const std::vector<u32> img = WorldMap::paintWorld(world, W, H);
    const int cells = 6 * kN * kN;
    col.assign((size_t)cells, 0xFF808080u);
    lift.assign((size_t)cells, 0.f);
    const f64 cd = world->info().cellDeg;
    for (int f = 0; f < 6; ++f)
        for (int j = 0; j < kN; ++j)
            for (int i = 0; i < kN; ++i) {
                const int k = (f * kN + j) * kN + i;
                const f32 a = -1.f + 2.f * ((f32)i + 0.5f) / (f32)kN, b = -1.f + 2.f * ((f32)j + 0.5f) / (f32)kN;
                f64 lat, lon;
                dirLatLon(cubeDir(f, a, b), lat, lon);
                const u32 px = std::min<u32>(W - 1, (u32)((lon + 180.0) / 360.0 * W));
                const u32 py = std::min<u32>(H - 1, (u32)((90.0 - lat) / 180.0 * H));
                if (!img.empty()) col[(size_t)k] = img[(size_t)py * W + px] | 0xFF000000u;
                f32 h = 0.f; bool water = false;
                world->sample((i64)((90.0 - lat) / cd), (i64)((lon + 180.0) / cd), h, water);
                if (!water && h > 0.f) {   // Land erhaben, Berge in Stufen höher
                    const f32 e = kStep + std::min(h, 7000.f) / 7000.f * 0.055f;
                    lift[(size_t)k] = std::round(e / kStep) * kStep;
                }
            }
}

bool LoginGlobe::bakeTo(WorldData* world, const std::string& path) {
    if (!world) return false;
    std::vector<u32> col; std::vector<f32> lift;
    computeCells(world, col, lift);
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    const u32 n = kN;
    std::fwrite("WGGL", 1, 4, f);
    std::fwrite(&n, 4, 1, f);
    std::fwrite(col.data(), 4, col.size(), f);
    for (f32 l : lift) { const u8 st = (u8)std::lround(l / kStep); std::fwrite(&st, 1, 1, f); }
    std::fclose(f);
    return true;
}

bool LoginGlobe::loadBaked(const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    char magic[4] = {}; u32 n = 0;
    bool ok = std::fread(magic, 1, 4, f) == 4 && std::memcmp(magic, "WGGL", 4) == 0 && std::fread(&n, 4, 1, f) == 1 && n == (u32)kN;
    const int cells = 6 * kN * kN;
    std::vector<u32> col((size_t)cells);
    std::vector<u8> st((size_t)cells);
    ok = ok && std::fread(col.data(), 4, col.size(), f) == col.size() && std::fread(st.data(), 1, st.size(), f) == st.size();
    std::fclose(f);
    if (!ok) return false;
    std::vector<f32> lift((size_t)cells);
    for (int k = 0; k < cells; ++k) lift[(size_t)k] = (f32)st[(size_t)k] * kStep;
    upload(makeMesh(col, lift, kN));
    m_real = true;
    return true;
}

void LoginGlobe::build(WorldData* world) {
    if (!world || m_real || m_job.valid()) return;
    m_job = std::async(std::launch::async, [world] {
        std::vector<u32> col; std::vector<f32> lift;
        computeCells(world, col, lift);
        return makeMesh(col, lift, kN);
    });
}

void LoginGlobe::update() {
    if (m_job.valid() && m_job.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        upload(m_job.get());
        m_real = true;

    }
}

void LoginGlobe::draw(bgfx::ViewId view, bgfx::ProgramHandle prog, u32 sw, u32 sh, f32 cx, f32 cy, f32 radiusPx, f32 time,
                      bgfx::UniformHandle uLightDir, bgfx::UniformHandle uLightColor, bgfx::UniformHandle uCamPos,
                      bgfx::UniformHandle uShadow, bgfx::UniformHandle uCloudSh) const {
    if (!bgfx::isValid(m_vb) || !bgfx::isValid(prog)) return;
    // quadratische Ansicht um die Kugel (etwas Rand für die Berge), auf den Bildschirm beschnitten
    const f32 S = radiusPx * 2.f * 1.15f;
    f32 x0 = cx - S * 0.5f, y0 = cy - S * 0.5f;
    const f32 x1 = std::min(x0 + S, (f32)sw), y1 = std::min(y0 + S, (f32)sh);
    // Projektion so verschieben, dass die Kugel auch bei beschnittener Ansicht an derselben Stelle bleibt
    const f32 vx0 = std::max(x0, 0.f), vy0 = std::max(y0, 0.f);
    if (x1 <= vx0 + 1.f || y1 <= vy0 + 1.f) return;
    bgfx::setViewRect(view, (u16)vx0, (u16)vy0, (u16)(x1 - vx0), (u16)(y1 - vy0));
    bgfx::setViewClear(view, BGFX_CLEAR_DEPTH, 0, 1.f, 0);
    bgfx::setViewMode(view, bgfx::ViewMode::Sequential);
    const f32 dist = 1.15f / std::tan(glm::radians(15.f));
    const glm::mat4 vm = glm::lookAt(glm::vec3(0.f, 0.f, dist), glm::vec3(0.f), glm::vec3(0, 1, 0));
    // Ausschnitt der vollen quadratischen Frustum-Fläche (für den Rand des Bildschirms)
    const f32 t = std::tan(glm::radians(15.f)) * 0.1f;   // halbe Höhe auf der Nahebene (near = 0,1)
    const f32 l = -t + 2.f * t * (vx0 - x0) / S, r = -t + 2.f * t * (x1 - x0) / S;
    const f32 top = t - 2.f * t * (vy0 - y0) / S, bot = t - 2.f * t * (y1 - y0) / S;
    const bool hd = bgfx::getCaps()->homogeneousDepth;
    const glm::mat4 pm = hd ? glm::frustumRH_NO(l, r, bot, top, 0.1f, 20.f) : glm::frustumRH_ZO(l, r, bot, top, 0.1f, 20.f);
    bgfx::setViewTransform(view, &vm[0][0], &pm[0][0]);
    bgfx::touch(view);
    // Erde geneigt (23,4°), dreht sich langsam von West nach Ost; Start mit Europa vorn
    const glm::mat4 w = glm::rotate(glm::mat4(1.f), 0.41f, glm::vec3(1, 0, 0))
                      * glm::rotate(glm::mat4(1.f), -1.75f + time * 0.06f, glm::vec3(0, 1, 0));
    const float ld[4] = { -0.62f, -0.30f, -0.72f, 0.f };   // Sonne vorn links oben
    const float lc[4] = { 1.06f, 1.0f, 0.94f, 0.42f };
    const float cp[4] = { 0.f, 0.f, dist, 0.f };
    const float noShadow[4] = { 0.f, 1.f / 2048.f, 0.f, 0.f };
    const float noCloud[4] = { 0.f, 0.f, 0.f, 0.f };
    bgfx::setUniform(uLightDir, ld);
    bgfx::setUniform(uLightColor, lc);
    bgfx::setUniform(uCamPos, cp);
    bgfx::setUniform(uShadow, noShadow);
    bgfx::setUniform(uCloudSh, noCloud);
    bgfx::setTransform(&w[0][0]);
    bgfx::setVertexBuffer(0, m_vb);
    bgfx::setIndexBuffer(m_ib);
    bgfx::setTexture(0, m_sampler, m_tex);
    bindShadowTexture();
    Clouds::bindOro();
    bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS
                   | BGFX_STATE_MSAA);
    bgfx::submit(view, prog);
}

} // namespace wg
