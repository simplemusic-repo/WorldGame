#pragma once
#include "core/Types.h"

#include <bgfx/bgfx.h>
#include <future>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────
//  LoginGlobe.h  –  Erdkugel aus Blöcken für den Einloggen-Bildschirm
//
//  Würfelkugel: jede Seite ein Raster aus Säulen, Farbe aus der Weltkarte
//  (gleiche Malerei wie Karte und Minikarte), Land erhaben (Berge höher),
//  Meer glatt. Wird im Hintergrund gebaut, sobald die Welt geladen ist;
//  bis dahin eine blaue Kugel. Dreht sich langsam, geneigt wie die Erde.
// ─────────────────────────────────────────────────────────────

namespace wg {

class WorldData;

class LoginGlobe {
public:
    ~LoginGlobe();
    void init();                  // Platzhalter (blaue Kugel)
    // vorgebackene Erde (assets/textures/globe_blocks.bin): sofort beim Start da
    bool loadBaked(const std::string& path);
    // Erde aus den Weltdaten backen und speichern (Werkzeug: WG_BAKEGLOBE=Pfad)
    static bool bakeTo(WorldData* world, const std::string& path);
    [[nodiscard]] bool real() const { return m_real; }
    void build(WorldData* world); // echte Erde im Hintergrund bauen
    void update();                // fertigen Bau hochladen
    void release();
    // in eine eigene 3D-Ansicht zeichnen (Bildschirmmitte, Radius in Pixeln)
    void draw(bgfx::ViewId view, bgfx::ProgramHandle prog, u32 sw, u32 sh, f32 cx, f32 cy, f32 radiusPx, f32 time,
              bgfx::UniformHandle uLightDir, bgfx::UniformHandle uLightColor, bgfx::UniformHandle uCamPos,
              bgfx::UniformHandle uShadow, bgfx::UniformHandle uCloudSh) const;

private:
    struct Mesh { std::vector<u8> verts; std::vector<u32> idx; std::vector<u32> tex; u32 texW = 0, texH = 0; };
    static Mesh makeMesh(const std::vector<u32>& colors, const std::vector<f32>& lift, int N);
    static void computeCells(WorldData* world, std::vector<u32>& col, std::vector<f32>& lift);
    void upload(Mesh&& m);
    bgfx::VertexBufferHandle m_vb = BGFX_INVALID_HANDLE;
    bgfx::IndexBufferHandle  m_ib = BGFX_INVALID_HANDLE;
    bgfx::TextureHandle      m_tex = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle      m_sampler = BGFX_INVALID_HANDLE;
    std::future<Mesh> m_job;
    bool m_real = false;
};

} // namespace wg
