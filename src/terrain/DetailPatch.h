#pragma once
#include "TerrainTile.h"
#include "core/Types.h"

#include <bgfx/bgfx.h>
#include <glm/glm.hpp>
#include <future>
#include <vector>

// ─────────────────────────────────────────────────────────────
//  DetailPatch.h  –  feiner Boden rund um die Spielfigur
//
//  Die Weltdaten haben nur alle ~1,8 km einen Höhenwert. Nahe der
//  Figur legt dieses Netz (5 m Maschen) kleine natürliche Wellen,
//  Mulden und Buckel darüber. Das Muster hängt nur von der Position
//  ab: derselbe Ort sieht immer gleich aus und kostet 0 Byte.
//  Zum Rand hin blendet es exakt in das grobe Gelände über; das
//  grobe Gelände wird darunter im Shader ausgespart (u_holeRect).
// ─────────────────────────────────────────────────────────────

namespace wg {

class WorldData;

// Gradientenrauschen (ca. -0.7 … 0.7), deterministisch
f32 gradientNoise(f64 x, f64 y);
// wie wg_noise / wg_meadowBare / wg_rockPeek im Shader (große kahle Stellen in Wiesen)
f32 shaderNoise(f32 x, f32 y);
f32 meadowBareAt(f32 x, f32 z);
f32 pathAt(f32 x, f32 z);   // Trampelpfade (wie wg_path im Boden-Shader)
f32 forestGrassAt(f32 x, f32 z);   // Grasinseln im Wald (wie im Boden-Shader)
f32 rockPeekAt(f32 x, f32 z);
// Weich interpolierte Bodenhöhe in Metern (Catmull-Rom, unter Wasser abgesenkt)
f32 smoothHeightAt(WorldData& world, f64 lat, f64 lon);

// Natürliche Unebenheit in Metern (0 … ~9), nur von der Position abhängig
f32 groundDetail(f64 x, f64 z);
// dieselben Bodenwellen an einem Ort der Erde (Meter, ≥ 0)
f32 groundDetailAt(f64 lat, f64 lon);
// wie oben, aber unter Wasser mit der Tiefe auslaufend (smoothM = weiche Höhe in Metern)
f32 groundBumpsAt(WorldData& world, f64 lat, f64 lon, f32 smoothM);
// großes Relief allein (Hügel, Felsbänder; Meter, unter Wasser auslaufend)
f32 largeBumpsAt(WorldData& world, f64 lat, f64 lon, f32 smoothM);
// Oberfläche des mittleren Bodenrings (Welt-y): glatter Untergrund + großes Relief
f32 midSurface(WorldData& world, const WorldOrigin& o, f32 x, f32 z);
// dieselbe Oberfläche, wie das 24-m-Dreiecksnetz des mittleren Rings sie zeigt (Rand des feinen Bodens)
f32 midLattice(WorldData& world, const WorldOrigin& o, f32 x, f32 z);
// Bodenhöhe (Welt-y) mit glattem Untergrund + Unebenheiten; weight 0 = Oberfläche des mittleren Rings
f32 detailedHeight(WorldData& world, const WorldOrigin& o, f32 x, f32 z, f32 weight, bool* water);

// Kleine Tümpel (selten, auf ebenen Wiesen/in Wäldern): Mitte, Radius, Wasserspiegel
struct Pond { bool ok = false; f32 cx = 0.f, cz = 0.f, R = 0.f, waterY = 0.f, ph = 0.f; };
Pond pondInCell(WorldData& world, const WorldOrigin& o, i32 gx, i32 gz);
f32  pondShape(const Pond& p, f32 x, f32 z);          // 0 außen … 1 Mitte
bool pondAt(WorldData& world, const WorldOrigin& o, f32 x, f32 z, Pond* out = nullptr);

// Bodenfarbe mit natürlichen Farbflecken (RGB 0..255)
glm::vec3 groundTint(f64 x, f64 z, const glm::vec3& base);

class DetailPatch {
public:
    // fein: 3,3 m Maschen um die Figur (±400 m) mit allen kleinen Buckeln;
    // mittel: 24 m Maschen bis ±2,4 km mit dem großen Relief (Hügel, Felsbänder),
    // damit die Landschaft auch in der Ferne gewölbt ist (darunter die groben Kacheln)
    static constexpr i32 kQuads   = 240;   // (kQuads+1)² < 65536 (16-Bit-Indizes)
    static constexpr f32 kSpacing = 3.3f;                   // m (fein genug für kleine Buckel)
    static constexpr f32 kHalf    = kQuads * kSpacing * 0.5f;
    static constexpr f32 kFade    = 160.f;                  // Überblendung am Rand (m)
    static constexpr i32 kMidQuads   = 300;   // ±3,6 km (32-Bit-Indizes)
    static constexpr f32 kMidSpacing = 24.f;                // Raster an der Welt ausgerichtet (Vielfache von 24 m)
    static constexpr f32 kMidFade    = 600.f;
    struct Params { i32 quads; f32 spacing; f32 fade; bool mid; f32 recenter; };

    explicit DetailPatch(bool mid = false)
        : m_p(mid ? Params{ kMidQuads, kMidSpacing, kMidFade, true, 600.f } : Params{ kQuads, kSpacing, kFade, false, 150.f }) {}
    ~DetailPatch();
    // Grafikdaten freigeben – muss VOR dem Abschalten der Grafik passieren
    void release();

    // Baut das Netz neu, wenn sich die Figur weit genug bewegt hat
    void update(const glm::vec3& focus, WorldData& world, const WorldOrigin& origin);
    void draw(bgfx::ViewId view, bgfx::ProgramHandle program) const;
    void drawWater(bgfx::ViewId view, bgfx::ProgramHandle program) const;

    [[nodiscard]] bool valid() const { return bgfx::isValid(m_vbh); }
    // Bereich (xmin, zmin, xmax, zmax), in dem das grobe Gelände ausgespart wird
    [[nodiscard]] glm::vec4 holeRect() const;

    // Bodenhöhe inkl. Unebenheiten (Welt-y); außerhalb des Netzes: grobes Gelände
    [[nodiscard]] f32 groundY(f32 x, f32 z, WorldData& world, const WorldOrigin& origin) const;
    // Wasserspiegel (Welt-y) in der Nähe, kNoWater wenn keins
    [[nodiscard]] f32 waterY(f32 x, f32 z, WorldData& world, const WorldOrigin& origin) const;

private:
    [[nodiscard]] f32 fadeWeight(f32 x, f32 z) const;
    static f32 fadeAt(const Params& p, glm::vec2 c, f32 x, f32 z);
    [[nodiscard]] f32 half() const { return m_p.quads * m_p.spacing * 0.5f; }
    Params m_p;
    struct Built {
        glm::vec2 c{ 0.f };
        std::vector<TerrainVertex> verts;
        std::vector<WaterVertex>   water;
        bool anyWater = false;
    };
    static Built compute(Params p, glm::vec2 c, WorldData& world, const WorldOrigin& origin);
    void upload(Built& r);
    std::future<Built> m_job;   // Neuberechnung im Hintergrund

    glm::vec2 m_center{ 1e30f };
    bgfx::VertexBufferHandle m_vbh = BGFX_INVALID_HANDLE;
    bgfx::IndexBufferHandle  m_ibh = BGFX_INVALID_HANDLE;
    bgfx::VertexBufferHandle m_waterVbh = BGFX_INVALID_HANDLE;
};

} // namespace wg
