#include "core/Window.h"
#include "core/Log.h"
#include "core/Platform.h"
#include "renderer/Renderer.h"
#include "renderer/Shaders.h"
#include "renderer/Frustum.h"
#include "core/GraphicsSettings.h"
#include "vegetation/Trees.h"
#include <memory>
#include <cstring>
#include "renderer/Texture.h"
#include "camera/Camera.h"
#include "character/Character.h"
#include "character/GnomeModel.h"
#include "player/PlayerController.h"
#include "terrain/TileManager.h"
#include "terrain/DetailPatch.h"
#include "world/Footpaths.h"
#include "ui/UiRenderer.h"
#include "ui/WorldMap.h"
#include "ui/GameMenu.h"
#include "vegetation/Grass.h"
#include "vegetation/Plants.h"
#include "vegetation/Rocks.h"
#include "sky/Clouds.h"
#include "sky/DayNight.h"
#include "world/WorldData.h"
#include "world/WorldDownloader.h"

#include <bgfx/bgfx.h>
#include <curl/curl.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <cmath>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;

// ─────────────────────────────────────────────────────────────
//  Welt-Datei
// ─────────────────────────────────────────────────────────────
static const char* kWorldFile = "world_1min.bin";
static const char* kWorldUrl  =
    "https://github.com/simplemusic-repo/WorldGame/releases/download/world-data/world_1min.bin";

// Startpunkt: nördlich der Alpen (Bodensee), Blick nach Süden
static constexpr double kStartLat = 47.75;
static constexpr double kStartLon = 9.60;

static std::string cacheDir() {
#if WG_WINDOWS
    const char* base = std::getenv("LOCALAPPDATA");
    return std::string(base ? base : ".") + "/WorldGame";
#elif WG_MACOS
    const char* home = std::getenv("HOME");
    return std::string(home ? home : ".") + "/Library/Application Support/WorldGame";
#else
    const char* home = std::getenv("HOME");
    return std::string(home ? home : ".") + "/.local/share/WorldGame";
#endif
}

static std::vector<std::string> worldCandidates() {
    std::vector<std::string> c;
    if (char* base = SDL_GetBasePath()) {          // Ordner des Spiels (zuerst!)
        fs::path dir(base);
        SDL_free(base);
        // macOS-App: SDL liefert …/WorldGame.app/Contents/Resources/ –
        // die Welt liegt im Ordner NEBEN der App (nie in der App selbst)
        for (fs::path p = dir; !p.empty() && p != p.parent_path(); p = p.parent_path())
            if (p.extension() == ".app") { dir = p.parent_path(); break; }
        c.push_back((dir / kWorldFile).string());
    }
    c.push_back((fs::path(cacheDir()) / kWorldFile).string());   // Ausweichort
    return c;
}

// ─────────────────────────────────────────────────────────────
static double g_updMs = 0.0;   // Test: Zeit für Gelände-/Pflanzen-Aktualisierung

int main(int /*argc*/, char** /*argv*/) {
    WG_LOG_INFO("WorldGame startet auf %s", WG_PLATFORM_NAME);
    curl_global_init(CURL_GLOBAL_DEFAULT);

    wg::Window window;
    wg::WindowConfig winCfg;   // Standard: randloses Fenster-Vollbild
    if (!window.init(winCfg)) return 1;

    wg::Renderer renderer;
    wg::RendererConfig renCfg;
    renCfg.width  = window.width();
    renCfg.height = window.height();
    renCfg.debug  = true;
    auto handles = window.nativeHandles();
    if (!renderer.init(handles.nativeWindow, handles.nativeDisplay, renCfg)) return 1;
    // Grafikeinstellungen (gespeichert im Benutzerordner; sonst Stufe 7)
    wg::GraphicsSettings gfx;
    if (!gfx.load()) gfx.applyPreset(7);
    renderer.setResetFlags(gfx.resetFlags());

    wg::Camera camera;
    camera.homogeneousDepth = bgfx::getCaps()->homogeneousDepth;
    camera.setAspect((f32)window.width() / (f32)std::max(window.height(), 1u));

    window.onResize = [&](u32 w, u32 h) {
        renderer.reset(w, h);
        camera.setAspect((f32)w / (f32)std::max(h, 1u));
    };

    // Welt suchen bzw. einmalig herunterladen (im Hintergrund)
    wg::WorldDownloader downloader;
    downloader.start(worldCandidates(), kWorldUrl);

    wg::WorldData   world;
    wg::WorldOrigin origin;
    double startLat = kStartLat, startLon = kStartLon;
    if (const char* st = std::getenv("WG_START"))   // Test: WG_START="lat,lon"
        std::sscanf(st, "%lf,%lf", &startLat, &startLon);
    origin.set(startLat, startLon);
    wg::TileManager tiles;
    bool worldReady = false;

    wg::TerrainVertex::initLayout();
    wg::CharVertex::initLayout();
    bgfx::ProgramHandle terrainProgram = wg::createTerrainProgram();
    bgfx::ProgramHandle charProgram    = wg::createCharacterProgram();

    // Unser Gnom: Grundkörper + austauschbare Kleidung
    struct RobeStyle { const char* name; glm::vec3 main, trim; };
    const RobeStyle robes[] = {
        { "Seegruen",  { 0.20f, 0.56f, 0.60f }, { 0.96f, 0.90f, 0.74f } },
        { "Beere",     { 0.62f, 0.24f, 0.42f }, { 0.98f, 0.80f, 0.32f } },
        { "Moos",      { 0.36f, 0.52f, 0.26f }, { 0.94f, 0.86f, 0.62f } },
        { "Himmel",    { 0.36f, 0.56f, 0.86f }, { 1.00f, 1.00f, 1.00f } },
        { "Tueftler",  { 0.52f, 0.34f, 0.20f }, { 0.95f, 0.82f, 0.55f } },
    };
    constexpr int kRobeCount = (int)(sizeof(robes) / sizeof(robes[0]));
    bool male = false;   // Taste *: Gnom ↔ Gnomin
    int robeIdx = 0;
    wg::Character gnome;
    gnome.equip(wg::gnome::body());
    gnome.equip(wg::gnome::hair({ 0.88f, 0.42f, 0.22f }));
    gnome.equip(wg::gnome::robe(robes[0].main, robes[0].trim));
    gnome.equip(wg::gnome::boots({ 0.45f, 0.29f, 0.18f }));

    wg::GameMenu menu;            // ESC-Menü

    // Die eigentliche Spielfigur: echtes 3D-Modell mit Skelett
    // (der gebaute Gnom oben bleibt nur als Ersatz, falls das Modell fehlt)
    wg::GnomeModel hero;
    bgfx::ProgramHandle skinProgram = wg::createSkinProgram();
    // Wählbare Figuren: Datei-ID und Anzeigename
    struct Hero { const char* id; const char* name; };
    const Hero heroes[] = { { "gnome", "Gnom Tüftler" }, { "gnomin", "Gnomin Funke" } };
    std::string assets = "assets";
    if (char* base = SDL_GetBasePath()) { assets = (fs::path(base) / "assets").string(); SDL_free(base); }
    hero.load(assets, heroes[0].id);
    // Vorschau-Figuren für die Figurenauswahl (stehen und bewegen sich leicht)
    std::vector<std::unique_ptr<wg::GnomeModel>> previews;
    for (const Hero& h : heroes) {
        previews.push_back(std::make_unique<wg::GnomeModel>());
        previews.back()->load(assets, h.id);
    }
    menu.init(assets);
    menu.graphics = &gfx;
    if (const char* mt = std::getenv("WG_MENUTEST"))
        std::strcmp(mt, "chars") == 0 ? menu.openCharacters() : menu.openGraphics();
    {
        std::vector<std::string> names;
        for (const Hero& h : heroes) names.push_back(h.name);
        menu.setCharacters(names, 0);
    }

    wg::DetailPatch detail;       // feiner Boden um die Figur
    wg::DetailPatch midPatch{ true };   // mittlerer Ring: Hügel und Felsbänder bis in die Ferne
    wg::Footpaths   footpaths;    // Trampelpfade, die durch Laufen entstehen (gespeichert)
    footpaths.load();
    auto u_wearRect = bgfx::createUniform("u_wearRect", bgfx::UniformType::Vec4);
    wg::GrassField  grass;        // wogendes Gras um die Figur
    grass.setQuality(gfx.grassDensity(), gfx.grassRadius());
    wg::PlantField  plants;       // gemalte Blumen und Kräuter (Tileset)
    wg::PondWater   ponds;        // kleine Tümpel
    plants.density = std::min(1.f, gfx.grassDensity() * 1.5f);
    wg::UiRenderer  ui;
    wg::WorldMap    worldMap;     // Minikarte + Weltkarte (M)
    wg::RockField   rocks;        // Steine und Felsbrocken
    wg::TreeField   trees;        // Bäume, Sträucher, Tafelberge
    wg::Clouds      clouds;       // zarte Wolken
    wg::GrassVertex::initLayout();
    wg::WaterVertex::initLayout();
    wg::RockVertex::initLayout();
    ui.init();
    clouds.init();
    bgfx::ProgramHandle grassProgram = wg::createGrassProgram();
    bgfx::ProgramHandle plantProgram = wg::createPlantProgram();
    bgfx::ProgramHandle waterProgram = wg::createWaterProgram();
    bgfx::ProgramHandle rockProgram  = wg::createRockProgram();
    bgfx::ProgramHandle treeProgram  = wg::createTreeProgram();
    bgfx::ProgramHandle shadowTreeProgram = wg::createShadowTreeProgram();
    auto u_treeLod   = bgfx::createUniform("u_treeLod",   bgfx::UniformType::Vec4);
    bgfx::ProgramHandle cloudProgram = wg::createCloudProgram();
    auto u_time      = bgfx::createUniform("u_time",      bgfx::UniformType::Vec4);
    auto u_grassFade = bgfx::createUniform("u_grassFade", bgfx::UniformType::Vec4);
    auto u_player    = bgfx::createUniform("u_player",    bgfx::UniformType::Vec4);
    auto u_rockFade  = bgfx::createUniform("u_rockFade",  bgfx::UniformType::Vec4);
    auto u_cloud     = bgfx::createUniform("u_cloud",     bgfx::UniformType::Vec4);
    f32 timeSec = 0.f;
    wg::TileManagerConfig tileCfg;
    tileCfg.radius = 3;   // reicht: ab ~150 km verschwindet alles im Dunst
    tileCfg.workerCount = 2;
    wg::PlayerController player;
    player.ground = &detail;
    player.rocks  = &rocks;
    player.trees  = &trees;
    bool flying = false;          // F: freier Flug zum Erkunden
    bool showStats = false;       // F3: bgfx-Statistik
    bool playerPlaced = false;

    auto u_lightDir   = bgfx::createUniform("u_lightDir",   bgfx::UniformType::Vec4);
    auto u_lightColor = bgfx::createUniform("u_lightColor", bgfx::UniformType::Vec4);
    auto u_camPos     = bgfx::createUniform("u_camPos",     bgfx::UniformType::Vec4);
    auto u_fogColor   = bgfx::createUniform("u_fogColor",   bgfx::UniformType::Vec4);
    auto u_fogParams  = bgfx::createUniform("u_fogParams",  bgfx::UniformType::Vec4);
    auto u_holeRect   = bgfx::createUniform("u_holeRect",   bgfx::UniformType::Vec4);
    auto u_quality    = bgfx::createUniform("u_quality",    bgfx::UniformType::Vec4);   // x = Boden, y = Wasser
    const float noHole[4] = { 1e30f, 1e30f, -1e30f, -1e30f };

    const u32 skyRgba = 0x9DD3F5ff;   // nur bis der Himmel gezeichnet ist

    // ── Tageszeit, Himmel, Schatten ─────────────────────────
    wg::DayNight dayNight;            // 1 Stunde = 1 Tag
    if (const char* tt = std::getenv("WG_TIME")) dayNight.time = (f32)std::atof(tt);   // Test: Tageszeit 0…1
    bgfx::ProgramHandle skyProgram = wg::createSkyProgram();
    bgfx::ProgramHandle shadowSkinProgram = wg::createShadowSkinProgram();
    bgfx::ProgramHandle shadowRockProgram = wg::createShadowRockProgram();
    auto u_skyZenith   = bgfx::createUniform("u_skyZenith",   bgfx::UniformType::Vec4);
    auto u_sunDir      = bgfx::createUniform("u_sunDir",      bgfx::UniformType::Vec4);
    auto u_moonDir     = bgfx::createUniform("u_moonDir",     bgfx::UniformType::Vec4);
    auto u_skyParams   = bgfx::createUniform("u_skyParams",   bgfx::UniformType::Vec4);
    auto u_shadowMtx   = bgfx::createUniform("u_shadowMtx",   bgfx::UniformType::Mat4);
    auto u_shadowParams= bgfx::createUniform("u_shadowParams",bgfx::UniformType::Vec4);
    auto u_shadowRange = bgfx::createUniform("u_shadowRange", bgfx::UniformType::Vec4);
    auto s_shadowMap   = bgfx::createUniform("s_shadowMap",   bgfx::UniformType::Sampler);
    auto u_skyPole     = bgfx::createUniform("u_skyPole",     bgfx::UniformType::Vec4);
    auto u_geo         = bgfx::createUniform("u_geo",         bgfx::UniformType::Vec4);
    auto s_depthTex    = bgfx::createUniform("s_depthTex",    bgfx::UniformType::Sampler);
    bgfx::TextureHandle depthTex = BGFX_INVALID_HANDLE;
    auto s_moonTex     = bgfx::createUniform("s_moonTex",     bgfx::UniformType::Sampler);
    auto s_starTex     = bgfx::createUniform("s_starTex",     bgfx::UniformType::Sampler);
    // Himmel: ein Dreieck über den ganzen Bildschirm
    bgfx::VertexLayout skyLayout;
    skyLayout.begin().add(bgfx::Attrib::Position, 3, bgfx::AttribType::Float).end();
    const float skyTri[9] = { -1.f, -1.f, 0.f, 3.f, -1.f, 0.f, -1.f, 3.f, 0.f };
    bgfx::VertexBufferHandle skyVb = bgfx::createVertexBuffer(bgfx::copy(skyTri, sizeof(skyTri)), skyLayout);
    // Schattenkarte (Tiefe mit Hardware-Vergleich)
    // Größe nach den Grafikeinstellungen; „Aus“ = winzige Karte, Durchgang entfällt
    u16 kShadowSize = 2048;
    f32 kShadowHalf = 40.f;   // Schatten im Umkreis um die Figur (je nach Einstellung 40–70 m)
    bgfx::TextureHandle shadowTex = BGFX_INVALID_HANDLE;
    bgfx::FrameBufferHandle shadowFb = BGFX_INVALID_HANDLE;
    bool shadowsOk = false;
    auto makeShadowMap = [&](u16 size) {
        if (bgfx::isValid(shadowFb)) bgfx::destroy(shadowFb);   // zerstört auch die Textur
        const u16 sz = size > 0 ? size : 16;
        kShadowSize = sz;
        shadowTex = bgfx::createTexture2D(sz, sz, false, 1, bgfx::TextureFormat::D16,
            BGFX_TEXTURE_RT | BGFX_SAMPLER_COMPARE_LEQUAL | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
        shadowFb = bgfx::createFrameBuffer(1, &shadowTex, true);
        shadowsOk = size > 0 && bgfx::isValid(shadowFb) && !std::getenv("WG_NOSHADOW");
        wg::setShadowMap(s_shadowMap, shadowTex);
    };
    makeShadowMap(gfx.shadowMapSize());

    // Szenenbild: die Welt wird in ein eigenes Bild gerechnet (je nach Einstellung
    // mit MSAA und in geringerer Auflösung), dann weich geglättet auf den Bildschirm
    bgfx::FrameBufferHandle sceneFb = BGFX_INVALID_HANDLE;
    bgfx::TextureHandle sceneColor = BGFX_INVALID_HANDLE;
    u16 sceneW = 0, sceneH = 0;
    int sceneAa = -1, sceneScale = -1;
    u32 sceneForW = 0, sceneForH = 0;
    bgfx::FrameBufferHandle blurFb[3] = { BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE };
    bgfx::TextureHandle blurTex[3] = { BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE };
    u16 halfW = 8, halfH = 8, qW = 8, qH = 8;
    auto makeSceneFb = [&]() {
        const u32 w = renderer.width(), h = renderer.height();
        if (bgfx::isValid(sceneFb) && sceneForW == w && sceneForH == h && sceneAa == gfx.aa && sceneScale == gfx.scale) return;
        if (bgfx::isValid(sceneFb)) bgfx::destroy(sceneFb);   // zerstört auch die Texturen
        const f32 sc = std::getenv("WG_SCALE") ? (f32)std::atof(std::getenv("WG_SCALE")) : gfx.renderScale(w, h);
        sceneW = (u16)std::max(16.f, std::round(w * sc));
        sceneH = (u16)std::max(16.f, std::round(h * sc));
        u64 msaa = gfx.msaaTextureFlags();
        const u64 clampF = BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP;
        // MSAA nicht möglich? dann ohne (FXAA bleibt)
        if (msaa != BGFX_TEXTURE_RT && !bgfx::isTextureValid(0, false, 1, bgfx::TextureFormat::BGRA8, msaa | clampF))
            msaa = BGFX_TEXTURE_RT;
        sceneColor = bgfx::createTexture2D(sceneW, sceneH, false, 1, bgfx::TextureFormat::BGRA8, msaa | clampF);
        const u64 msaaD = (msaa & ~BGFX_TEXTURE_RT) | BGFX_TEXTURE_RT_WRITE_ONLY;
        // Tiefenformat, das die Grafikkarte kann (Apple Silicon: kein D24S8)
        bgfx::TextureFormat::Enum dfmt = bgfx::TextureFormat::D24S8;
        for (auto f : { bgfx::TextureFormat::D32F, bgfx::TextureFormat::D24S8, bgfx::TextureFormat::D24, bgfx::TextureFormat::D16 })
            if (bgfx::isTextureValid(0, false, 1, f, msaaD | clampF)) { dfmt = f; break; }
        bgfx::TextureHandle depth = bgfx::createTexture2D(sceneW, sceneH, false, 1, dfmt, msaaD | clampF);
        bgfx::TextureHandle att[2] = { sceneColor, depth };
        sceneFb = bgfx::createFrameBuffer(2, att, true);
        // Glanz/Tiefenwirkung: verkleinertes (½) und weichgezeichnetes (¼) Bild
        for (auto& fb : blurFb) if (bgfx::isValid(fb)) bgfx::destroy(fb);
        const u64 rtF = BGFX_TEXTURE_RT | clampF;
        halfW = std::max<u16>(sceneW / 2, 8); halfH = std::max<u16>(sceneH / 2, 8);
        qW = std::max<u16>(sceneW / 4, 8); qH = std::max<u16>(sceneH / 4, 8);
        blurTex[0] = bgfx::createTexture2D(halfW, halfH, false, 1, bgfx::TextureFormat::BGRA8, rtF);
        blurTex[1] = bgfx::createTexture2D(qW, qH, false, 1, bgfx::TextureFormat::BGRA8, rtF);
        blurTex[2] = bgfx::createTexture2D(qW, qH, false, 1, bgfx::TextureFormat::BGRA8, rtF);
        for (int i = 0; i < 3; ++i) blurFb[i] = bgfx::createFrameBuffer(1, &blurTex[i], true);
        sceneForW = w; sceneForH = h; sceneAa = gfx.aa; sceneScale = gfx.scale;
    };
    makeSceneFb();
    bgfx::ProgramHandle postProgram = wg::createPostProgram();
    bgfx::ProgramHandle downProgram = wg::createDownProgram();
    bgfx::ProgramHandle blurProgram = wg::createBlurProgram();
    auto s_blur  = bgfx::createUniform("s_blur", bgfx::UniformType::Sampler);
    auto u_grade = bgfx::createUniform("u_grade", bgfx::UniformType::Vec4);
    auto s_scene = bgfx::createUniform("s_scene", bgfx::UniformType::Sampler);
    auto u_post  = bgfx::createUniform("u_post", bgfx::UniformType::Vec4);
    bgfx::VertexLayout postLayout;
    postLayout.begin().add(bgfx::Attrib::Position, 3, bgfx::AttribType::Float)
                      .add(bgfx::Attrib::TexCoord0, 2, bgfx::AttribType::Float).end();
    bgfx::VertexBufferHandle postVb = BGFX_INVALID_HANDLE;
    {   // ein Dreieck, das den ganzen Bildschirm bedeckt
        const bool bl = bgfx::getCaps()->originBottomLeft;
        const f32 v0 = bl ? 0.f : 1.f, v1 = bl ? 2.f : -1.f;   // uv.y am unteren bzw. oberen Rand
        const float tri[15] = { -1.f, -1.f, 0.f, 0.f, v0,
                                 3.f, -1.f, 0.f, 2.f, v0,
                                -1.f,  3.f, 0.f, 0.f, v1 };
        postVb = bgfx::createVertexBuffer(bgfx::copy(tri, sizeof(tri)), postLayout);
    }
    // gemalte Felstextur (Steine und Felswände)
    auto s_rockTex = bgfx::createUniform("s_rockTex", bgfx::UniformType::Sampler);
    bgfx::TextureHandle rockTex = wg::loadTextureMipmapped(assets + "/textures/rock.jpg");
    wg::setRockTexture(s_rockTex, rockTex);
    bgfx::TextureHandle moonTex = wg::loadTextureMipmapped(assets + "/textures/moon.jpg", BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
    bgfx::TextureHandle starTex = wg::loadTextureMipmapped(assets + "/textures/stars.png", BGFX_SAMPLER_V_CLAMP);
    auto s_mountainTex = bgfx::createUniform("s_mountainTex", bgfx::UniformType::Sampler);
    auto s_grassTex    = bgfx::createUniform("s_grassTex",    bgfx::UniformType::Sampler);
    bgfx::TextureHandle mountainTex = wg::loadTextureMipmapped(assets + "/textures/mountain.jpg");
    bgfx::TextureHandle grassTex    = wg::loadTextureMipmapped(assets + "/textures/grass.jpg");
    wg::setGroundTextures(s_mountainTex, mountainTex, s_grassTex, grassTex);
    // Farbkarte für Berge (km-Maßstab): Dunkelheit, Farbton, Nässe
    auto s_macroTex = bgfx::createUniform("s_macroTex", bgfx::UniformType::Sampler);
    bgfx::TextureHandle macroTex = wg::loadTextureMipmapped(assets + "/textures/macro.png");
    wg::setMacroTexture(s_macroTex, macroTex);
    // Geröll an Berghängen (Stufe 8)
    auto s_screeTex = bgfx::createUniform("s_screeTex", bgfx::UniformType::Sampler);
    bgfx::TextureHandle screeTex = wg::loadTextureMipmapped(assets + "/textures/scree.jpg");
    wg::setScreeTexture(s_screeTex, screeTex);
    // Felsplatten (Stufe 9) und feiner Kies (Stufe 10) für Berge
    auto s_slabTex   = bgfx::createUniform("s_slabTex",   bgfx::UniformType::Sampler);
    auto s_gravelTex = bgfx::createUniform("s_gravelTex", bgfx::UniformType::Sampler);
    bgfx::TextureHandle slabTex   = wg::loadTextureMipmapped(assets + "/textures/slabs.jpg");
    bgfx::TextureHandle gravelTex = wg::loadTextureMipmapped(assets + "/textures/gravel.jpg");
    wg::setStageTexture(9,  s_slabTex,   slabTex);
    wg::setStageTexture(10, s_gravelTex, gravelTex);
    // Schaum für Uferwellen (Stufe 11)
    auto s_foamTex = bgfx::createUniform("s_foamTex", bgfx::UniformType::Sampler);
    bgfx::TextureHandle foamTex = wg::loadTextureMipmapped(assets + "/textures/foam.png");
    wg::setStageTexture(11, s_foamTex, foamTex);
    // Rinde (Fotos des Nutzers, weich und verwaschen aufbereitet): grau, moosig, braun
    auto s_barkGrey  = bgfx::createUniform("s_barkGrey",  bgfx::UniformType::Sampler);
    auto s_barkMoss  = bgfx::createUniform("s_barkMoss",  bgfx::UniformType::Sampler);
    auto s_barkBrown = bgfx::createUniform("s_barkBrown", bgfx::UniformType::Sampler);
    bgfx::TextureHandle barkGreyTex  = wg::loadTextureMipmapped(assets + "/textures/bark_grey.jpg");
    bgfx::TextureHandle barkMossTex  = wg::loadTextureMipmapped(assets + "/textures/bark_moss.jpg");
    bgfx::TextureHandle barkBrownTex = wg::loadTextureMipmapped(assets + "/textures/bark_brown.jpg");
    wg::setStageTexture(12, s_barkGrey, barkGreyTex);
    wg::setStageTexture(13, s_barkMoss, barkMossTex);
    wg::setStageTexture(14, s_barkBrown, barkBrownTex);
    auto s_barkLight = bgfx::createUniform("s_barkLight", bgfx::UniformType::Sampler);
    bgfx::TextureHandle barkLightTex = wg::loadTextureMipmapped(assets + "/textures/bark_light.jpg");
    wg::setStageTexture(15, s_barkLight, barkLightTex);
    auto s_forestTex = bgfx::createUniform("s_forestTex", bgfx::UniformType::Sampler);
    bgfx::TextureHandle forestTex = wg::loadTextureMipmapped(assets + "/textures/forest_floor.jpg");
    wg::setForestFloorTexture(s_forestTex, forestTex);
    auto s_snowTex = bgfx::createUniform("s_snowTex", bgfx::UniformType::Sampler);
    bgfx::TextureHandle snowTex = wg::loadTextureMipmapped(assets + "/textures/snow.jpg");
    wg::setSnowTexture(s_snowTex, snowTex);
    auto s_plantTex = bgfx::createUniform("s_plantTex", bgfx::UniformType::Sampler);
    bgfx::TextureHandle plantTex = wg::loadTextureMipmapped(assets + "/textures/plants.png", BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
    auto s_sandTex  = bgfx::createUniform("s_sandTex",  bgfx::UniformType::Sampler);
    auto s_crackTex = bgfx::createUniform("s_crackTex", bgfx::UniformType::Sampler);
    wg::setDesertTextures(s_sandTex, wg::loadTextureMipmapped(assets + "/textures/sand.jpg"),
                          s_crackTex, wg::loadTextureMipmapped(assets + "/textures/cracked.jpg"));
    auto s_canyonTex = bgfx::createUniform("s_canyonTex", bgfx::UniformType::Sampler);
    bgfx::TextureHandle canyonTex = wg::loadTextureMipmapped(assets + "/textures/canyon.jpg");
    wg::setCanyonTexture(s_canyonTex, canyonTex);
    auto s_waterTex = bgfx::createUniform("s_waterTex", bgfx::UniformType::Sampler);
    bgfx::TextureHandle waterTex = wg::loadTextureMipmapped(assets + "/textures/water.jpg");
    wg::setWaterTexture(s_waterTex, waterTex);

    // Standhöhe an einer Stelle: exakt der feine Boden, im Wasser schwimmend
    auto standY = [&](f32 x, f32 z) {
        f32 g = detail.groundY(x, z, world, origin);
        const f32 w = detail.waterY(x, z, world, origin);
        if (w != wg::kNoWater && w - 0.55f > g) g = w - 0.55f;
        return g;
    };

    // Ortswechsel (Weltkarte, Doppelklick): neuer Ursprung, alles neu aufbauen.
    // Die Figur steht danach sofort exakt auf dem Boden (kein Fallen).
    auto travelTo = [&](f64 lat, f64 lon) {
        WG_LOG_INFO("Reise nach %.4f N, %.4f E", lat, lon);
        origin.set(lat, lon);
        tiles.shutdown();
        tiles.init(tileCfg, &world, origin);
        detail.release();
        midPatch.release();
        footpaths.invalidate();
        grass.release();
        plants.release();
        ponds.release();
        rocks.release();
        trees.release();
        worldMap.resetMinimap();
        detail.update({ 0.f, 0.f, 0.f }, world, origin);   // feinen Boden gleich bauen
        midPatch.update({ 0.f, 0.f, 0.f }, world, origin);
        {   // Test: WG_POS="x,z" setzt die Figur an eine lokale Stelle
            f32 px = 0.f, pz = 0.f;
            if (const char* ps = std::getenv("WG_POS")) std::sscanf(ps, "%f,%f", &px, &pz);
            player.place({ px, standY(px, pz), pz }, player.heading());
        }
        player.applyCamera(camera, world, origin);
        clouds.update(0.f, camera.position(), player.position().y, true);
        flying = false;
    };

    u64 lastTime  = SDL_GetPerformanceCounter();
    const u64 freq = SDL_GetPerformanceFrequency();
    f32 fpsSmooth = 60.f;

    while (window.pollEvents()) {
        // Bildrate begrenzen auf die Bildwiederholrate des Monitors: falls VSync
        // vom System nicht greift, rechnet das Spiel nie schneller als nötig
        // (schont Rechner und Akku)
        {
            static f64 minFrame = -1.0;
            if (minFrame < 0.0) {
                SDL_DisplayMode dm;
                const int hz = SDL_GetCurrentDisplayMode(0, &dm) == 0 && dm.refresh_rate > 0 ? dm.refresh_rate : 60;
                minFrame = 1.0 / (f64)(hz + 2);
            }
            const f64 el = (f64)(SDL_GetPerformanceCounter() - lastTime) / (f64)freq;
            // nur mit VSync: ohne VSync soll die volle Bildrate sichtbar sein (Messen, schnelle Monitore)
            if (gfx.vsync && el < minFrame - 0.0015) SDL_Delay((u32)((minFrame - el) * 1000.0));
        }
        const u64 now2 = SDL_GetPerformanceCounter();
        f32 dt = std::min((f32)(now2 - lastTime) / (f32)freq, 0.1f);
        lastTime = now2;
        // VSync: Bildzeit glätten → gleichmäßige Bewegung ohne Ruckler
        // (kleine Schwankungen der Messung ausgleichen, echte Sprünge durchlassen)
        {
            static f32 dtAvg = 1.f / 60.f;
            dtAvg += (dt - dtAvg) * 0.1f;
            if (std::abs(dt - dtAvg) < dtAvg * 0.3f) dt = dtAvg;
        }
        fpsSmooth = fpsSmooth * 0.95f + (dt > 0.f ? 1.f / dt : 60.f) * 0.05f;
        {   // Test (WG_FPSLOG=1): Bildrate alle 3 s ins Log
            static const bool fpsLog = std::getenv("WG_FPSLOG") != nullptr;
            static f32 acc = 0.f; static i32 nfr = 0;
            if (fpsLog) { acc += dt; ++nfr; if (acc > 3.f) {
                const bgfx::Stats* st = bgfx::getStats();
                const f64 cms = 1000.0 / (f64)st->cpuTimerFreq, gms = 1000.0 / (f64)std::max<i64>(st->gpuTimerFreq, 1);
                std::printf("FPS %.1f  cpu %.2f ms  gpu %.2f ms  waitRender %.2f  waitSubmit %.2f  draws %u  prims %u  upd %.2f ms\n",
                            nfr / acc, (st->cpuTimeEnd - st->cpuTimeBegin) * cms, (st->gpuTimeEnd - st->gpuTimeBegin) * gms,
                            st->waitRender * cms, st->waitSubmit * cms, st->numDraw,
                            st->numPrims[bgfx::Topology::TriList], g_updMs);
                trees.printStats();
                std::fflush(stdout); acc = 0.f; nfr = 0; } }
        }
        timeSec += dt;
        const u32 sw = renderer.width(), sh = renderer.height();

        // ESC: offene Karte schließen, sonst Spielmenü öffnen/schließen
        if (window.keyPressed(SDL_SCANCODE_ESCAPE)) {
            if (worldMap.isOpen()) worldMap.setOpen(false, 0, 0);
            else if (menu.isOpen()) menu.close();
            else { menu.open(); SDL_SetRelativeMouseMode(SDL_FALSE); }
        }
        if (menu.isOpen()) {
            switch (menu.handleInput(window, sw, sh)) {
            case wg::GameMenu::Action::Resume: menu.close(); break;
            case wg::GameMenu::Action::Quit:   window.requestClose(); break;
            case wg::GameMenu::Action::OpenMap:
                menu.close();
                if (worldReady) {
                    double la, lo;
                    origin.toLatLon(player.position(), la, lo);
                    worldMap.setOpen(true, la, lo);
                }
                break;
            case wg::GameMenu::Action::SelectCharacter:   // übernehmen, alles zu, zurück ins Spiel
                hero.load(assets, heroes[menu.selectedCharacter].id);
                menu.close();
                break;
            case wg::GameMenu::Action::GraphicsChanged:   // sofort übernehmen und merken
                renderer.setResetFlags(gfx.resetFlags());
                if (gfx.shadowMapSize() != (shadowsOk ? kShadowSize : 0)) makeShadowMap(gfx.shadowMapSize());
                grass.setQuality(gfx.grassDensity(), gfx.grassRadius());
                plants.density = std::min(1.f, gfx.grassDensity() * 1.5f);
                plants.release();
                gfx.save();
                break;
            case wg::GameMenu::Action::ToggleDisplayMode:
                menu.fullscreen = !menu.fullscreen;
                window.setDisplayMode(menu.fullscreen ? wg::DisplayMode::Fullscreen
                                                      : wg::DisplayMode::BorderlessFullscreen);
                break;
            default: break;
            }
        }
        menu.update(dt);
        const bool uiBlocks = menu.isOpen();   // Menü offen: Figur bleibt stehen

        // ── Welt bereit? ─────────────────────────────────────
        if (!worldReady && downloader.state() == wg::WorldDownloader::State::Ready) {
            static bool staleChecked = false;
            const bool loaded = world.load(downloader.path());
            if (loaded && !staleChecked && !world.hasTrees() && !std::getenv("WG_OLDWORLD")) {
                // alte Weltdatei aus dem Zwischenspeicher (ohne echte Walddaten) → neu laden
                staleChecked = true;
                WG_LOG_INFO("Weltdatei veraltet (keine Walddaten) – lade neu: %s", downloader.path().c_str());
                std::error_code ec;
                std::filesystem::remove(downloader.path(), ec);
                downloader.start(worldCandidates(), kWorldUrl);
            } else if (loaded) {
                staleChecked = true;
                if (std::getenv("WG_FORESTSTAT")) wg::forestStats(world);
                tiles.init(tileCfg, &world, origin);
                worldMap.init(&world);
                if (world.hasOceanDepth()) {   // Meerestiefe als Textur für das Wasser
                    const auto& d = world.oceanDepthRaw();
                    depthTex = bgfx::createTexture2D((u16)world.oceanDepthW(), (u16)world.oceanDepthH(), false, 1,
                                                     bgfx::TextureFormat::R8, BGFX_SAMPLER_V_CLAMP,
                                                     bgfx::copy(d.data(), (u32)d.size()));
                    wg::setOceanDepthTexture(s_depthTex, depthTex);
                }
                worldReady = true;
            }
        }
        if (worldReady && !playerPlaced) {
            detail.update({ 0.f, 0.f, 0.f }, world, origin);
            midPatch.update({ 0.f, 0.f, 0.f }, world, origin);
            {   // Test: WG_POS="x,z" setzt die Figur an eine lokale Stelle
                f32 px = 0.f, pz = 0.f;
                if (const char* ps = std::getenv("WG_POS")) std::sscanf(ps, "%f,%f", &px, &pz);
                if (std::getenv("WG_FINDFOREST")) {   // Test: nächster Waldrand (Laubwald) – Figur davor
                    f32 best = 1e30f;
                    for (f32 zz = -500.f; zz <= 500.f; zz += 8.f)
                        for (f32 xx = -500.f; xx <= 500.f; xx += 8.f) {
                            double la, lo; origin.toLatLon({ xx, 0.f, zz }, la, lo);
                            f32 nd = 0.f;
                            const f32 ff = wg::forestFloorAt(world, la, lo, xx, zz, &nd);
                            if (ff > 0.55f && nd < 0.3f && xx * xx + zz * zz < best) { best = xx * xx + zz * zz; px = xx; pz = zz - 30.f; }
                        }
                    SDL_Log("Waldrand bei %.0f, %.0f", px, pz + 30.f);
                }
                player.place({ px, standY(px, pz), pz }, std::getenv("WG_HEADING") ? (f32)std::atof(std::getenv("WG_HEADING")) : 0.f);
            }
            if (const char* wt = std::getenv("WG_WEARTEST")) {   // Test: drei Pfade, 40×/120×/200× abgelaufen
                const int counts[3] = { 40, 120, 200 };
                const glm::vec3 p0 = player.position();
                for (int pth = 0; pth < 3; ++pth)
                    for (int k = 0; k < counts[pth] * std::max(1, std::atoi(wt)) / std::max(1, std::atoi(wt)); ++k)
                        for (f32 t = 0.f; t < 70.f; t += 0.35f) {
                            const glm::vec3 pp = p0 + glm::vec3((pth - 1) * 9.f + std::sin(t / 13.f) * 3.f, 0.f, 6.f + t);
                            double la, lo; origin.toLatLon(pp, la, lo);
                            footpaths.step(la, lo, 0.f);
                        }
            }
            if (std::getenv("WG_HPROFILE"))
                for (f32 dx = -600.f; dx <= 600.f; dx += 50.f)
                {
                    double la, lo; origin.toLatLon({ dx, 0.f, 0.f }, la, lo);
                    const f32 smv = wg::smoothHeightAt(world, la, lo);
                    SDL_Log("Profil x=%.0f: %.1f  glatt %.1f  relief %.1f  hs %.2f", dx, wg::detailedHeight(world, origin, dx, 0.f, 1.f, nullptr),
                            smv * origin.heightScale, wg::largeBumpsAt(world, la, lo, smv), origin.heightScale);
                }
            player.applyCamera(camera, world, origin);
            clouds.update(0.f, camera.position(), player.position().y, true);
            playerPlaced = true;
        }

        // ── Steuerung ────────────────────────────────────────
        double pLat = 0, pLon = 0;
        origin.toLatLon(player.position(), pLat, pLon);
        if (worldReady && !uiBlocks && window.keyPressed(SDL_SCANCODE_M)) {
            worldMap.setOpen(!worldMap.isOpen(), pLat, pLon);
            SDL_SetRelativeMouseMode(SDL_FALSE);
        }
        if (worldReady && !hero.valid() && window.typed('*')) {   // Gnom ↔ Gnomin
            male = !male;
            gnome.equip(male ? wg::gnome::maleHair({ 0.18f, 0.62f, 0.66f })
                             : wg::gnome::hair({ 0.88f, 0.42f, 0.22f }));
            robeIdx = male ? kRobeCount - 1 : 0;
            gnome.equip(wg::gnome::robe(robes[robeIdx].main, robes[robeIdx].trim));
        }
        bool mapTraveled = false;
        if (worldMap.isOpen() && !uiBlocks) {
            f64 tLat, tLon;
            if (worldMap.handleInput(window, sw, sh, tLat, tLon)) {
                travelTo(tLat, tLon);
                worldMap.setOpen(false, 0, 0);
                mapTraveled = true;
            }
        }
        if (!worldMap.isOpen() && !uiBlocks && window.keyPressed(SDL_SCANCODE_F) && worldReady) {
            flying = !flying;
            if (flying) {
                camera.setPosition(player.position() + glm::vec3(0.f, 400.f, 0.f));
                camera.setYawPitch(camera.yaw(), -25.f);
            } else {   // landen: Figur unter die Kamera setzen
                double la, lo;
                origin.toLatLon(camera.position(), la, lo);
                glm::vec3 p = camera.position();
                p.y = wg::terrainHeightAt(world, la, lo) * origin.heightScale;
                player.place(p, 0.f);
            }
        }
        if (window.keyPressed(SDL_SCANCODE_F3)) {   // technische Statistik ein/aus
            showStats = !showStats;
            bgfx::setDebug(BGFX_DEBUG_TEXT | (showStats ? BGFX_DEBUG_STATS : 0));
        }
        if (worldReady && !hero.valid() && window.keyPressed(SDL_SCANCODE_T)) {   // Kleidung tauschen
            robeIdx = (robeIdx + 1) % kRobeCount;
            gnome.equip(wg::gnome::robe(robes[robeIdx].main, robes[robeIdx].trim));
        }

        // Doppelklick in die Welt: dorthin springen (vorläufige Testfunktion)
        if (worldReady && !flying && !mapTraveled && !uiBlocks && !worldMap.isOpen() && window.doubleClicked()) {
            f32 mx, my;
            window.mousePosPixels(mx, my);
            camera.nearPlane = 0.1f; camera.farPlane = 4000.f;
            const glm::mat4 inv = glm::inverse(camera.projectionMatrix() * camera.viewMatrix());
            const f32 nx = mx / (f32)sw * 2.f - 1.f, ny = 1.f - my / (f32)sh * 2.f;
            const f32 zn = camera.homogeneousDepth ? -1.f : 0.f;
            glm::vec4 a = inv * glm::vec4(nx, ny, zn, 1.f), b = inv * glm::vec4(nx, ny, 1.f, 1.f);
            const glm::vec3 ro = glm::vec3(a) / a.w, rd = glm::normalize(glm::vec3(b) / b.w - ro);
            // Strahl abtasten, Treffer per Halbierung verfeinern
            f32 t0 = 0.f, t = 0.f;
            bool hit = false;
            // bis weit in die Landschaft (300 km); Schrittweite wächst mit der Entfernung
            for (f32 step = 0.5f; t < 300000.f; t += step, step = std::max(0.5f, t * 0.004f)) {
                const glm::vec3 p = ro + rd * t;
                if (p.y <= standY(p.x, p.z)) { hit = true; break; }
                t0 = t;
            }
            if (hit) {
                for (int i = 0; i < 20; ++i) {
                    const f32 tm = 0.5f * (t0 + t);
                    const glm::vec3 p = ro + rd * tm;
                    if (p.y <= standY(p.x, p.z)) t = tm; else t0 = tm;
                }
                const glm::vec3 p = ro + rd * t;
                if (std::abs(p.x - player.position().x) < 350.f
                    && std::abs(p.z - player.position().z) < 350.f) {
                    player.place({ p.x, standY(p.x, p.z), p.z }, player.heading());
                } else {
                    f64 la, lo;
                    origin.toLatLon(p, la, lo);
                    travelTo(la, lo);
                }
            }
        }

        double camLat = 0, camLon = 0;
        if (worldReady && !flying) {
            const bool control = !worldMap.isOpen() && !uiBlocks;
            if (control) worldMap.handleMinimapInput(window, sw, sh);
            const u64 tUpd0 = SDL_GetPerformanceCounter();
            detail.update(player.position(), world, origin);
            midPatch.update(player.position(), world, origin);
            grass.update(player.position(), world, origin);
            plants.update(player.position(), world, origin);
            ponds.update(player.position(), world, origin);
            rocks.update(player.position(), world, origin);
            trees.update(player.position(), world, origin);
            g_updMs = g_updMs * 0.9 + 0.1 * 1000.0 * (f64)(SDL_GetPerformanceCounter() - tUpd0) / (f64)SDL_GetPerformanceFrequency();
            {   // Test (WG_NEARTREE): nach dem Laden vor den nächsten Baum stellen, Blick darauf
                static u64 t0 = 0; static bool done = false;
                static const char* nt = std::getenv("WG_NEARTREE");
                if (nt && !t0) t0 = SDL_GetTicks64();
                if (nt && !done && SDL_GetTicks64() - t0 > 30000) {
                    done = true;
                    glm::vec2 t;
                    const f32 d = (f32)std::atof(nt) > 1.f ? (f32)std::atof(nt) : 18.f;
                    if (trees.nearestTrunk(player.position().x + 40.f, player.position().z + 40.f, 1.2f, t)) {
                        const f32 px = t.x - d * 0.7f, pz = t.y - d * 0.7f;
                        player.place({ px, detail.groundY(px, pz, world, origin), pz }, std::atan2(t.x - px, t.y - pz));
                        SDL_Log("Baum bei %.0f, %.0f", t.x, t.y);
                    }
                }
            }
            if (control) player.update(window, dt, world, origin);
            // Trampelpfade: auf festem Boden laufend die Stellen zählen
            if (control && !player.airborne() && !player.swimming() && player.speed() > 0.5f) {
                double fla, flo; origin.toLatLon(player.position(), fla, flo);
                footpaths.step(fla, flo, dt);
            }
            footpaths.update(player.position(), origin, dt);
            const f32 moving = control ? player.speed() : 0.f;
            gnome.update(dt, moving, player.airborne());
            hero.footIK(player.worldMatrix(), [&](f32 x, f32 z) {
                f32 g = detail.groundY(x, z, world, origin);
                f32 top;
                if (rocks.surfaceAt(x, z, 0.f, top) && top > g && top < player.position().y + 0.5f) g = top;
                return g;
            }, dt, player.airborne() || player.swimming());
            hero.update(dt, control ? player.fwdSpeed() : 0.f, control ? player.sideSpeed() : 0.f,
                        player.runSpeed, player.airborne(), player.swimming());
            player.applyCamera(camera, world, origin);
        } else if (!worldMap.isOpen() && !uiBlocks) {
            const bool fast = window.keyDown(SDL_SCANCODE_LSHIFT) || window.keyDown(SDL_SCANCODE_RSHIFT);
            camera.moveSpeed = fast ? 6000.f : 600.f;
            camera.processKeyboard(
                window.keyDown(SDL_SCANCODE_W) || window.keyDown(SDL_SCANCODE_UP),
                window.keyDown(SDL_SCANCODE_S) || window.keyDown(SDL_SCANCODE_DOWN),
                window.keyDown(SDL_SCANCODE_A) || window.keyDown(SDL_SCANCODE_LEFT),
                window.keyDown(SDL_SCANCODE_D) || window.keyDown(SDL_SCANCODE_RIGHT),
                window.keyDown(SDL_SCANCODE_E) || window.keyDown(SDL_SCANCODE_PAGEUP),
                window.keyDown(SDL_SCANCODE_Q) || window.keyDown(SDL_SCANCODE_PAGEDOWN),
                dt);
            const bool look = window.mouseButtonDown(SDL_BUTTON_RIGHT) || window.mouseButtonDown(SDL_BUTTON_LEFT);
            SDL_SetRelativeMouseMode(look ? SDL_TRUE : SDL_FALSE);
            i32 dx = 0, dy = 0;
            window.mouseRelMotion(dx, dy);
            if (look) camera.processMouse(dx, dy);
        }

        origin.toLatLon(camera.position(), camLat, camLon);
        f32 groundM = 0.f;
        if (worldReady) {
            groundM = wg::terrainHeightAt(world, camLat, camLon);
            if (flying) {   // beim Laufen hält die Verfolgerkamera selbst Abstand zum Boden
                const f32 minY = std::max(groundM, 0.f) * origin.heightScale + 40.f;
                if (camera.position().y < minY) camera.positionRef().y = minY;
            }
            tiles.update(camLat, camLon);
            tiles.uploadPending();
            clouds.update(dt, camera.position(), groundM * origin.heightScale);
        }

        if (worldReady) { double la, lo; origin.toLatLon(player.position(), la, lo); dayNight.latitude = la; }
        dayNight.update(dt);

        // ── Zeichnen ─────────────────────────────────────────
        // Zwei Durchgänge mit eigenem Tiefenbereich: fern (Landschaft bis
        // 600 km) und nah (Figur + Boden bis 4 km). So flackert weder die
        // Ferne noch die 1 m kleine Figur direkt vor der Kamera.
        const bgfx::ViewId VIEW_SHADOW = 0, VIEW_FAR = 1, VIEW_NEAR = 2;
        makeSceneFb();   // Größe/Einstellung geändert? neu anlegen
        const u16 vw = sceneW, vh = sceneH;
        const bgfx::ViewId VIEW_DOWN = 3, VIEW_BLUR_H = 4, VIEW_BLUR_V = 5, VIEW_POST = 6;
        bgfx::setViewFrameBuffer(VIEW_FAR, sceneFb);
        bgfx::setViewFrameBuffer(VIEW_NEAR, sceneFb);
        auto proj = [&](f32 n, f32 f) { camera.nearPlane = n; camera.farPlane = f; return camera.projectionMatrix(); };
        const glm::mat4 view = camera.viewMatrix();

        renderer.setViewClear(VIEW_FAR, skyRgba);
        renderer.setViewRect(VIEW_FAR, 0, 0, vw, vh);
        renderer.setViewTransform(VIEW_FAR, view, proj(2000.f, gfx.viewDistance()));   // flaches Land verschwindet ab ~150 km im Dunst, Gipfel reichen weiter
        bgfx::setViewMode(VIEW_FAR, bgfx::ViewMode::Sequential);              // Himmel zuerst, dann Landschaft
        bgfx::touch(VIEW_FAR);

        // Nah-Ansicht endet genau dort, wo die ferne beginnt (2 km) → Wasser
        // wird nirgends doppelt gezeichnet (keine Trennlinien)
        bgfx::setViewClear(VIEW_NEAR, BGFX_CLEAR_DEPTH, 0, 1.f, 0);
        renderer.setViewRect(VIEW_NEAR, 0, 0, vw, vh);
        renderer.setViewTransform(VIEW_NEAR, view, proj(0.1f, 2000.f));
        bgfx::touch(VIEW_NEAR);
        // Sichtpyramide: was nicht im Bild liegt, wird gar nicht gezeichnet
        wg::cullFrustum().set(proj(0.1f, 2000.f) * view);

        // Himmel mit Sonne, Mond und Sternen
        {
            const glm::vec3 z = dayNight.skyZenith, hz = dayNight.skyHorizon;
            const float zen[4] = { z.r, z.g, z.b, 1.f }, hor[4] = { hz.r, hz.g, hz.b, 1.f };
            const float sd[4] = { dayNight.sunDir.x, dayNight.sunDir.y, dayNight.sunDir.z, dayNight.sunVisible };
            const float md[4] = { dayNight.moonDir.x, dayNight.moonDir.y, dayNight.moonDir.z, dayNight.moonVisible };
            const float sp[4] = { dayNight.stars, dayNight.sunset, dayNight.siderealAngle, timeSec };
            const float pole[4] = { dayNight.celestialPole.x, dayNight.celestialPole.y, dayNight.celestialPole.z, 0.f };
            bgfx::setUniform(u_skyPole, pole);
            bgfx::setUniform(u_skyZenith, zen);
            bgfx::setUniform(u_fogColor, hor);
            bgfx::setUniform(u_sunDir, sd);
            bgfx::setUniform(u_moonDir, md);
            bgfx::setUniform(u_skyParams, sp);
            if (!std::getenv("WG_NOSKY")) {
                bgfx::setVertexBuffer(0, skyVb);
                if (bgfx::isValid(moonTex)) bgfx::setTexture(0, s_moonTex, moonTex);
                if (bgfx::isValid(starTex)) bgfx::setTexture(1, s_starTex, starTex);
                bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A);
                bgfx::submit(VIEW_FAR, skyProgram);
            }
        }

        // Schattenkarte: Figur und Steine aus Sicht des Lichts
        const f32 shadowAmount = shadowsOk && worldReady && !flying ? dayNight.shadowStrength : 0.f;
        {
            const glm::vec3 pp = player.position();
            const glm::vec3 L = dayNight.lightDir;
            const glm::vec3 upv = std::abs(L.y) > 0.99f ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0);
            // Mitte auf das Texelraster einrasten → Schatten flimmern nicht beim Laufen
            kShadowHalf = gfx.shadows >= 4 ? 70.f : gfx.shadows == 3 ? 55.f : 40.f;
            const f32 texel = 2.f * kShadowHalf / kShadowSize;
            glm::mat4 lv = glm::lookAt(pp - L * 200.f, pp, upv);
            glm::vec4 c = lv * glm::vec4(pp, 1.f);
            const glm::vec2 snap(std::floor(c.x / texel) * texel - c.x, std::floor(c.y / texel) * texel - c.y);
            lv = glm::translate(glm::mat4(1.f), glm::vec3(snap, 0.f)) * lv;
            const bool hd = bgfx::getCaps()->homogeneousDepth;
            const glm::mat4 lp = hd ? glm::orthoRH_NO(-kShadowHalf, kShadowHalf, -kShadowHalf, kShadowHalf, 1.f, 400.f)
                                    : glm::orthoRH_ZO(-kShadowHalf, kShadowHalf, -kShadowHalf, kShadowHalf, 1.f, 400.f);
            const f32 sy = bgfx::getCaps()->originBottomLeft ? 0.5f : -0.5f;
            const f32 sz = hd ? 0.5f : 1.f, tz = hd ? 0.5f : 0.f;
            glm::mat4 crop(1.f);
            crop[0][0] = 0.5f; crop[1][1] = sy; crop[2][2] = sz;
            crop[3][0] = 0.5f; crop[3][1] = 0.5f; crop[3][2] = tz;
            const glm::mat4 shadowMtx = crop * lp * lv;
            bgfx::setUniform(u_shadowMtx, &shadowMtx[0][0]);
            const float spar[4] = { shadowAmount, 1.f / kShadowSize, pp.x, pp.z };
            // Schattenqualität: Niedrig = einfach, Mittel/Hoch = gut, Sehr hoch = sehr gut; Reichweite wächst mit
            const float srng[4] = { kShadowHalf * 0.7f, kShadowHalf * 0.95f,
                                    gfx.shadows <= 1 ? 0.f : gfx.shadows >= 4 ? 2.f : 1.f, 0.f };
            bgfx::setUniform(u_shadowParams, spar);
            bgfx::setUniform(u_shadowRange, srng);
            if (shadowsOk) {
                bgfx::setViewFrameBuffer(VIEW_SHADOW, shadowFb);
                bgfx::setViewRect(VIEW_SHADOW, 0, 0, kShadowSize, kShadowSize);
                bgfx::setViewClear(VIEW_SHADOW, BGFX_CLEAR_DEPTH, 0, 1.f, 0);
                bgfx::setViewTransform(VIEW_SHADOW, &lv[0][0], &lp[0][0]);
                bgfx::touch(VIEW_SHADOW);
                if (shadowAmount > 0.f && !std::getenv("WG_NOCASTERS")) {   // (WG_NOCASTERS: Messung ohne Schattenwerfer)
                    wg::enableShadowBinding(false);
                    const float up[4] = { pp.x, pp.y, pp.z, 0.9f };
                    const float rf[4] = { wg::RockField::fadeStart(), wg::RockField::fadeEnd(), 0, 0 };
                    bgfx::setUniform(u_player, up);
                    bgfx::setUniform(u_rockFade, rf);
                    if (hero.valid()) hero.drawDepth(VIEW_SHADOW, shadowSkinProgram, player.worldMatrix());
                    rocks.draw(VIEW_SHADOW, shadowRockProgram, false);
                    {
                        const float tl[4] = { 0.f, wg::TreeField::nearEnd(), 1200.f, 30.f };   // w: ab 30 m lockere Blattschatten
                        bgfx::setUniform(u_treeLod, tl);
                        if (bgfx::isValid(shadowTreeProgram)) trees.drawShadow(VIEW_SHADOW, shadowTreeProgram, pp, kShadowHalf * 1.1f);
                    }
                    wg::enableShadowBinding(true);
                }
            }
        }

        if (worldReady && bgfx::isValid(terrainProgram)) {
            const glm::vec3 lightDir = dayNight.lightDir;
            const float ld[4] = { lightDir.x, lightDir.y, lightDir.z, 0.f };
            const float lc[4] = { dayNight.lightColor.r, dayNight.lightColor.g, dayNight.lightColor.b, dayNight.ambient };
            const glm::vec3 cp = camera.position();
            const float cpos[4] = { cp.x, cp.y, cp.z, 0.f };
            const float fogP[4] = { 2500.f, gfx.viewDistance() * 0.455f, 1.0f, 0.f };   // Dunst ab 2,5 km, zur Sichtweite dicht
            const float qual[4] = { (f32)gfx.terrain, (f32)gfx.water, 0.f, 0.f };
            bgfx::setUniform(u_quality, qual);
            bgfx::setUniform(u_lightDir, ld);
            bgfx::setUniform(u_lightColor, lc);
            bgfx::setUniform(u_camPos, cpos);
            bgfx::setUniform(u_fogParams, fogP);
            const float geo[4] = { (f32)origin.lat0, (f32)origin.lon0, (f32)(1.0 / origin.metersPerDegLat),
                                   (f32)(1.0 / origin.metersPerDegLon) };
            bgfx::setUniform(u_geo, geo);
            {   const glm::vec4 wr = footpaths.rect(); bgfx::setUniform(u_wearRect, &wr[0]); }
            bgfx::setUniform(u_holeRect, noHole);
            const float tm[4] = { timeSec, 0, 0, 0 };
            bgfx::setUniform(u_time, tm);
            // Ferne: Landschaft, Wasser, darüber die Wolken
            static const char* skip = std::getenv("WG_SKIP");   // Test: Teile weglassen (Messung)
            auto skipped = [&](const char* n) { return skip && std::strstr(skip, n); };
            // grobe Kacheln: wo der mittlere Ring liegt, ausgespart
            const bool useMid = !flying && midPatch.valid() && !skipped("mid");
            const glm::vec4 midHole = useMid ? midPatch.holeRect() : glm::vec4(noHole[0], noHole[1], noHole[2], noHole[3]);
            const glm::vec4 fineHole = !flying && detail.valid() ? detail.holeRect() : glm::vec4(noHole[0], noHole[1], noHole[2], noHole[3]);
            bgfx::setUniform(u_holeRect, &midHole[0]);
            if (!skipped("far")) tiles.drawAll(terrainProgram, VIEW_FAR);
            if (!skipped("water") && bgfx::isValid(waterProgram)) tiles.drawWaterAll(waterProgram, VIEW_FAR);
            if (useMid) {   // mittlerer Ring reicht über 2 km hinaus → auch in der fernen Ansicht
                bgfx::setUniform(u_holeRect, &fineHole[0]);
                midPatch.draw(VIEW_FAR, terrainProgram);
                if (bgfx::isValid(waterProgram)) midPatch.drawWater(VIEW_FAR, waterProgram);
            }
            if (gfx.clouds) clouds.draw(VIEW_FAR, cloudProgram, u_cloud, camera.position());

            // Nähe: grobe Kacheln (mit Loch für den mittleren Ring), darin der mittlere
            // Ring (mit Loch für den feinen Boden)
            bgfx::setUniform(u_holeRect, useMid ? &midHole[0] : &fineHole[0]);
            if (!skipped("near")) tiles.drawNear(terrainProgram, VIEW_NEAR, camLat, camLon);
            if (bgfx::isValid(waterProgram)) tiles.drawWaterNear(waterProgram, VIEW_NEAR, camLat, camLon);
            if (useMid) {
                bgfx::setUniform(u_holeRect, &fineHole[0]);
                midPatch.draw(VIEW_NEAR, terrainProgram);
                if (bgfx::isValid(waterProgram)) midPatch.drawWater(VIEW_NEAR, waterProgram);
            }
            if (!flying) {
                bgfx::setUniform(u_holeRect, noHole);
                if (!skipped("detail")) detail.draw(VIEW_NEAR, terrainProgram);
                const glm::vec3 pp = player.position();
                const float up[4] = { pp.x, pp.y, pp.z, 0.9f };
                const float gf[4] = { 0.f, grass.fadeEnd(), 0, 0 };
                const float rf[4] = { wg::RockField::fadeStart(), wg::RockField::fadeEnd(), 0, 0 };
                bgfx::setUniform(u_player, up);
                bgfx::setUniform(u_grassFade, gf);
                bgfx::setUniform(u_rockFade, rf);
                if (!skipped("grass") && bgfx::isValid(grassProgram)) grass.draw(VIEW_NEAR, grassProgram);
                if (!skipped("plants") && bgfx::isValid(plantProgram) && bgfx::isValid(plantTex)) plants.draw(VIEW_NEAR, plantProgram, s_plantTex, plantTex);
                if (!skipped("rocks") && bgfx::isValid(rockProgram))  rocks.draw(VIEW_NEAR, rockProgram);
                if (!skipped("trees") && bgfx::isValid(treeProgram)) {   // Bäume: nah fein, fern schlicht (gegenläufig überblendet)
                    const f32 farEnd = wg::TreeField::kFarRadius * wg::TreeField::kFarChunk - 40.f;
                    const float tn[4] = { 0.f, wg::TreeField::nearEnd(), farEnd, 0.f };
                    bgfx::setUniform(u_treeLod, tn);
                    trees.draw(VIEW_NEAR, treeProgram, false);
                    const float tf[4] = { 1.f, wg::TreeField::nearEnd(), farEnd, 0.f };
                    bgfx::setUniform(u_treeLod, tf);
                    trees.draw(VIEW_NEAR, treeProgram, true);
                }
                if (hero.valid())
                    hero.draw(VIEW_NEAR, skinProgram, charProgram, player.worldMatrix(), player.floorY());
                else if (bgfx::isValid(charProgram))
                    gnome.draw(VIEW_NEAR, charProgram, player.worldMatrix(), player.floorY());
                if (!skipped("water") && bgfx::isValid(waterProgram)) detail.drawWater(VIEW_NEAR, waterProgram);   // durchsichtig: zuletzt
                if (bgfx::isValid(waterProgram)) ponds.draw(VIEW_NEAR, waterProgram);
            }
        }

        // ── Glanz/Tiefenwirkung: verkleinern, dann waagerecht + senkrecht weichzeichnen
        const bool look = gfx.look && bgfx::isValid(downProgram) && bgfx::isValid(blurProgram);
        if (look) {
            auto pass = [&](bgfx::ViewId vid, bgfx::FrameBufferHandle fb, u16 w, u16 h, bgfx::ProgramHandle prog,
                            bgfx::TextureHandle src, f32 px, f32 py) {
                bgfx::setViewFrameBuffer(vid, fb);
                bgfx::setViewRect(vid, 0, 0, w, h);
                bgfx::setViewClear(vid, BGFX_CLEAR_NONE);
                bgfx::touch(vid);
                const float pp[4] = { px, py, 0.f, 0.f };
                bgfx::setUniform(u_post, pp);
                bgfx::setTexture(0, s_scene, src);
                bgfx::setVertexBuffer(0, postVb);
                bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A);
                bgfx::submit(vid, prog);
            };
            pass(VIEW_DOWN, blurFb[0], halfW, halfH, downProgram, sceneColor, 1.f / sceneW, 1.f / sceneH);
            pass(VIEW_BLUR_H, blurFb[1], qW, qH, blurProgram, blurTex[0], 2.f / halfW, 0.f);
            pass(VIEW_BLUR_V, blurFb[2], qW, qH, blurProgram, blurTex[1], 0.f, 2.f / qH);
        }
        // ── Szenenbild → Bildschirm (Kantenglättung, Farbstimmung, beim Hochskalieren nachschärfen)
        {
            bgfx::setViewFrameBuffer(VIEW_POST, BGFX_INVALID_HANDLE);
            bgfx::setViewRect(VIEW_POST, 0, 0, (u16)renderer.width(), (u16)renderer.height());
            bgfx::setViewClear(VIEW_POST, BGFX_CLEAR_NONE);
            bgfx::touch(VIEW_POST);
            if (bgfx::isValid(postProgram)) {
                const f32 up = (f32)renderer.width() / (f32)std::max<u16>(sceneW, 1);
                const float pp[4] = { 1.f / sceneW, 1.f / sceneH, gfx.fxaa() ? 1.f : 0.f,
                                      std::clamp((up - 1.f) * 0.9f, 0.f, 0.45f) };
                bgfx::setUniform(u_post, pp);
                static const char* gEnv = std::getenv("WG_GRADE");   // Test: "glanz,tiefe,vignette"
                float gr[4] = { look ? 1.f : 0.f, 0.35f, 0.55f, 0.45f };
                if (gEnv) std::sscanf(gEnv, "%f,%f,%f", &gr[1], &gr[2], &gr[3]);
                bgfx::setUniform(u_grade, gr);
                bgfx::setTexture(0, s_scene, sceneColor);
                bgfx::setTexture(1, s_blur, look ? blurTex[2] : sceneColor);
                bgfx::setVertexBuffer(0, postVb);
                bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A);
                bgfx::submit(VIEW_POST, postProgram);
            }
        }

        // ── Oberfläche: Minikarte / Weltkarte ───────────────
        if (worldReady) {
            worldMap.update(pLat, pLon, dt);
            const f32 hd = player.heading();
            const f32 mapAngle = std::atan2(std::sin(hd), -std::cos(hd));   // 0 = Norden, im Uhrzeigersinn
            ui.begin(7, sw, sh);
            if (worldMap.isOpen()) worldMap.drawMap(ui, sw, sh, pLat, pLon, mapAngle);
            else                   worldMap.drawMinimap(ui, sw, sh, pLat, pLon, mapAngle);
        }
        if (menu.visible()) {
            if (!worldReady) ui.begin(7, sw, sh);
            menu.draw(ui, sw, sh);
            // Figurenauswahl: jede Figur stehend in ihrer Karte (eigene Ansicht je Karte)
            f32 cardA = 0.f;
            const auto cards = menu.characterCards(sw, sh, cardA);
            if (cardA > 0.5f && bgfx::isValid(skinProgram)) {
                const float ld[4] = { -0.35f, -0.75f, -0.55f, 0.f };
                const float lc[4] = { 1.0f, 0.97f, 0.90f, 0.55f };
                const float cp[4] = { 0.f, 0.62f, 2.7f, 0.f };
                const float noShadow[4] = { 0.f, 1.f / kShadowSize, 0.f, 0.f };
                const float fogOff[4] = { 1e6f, 2e6f, 0.f, 0.f };
                bgfx::setUniform(u_lightDir, ld);
                bgfx::setUniform(u_lightColor, lc);
                bgfx::setUniform(u_camPos, cp);
                bgfx::setUniform(u_shadowParams, noShadow);
                bgfx::setUniform(u_fogParams, fogOff);
                for (size_t i = 0; i < cards.size() && i < previews.size(); ++i) {
                    if (!previews[i]->valid()) continue;
                    const bgfx::ViewId pvView = (bgfx::ViewId)(10 + i);
                    const glm::vec4 r = cards[i];
                    bgfx::setViewRect(pvView, (u16)r.x, (u16)r.y, (u16)std::max(r.z, 1.f), (u16)std::max(r.w, 1.f));
                    bgfx::setViewClear(pvView, BGFX_CLEAR_DEPTH, 0, 1.f, 0);
                    const glm::mat4 pv = glm::lookAt(glm::vec3(0.f, 0.62f, 2.7f), glm::vec3(0.f, 0.50f, 0.f), glm::vec3(0, 1, 0));
                    const bool hd = bgfx::getCaps()->homogeneousDepth;
                    const glm::mat4 pp = hd ? glm::perspectiveRH_NO(glm::radians(30.f), r.z / std::max(r.w, 1.f), 0.1f, 20.f)
                                            : glm::perspectiveRH_ZO(glm::radians(30.f), r.z / std::max(r.w, 1.f), 0.1f, 20.f);
                    bgfx::setViewTransform(pvView, &pv[0][0], &pp[0][0]);
                    bgfx::touch(pvView);
                    previews[i]->update(dt, 0.f, 0.f, player.runSpeed, false);
                    const glm::mat4 w = glm::rotate(glm::mat4(1.f), 0.25f * std::sin(timeSec * 0.4f + (f32)i * 1.7f), glm::vec3(0, 1, 0));
                    previews[i]->draw(pvView, skinProgram, charProgram, w, 0.f);
                }
            }
        }

        // ── Info-Zeile ───────────────────────────────────────
        bgfx::dbgTextClear();
        using S = wg::WorldDownloader::State;
        switch (downloader.state()) {
        case S::Checking:
            bgfx::dbgTextPrintf(1, 1, 0x0f, "Suche Welt-Datei ...");
            break;
        case S::Downloading:
            bgfx::dbgTextPrintf(1, 1, 0x0f, "Lade Welt einmalig herunter: %3.0f %%  (%.1f MB)",
                                downloader.progress() * 100.f, downloader.downloadedMB());
            break;
        case S::Failed:
            bgfx::dbgTextPrintf(1, 1, 0x4f, "Welt-Download fehlgeschlagen: %s",
                                downloader.error().c_str());
            bgfx::dbgTextPrintf(1, 2, 0x0f, "Lege %s in den Ordner des Spiels und starte neu.",
                                kWorldFile);
            break;
        case S::Ready:
            bgfx::dbgTextPrintf(1, 1, 0x0f, "%s | %.0f fps | %.3f N  %.3f E | %02d:%02d Uhr | Kacheln %d (+%d)",
                renderer.backendName(), fpsSmooth, camLat, camLon,
                (int)dayNight.hours(), (int)(std::fmod(dayNight.hours(), 1.f) * 60.f),
                tiles.tilesReady(), tiles.tilesLoading());
            if (worldMap.isOpen())
                bgfx::dbgTextPrintf(1, 2, 0x0e, "WELTKARTE%s | Mausrad: Zoom | Ziehen: verschieben | Doppelklick: dorthin reisen | M/ESC: schliessen | Zeiger: %.3f N  %.3f E",
                    worldMap.worldReady() ? "" : " (wird erstellt ...)", worldMap.cursorLatLon().x, worldMap.cursorLatLon().y);
            else if (flying)
                bgfx::dbgTextPrintf(1, 2, 0x07, "FLUG: WASD | Q/E runter/hoch | Shift schnell | Maus halten: umsehen | F landen | ESC Ende");
            else
                bgfx::dbgTextPrintf(1, 2, 0x07, "ESC: Menue (mit Tastenbelegung) | M: Karte");
            break;
        }

        renderer.endFrame();
    }

    // Reihenfolge wichtig: erst alle Grafikdaten freigeben, dann die Grafik abschalten
    tiles.shutdown();
    detail.release();
    midPatch.release();
    footpaths.release();   // speichert die Pfade
    bgfx::destroy(u_wearRect);
    grass.release();
    rocks.release();
    clouds.release();
    gnome.release();
    hero.release();
    for (auto& p : previews) p->release();
    if (bgfx::isValid(skinProgram)) bgfx::destroy(skinProgram);
    worldMap.shutdown();
    menu.shutdown();
    ui.shutdown();
    if (bgfx::isValid(grassProgram)) bgfx::destroy(grassProgram);
    plants.release();
    ponds.release();
    if (bgfx::isValid(plantProgram)) bgfx::destroy(plantProgram);
    if (bgfx::isValid(plantTex)) bgfx::destroy(plantTex);
    bgfx::destroy(s_plantTex);
    trees.release();
    for (auto p : { waterProgram, rockProgram, cloudProgram, treeProgram, shadowTreeProgram })
        if (bgfx::isValid(p)) bgfx::destroy(p);
    for (auto u : { u_time, u_grassFade, u_player, u_rockFade, u_cloud, u_treeLod })
        bgfx::destroy(u);
    if (bgfx::isValid(terrainProgram)) bgfx::destroy(terrainProgram);
    if (bgfx::isValid(charProgram))    bgfx::destroy(charProgram);
    for (auto u : { u_lightDir, u_lightColor, u_camPos, u_fogColor, u_fogParams, u_holeRect, u_quality })
        bgfx::destroy(u);
    for (auto p : { skyProgram, shadowSkinProgram, shadowRockProgram })
        if (bgfx::isValid(p)) bgfx::destroy(p);
    for (auto u : { u_skyZenith, u_sunDir, u_moonDir, u_skyParams, u_shadowMtx, u_shadowParams, u_shadowRange, s_shadowMap })
        bgfx::destroy(u);
    bgfx::destroy(skyVb);
    for (auto u : { s_rockTex, s_mountainTex, s_grassTex, s_waterTex, u_skyPole, s_moonTex, s_starTex, u_geo, s_depthTex, s_macroTex, s_screeTex, s_slabTex, s_gravelTex, s_foamTex, s_barkGrey, s_barkMoss, s_barkBrown, s_barkLight }) bgfx::destroy(u);
    if (bgfx::isValid(depthTex)) bgfx::destroy(depthTex);
    for (auto t : { rockTex, mountainTex, grassTex, waterTex, moonTex, starTex, macroTex, screeTex, slabTex, gravelTex, foamTex, barkGreyTex, barkMossTex, barkBrownTex, barkLightTex }) if (bgfx::isValid(t)) bgfx::destroy(t);
    if (bgfx::isValid(shadowFb)) bgfx::destroy(shadowFb);   // zerstört auch die Schattentextur
    if (bgfx::isValid(sceneFb)) bgfx::destroy(sceneFb);
    if (bgfx::isValid(postProgram)) bgfx::destroy(postProgram);
    bgfx::destroy(postVb); bgfx::destroy(s_scene); bgfx::destroy(u_post); bgfx::destroy(s_blur); bgfx::destroy(u_grade);
    for (auto& fb : blurFb) if (bgfx::isValid(fb)) bgfx::destroy(fb);
    for (auto p : { downProgram, blurProgram }) if (bgfx::isValid(p)) bgfx::destroy(p);
    renderer.shutdown();
    window.shutdown();
    curl_global_cleanup();
    WG_LOG_INFO("WorldGame beendet");
    return 0;
}
