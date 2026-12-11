#include "world/PlaceSearch.h"
#include "world/CoastMask.h"
#include "core/Window.h"
#include "core/Log.h"
#include "core/Platform.h"
#include "renderer/Renderer.h"
#include "renderer/Shaders.h"
#include "renderer/Frustum.h"
#include "core/GraphicsSettings.h"
#include "renderer/Texture.h"
#include "camera/Camera.h"
#include "character/BlockFigure.h"
#include "ui/CharWindow.h"
#include "ui/LoginGlobe.h"
#include "world/Animals.h"
#include "world/Chests.h"
#include "world/Monsters.h"
#include "world/CaveGuide.h"
#include "world/RiverNet.h"
#include "game/Gear.h"
#include "player/PlayerController.h"
#include "terrain/DetailPatch.h"
#include "vegetation/Grass.h"
#include "vegetation/Rocks.h"
#include "character/MeshBuilder.h"
#include "world/Footpaths.h"
#include "ui/UiRenderer.h"
#include "ui/WorldMap.h"
#include "ui/FrontEnd.h"
#include "game/Characters.h"
#include "ui/GameMenu.h"
#include "sky/Clouds.h"
#include "sky/DayNight.h"
#include "voxel/VoxelWorld.h"
#include "core/Theme.h"
#include "game/Inventory.h"
#include "ui/Font.h"
#include "world/WorldData.h"
#include "world/SettleNet.h"
#include <unordered_set>
#include <future>
#include <functional>
#include <chrono>
#include "world/WorldDownloader.h"

#include <bgfx/bgfx.h>
#include <curl/curl.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <cmath>
#include <climits>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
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

// Sichtweite der Blockwelt je Einstellung: Radius der 1-m-Blöcke und Ende der Sicht
static void voxelView(const wg::GraphicsSettings& g, f32& lod0, f32& maxDist) {
    static const f32 r0[] = { 80.f, 112.f, 144.f, 192.f };
    static const f32 md[] = { 6000.f, 12000.f, 20000.f, 32000.f };
    const int v = std::clamp(g.view, 0, 3);
    lod0 = r0[v]; maxDist = md[v];
    // Nebel: dahinter wird nichts mehr berechnet (spart Leistung)
    static const f32 fogEnd[] = { 1e9f, 4000.f, 1500.f, 600.f };
    maxDist = std::min(maxDist, fogEnd[std::clamp(g.fog, 0, 3)] * 1.05f);
    lod0 = std::min(lod0, maxDist * 0.5f);
}

int main(int /*argc*/, char** /*argv*/) {
    WG_LOG_INFO("WorldGame startet auf %s", WG_PLATFORM_NAME);
    curl_global_init(CURL_GLOBAL_DEFAULT);

    wg::Window window;
    wg::WindowConfig winCfg;   // Standard: randloses Fenster-Vollbild
    if (!window.init(winCfg)) return 1;

    // Mauszeiger: schräger Lederhandschuh mit Zeigefinger (wie in WoW) im Pixel-Stil des Spiels,
    // plastisch (Licht oben links, Schatten unten rechts) mit weichem Schlagschatten, ~40 Pixel
    SDL_Cursor* handCursor = nullptr;
    {
        static const char* kHand[] = {
            "OO..............",   // Zeigefinger: kurz und an der Spitze leicht gekrümmt
            "OHOO............",
            ".OLHO...........",
            "..OLMO..........",
            "...OLMO.OO......",
            "....OLMOHLO.....",
            "....OLMMLMHO....",
            "..OOOLMMMMMLO...",
            ".OHLLOMMMMMMO...",
            ".OLMMMMMMMMMDO..",
            "..OMMMMMMMMMDO..",
            "...OMMMMMMMMBO..",
            "....ODMMMMMBBBO.",
            ".....ODDMBBbBBO.",
            "......OOBBBBBO..",
            "........OOOOO...",
        };
        constexpr int W = 16, H = 16, S = 8, T = 33;   // Kunstpixel, Unterteilung, Zielbreite
        auto cell = [&](int x, int y) -> char {
            if (x < 0 || y < 0 || x >= W * S || y >= H * S) return '.';
            const char* r = kHand[y / S];
            return (int)std::strlen(r) > x / S ? r[x / S] : '.';
        };
        auto rgb = [](char c) -> glm::vec3 {
            switch (c) {
            case 'O': return { 32, 20, 14 };    case 'H': return { 242, 204, 148 };
            case 'L': return { 198, 140, 83 };  case 'M': return { 154, 102, 57 };
            case 'D': return { 112, 68, 35 };   case 'B': return { 240, 190, 90 };
            case 'b': return { 158, 106, 38 };  default:  return { 0, 0, 0 };
            }
        };
        const int BW = W * S + 4 * S, BH = H * S + 4 * S;
        std::vector<glm::vec4> big((size_t)BW * BH, glm::vec4(0.f));
        for (int y = 0; y < H * S; ++y)   // Schlagschatten
            for (int x = 0; x < W * S; ++x)
                if (cell(x, y) != '.') {
                    const int sx = x + (int)(2.2f * S), sy = y + (int)(2.6f * S);
                    if (sx < BW && sy < BH) big[(size_t)sy * BW + sx] = glm::vec4(0.f, 0.f, 0.f, 0.35f);
                }
        for (int y = 0; y < H * S; ++y)
            for (int x = 0; x < W * S; ++x) {
                const char ch = cell(x, y);
                if (ch == '.') continue;
                glm::vec3 c = rgb(ch);
                if (ch != 'O') {   // Fase und leichte Wölbung je Kunstpixel
                    f32 k = 0.f;
                    for (int d = 1; d < 6; ++d) { const char n = cell(x - d, y - d); if (n == '.' || n == 'O') { k += 0.18f * (6 - d) / 5.f; break; } }
                    for (int d = 1; d < 6; ++d) { const char n = cell(x + d, y + d); if (n == '.' || n == 'O') { k -= 0.22f * (6 - d) / 5.f; break; } }
                    k += 0.05f * (0.5f - (f32)(x % S) / S) + 0.05f * (0.5f - (f32)(y % S) / S);
                    c = glm::clamp(c * (1.f + k), 0.f, 255.f);
                }
                big[(size_t)y * BW + x] = glm::vec4(c / 255.f, 1.f);
            }
        // auf ~40 Pixel verkleinern (Flächenmittel, Farben mit Deckkraft gewichtet)
        const f32 f = (f32)(W * S) / (f32)T;
        const int OW = (int)(BW / f), OH = (int)(BH / f);
        if (SDL_Surface* sf = SDL_CreateRGBSurfaceWithFormat(0, OW, OH, 32, SDL_PIXELFORMAT_RGBA32)) {
            SDL_LockSurface(sf);
            for (int y = 0; y < OH; ++y)
                for (int x = 0; x < OW; ++x) {
                    glm::vec3 c(0.f); f32 a = 0.f; int n = 0;
                    for (int yy = (int)(y * f); yy < std::min((int)((y + 1) * f), BH); ++yy)
                        for (int xx = (int)(x * f); xx < std::min((int)((x + 1) * f), BW); ++xx, ++n) {
                            const glm::vec4 v = big[(size_t)yy * BW + xx];
                            c += glm::vec3(v) * v.a; a += v.a;
                        }
                    const f32 al = n ? a / (f32)n : 0.f;
                    const glm::vec3 cc = a > 0.f ? c / a : glm::vec3(0.f);
                    u8* p = (u8*)sf->pixels + y * sf->pitch + x * 4;
                    p[0] = (u8)(cc.r * 255.f); p[1] = (u8)(cc.g * 255.f); p[2] = (u8)(cc.b * 255.f); p[3] = (u8)(al * 255.f);
                }
            SDL_UnlockSurface(sf);
            handCursor = SDL_CreateColorCursor(sf, 1, 1);   // Spitze des Zeigefingers
            SDL_FreeSurface(sf);
            if (handCursor) SDL_SetCursor(handCursor);
        }
    }

    wg::Renderer renderer;
    wg::RendererConfig renCfg;
    renCfg.width  = window.width();
    renCfg.height = window.height();
    renCfg.debug  = true;
    auto handles = window.nativeHandles();
    if (!renderer.init(handles.nativeWindow, handles.nativeDisplay, renCfg)) return 1;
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

    wg::WorldDownloader downloader;
    downloader.start(worldCandidates(), kWorldUrl);

    wg::WorldData   world;
    wg::WorldOrigin origin;
    double startLat = kStartLat, startLon = kStartLon;
    if (const char* st = std::getenv("WG_START"))   // Test: WG_START="lat,lon"
        std::sscanf(st, "%lf,%lf", &startLat, &startLon);
    origin.set(startLat, startLon);
    bool worldReady = false;

    std::string assets = "assets";
    if (char* base = SDL_GetBasePath()) { assets = (fs::path(base) / "assets").string(); SDL_free(base); }
    // Themes: eigene Texturen/Skins/Schriften der Spieler (fehlende Dateien aus dem Standard)
    wg::Theme::init(assets);
    wg::Theme::select(gfx.themeName);
    gfx.theme = wg::Theme::currentIndex();

    // ── Blockwelt, Blockfigur ──
    wg::BlockVertex::initLayout();
    wg::FigVertex::initLayout();
    wg::TerrainVertex::initLayout();   // Formate, die Wolken, Karte und Menü weiter nutzen
    wg::GrassVertex::initLayout();
    wg::WaterVertex::initLayout();
    wg::RockVertex::initLayout();
    wg::CharVertex::initLayout();
    wg::VoxelWorld voxels;
    wg::PlaceSearch placeSearch;   // Ortssuche auf der großen Karte (Liste lädt im Hintergrund)
    placeSearch.start();
    wg::CoastMask coastMask;       // feine Küsten und Seeufer (Kacheln bei Bedarf)
    coastMask.start();
    wg::RiverNet rivers;           // echte Flüsse (Kacheln bei Bedarf)
    rivers.start();
    wg::SettleNet settle;   // echte Orte: daraus baut das Spiel Dörfer und Städte
    // Übergänge: Spielstart mit Ladebildschirm; Teleport abdunkeln → laden → aufhellen
    struct Transition { int mode = 0; f32 a = 0.f, t = 0.f; bool screen = false; std::function<void()> action; } trans;
    auto startTeleport = [&](std::function<void()> act) {
        if (trans.mode != 0) return;
        trans = {}; trans.mode = 1; trans.action = std::move(act);
    };
    f64 villageT = 0.0;
    bgfx::ProgramHandle blockProgram       = wg::createBlockProgram();
    bgfx::ProgramHandle blockWaterProgram  = wg::createBlockWaterProgram();
    bgfx::ProgramHandle shadowBlockProgram = wg::createShadowBlockProgram();
    bgfx::ProgramHandle figureProgram      = wg::createFigureProgram();
    bgfx::ProgramHandle waterProgram       = wg::createWaterProgram();   // gemaltes Wasser (wie vor der Blockwelt)
    auto s_waterTex = bgfx::createUniform("s_waterTex", bgfx::UniformType::Sampler);
    auto s_foamTex  = bgfx::createUniform("s_foamTex",  bgfx::UniformType::Sampler);
    auto s_depthTex = bgfx::createUniform("s_depthTex", bgfx::UniformType::Sampler);
    auto u_player   = bgfx::createUniform("u_player",   bgfx::UniformType::Vec4);
    auto u_geo      = bgfx::createUniform("u_geo",      bgfx::UniformType::Vec4);
    auto u_quality  = bgfx::createUniform("u_quality",  bgfx::UniformType::Vec4);
    auto u_holeRect = bgfx::createUniform("u_holeRect", bgfx::UniformType::Vec4);
    bgfx::TextureHandle waterTex = BGFX_INVALID_HANDLE, foamTex = BGFX_INVALID_HANDLE, depthTex = BGFX_INVALID_HANDLE;

    bgfx::ProgramHandle shadowFigureProgram= wg::createShadowFigureProgram();
    bgfx::TextureHandle blockTex = BGFX_INVALID_HANDLE;
    auto s_blocks = bgfx::createUniform("s_blocks", bgfx::UniformType::Sampler);
    auto u_hl     = bgfx::createUniform("u_hl", bgfx::UniformType::Vec4);   // markierter Block
    voxels.bindWater = [&] {
        wg::bindWaterTexture();   // Wasserbild (5), Meerestiefe (6)
        if (bgfx::isValid(foamTex)) bgfx::setTexture(11, s_foamTex, foamTex);
        wg::bindShadowTexture();
        wg::Clouds::bindOro();
    };
    voxels.bind = [&] {
        if (bgfx::isValid(blockTex)) bgfx::setTexture(0, s_blocks, blockTex);
        wg::bindShadowTexture();
        wg::bindWear();
        wg::Clouds::bindOro();
    };
    // Symbole für Leiste und Tasche: je Texturebene ein Bild (gleiche Tilesets)
    bgfx::TextureHandle layerIcon[wg::LCount];
    for (auto& t : layerIcon) t = BGFX_INVALID_HANDLE;
    wg::Inventory inv;   // leere Hände am Anfang; abgebaute Blöcke kommen hinein
    inv.load();
    bool bagOpen = false;
    wg::CharWindow charWin;        // Charakterfenster (C): Ausrüstung anlegen per Ziehen und Ablegen
    int dragFrom = -1;             // Ziehen: Feld, von dem gerade aufgenommen wurde (Tasche 0…, Ausrüstung 100+)
    bool prevLDown = false, prevRDown = false;
    int badSlot = -1; f32 badT = 0.f;   // Platz, der nicht passt (kurz rot)
    f32 actionFlash[9] = {};   // Aufleuchten der Felder der Aktionsleiste
    // was ein Block beim Abbauen ergibt (Gras/Waldboden → Erde, Stein → Steinplatten)
    auto dropOf = [](u8 b) -> u8 {
        if (b == wg::BGrass || b == wg::BForest || b == wg::BPath) return wg::BDirt;
        if (b == wg::BStone) return wg::BCobble;
        if (b == wg::BWater) return 0;
        return b;
    };

    // Figuren: Gnom und Gnomin aus Blöcken (Haut-Tileset)
    struct Hero { int skin; const char* name; };
    const Hero heroes[] = { { 0, "Gnom Tüftler" }, { 1, "Gnomin Funke" } };
    wg::BlockFigure figure;
    std::pair<bgfx::TextureHandle, bgfx::TextureHandle> frontBackdrops{ BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE };
    wg::Animals animals;   // Schafe, Pferde, Katzen, Hunde
    wg::Chests chests;     // Kisten, Fackeln, Lagerfeuer
    wg::Monsters monsters; // Goblins in Höhlen, Wächter an den Stollen
    struct Toast { std::string text; glm::vec3 col; f32 t; };
    std::vector<Toast> toasts;   // Meldungen oben (gefundene Beute)
    wg::CaveGuide caveGuide;     // unter der Erde: Weg hinaus, Höhlenkarte, Glühwürmchen
    bool handTorch = false;
    // Kisten: Rechtsklick öffnet (3 s, Zahnrad und Balken am Zeiger), danach das Beutefenster
    int chestHover = -1, chestOpening = -1, lootChest = -1;
    f32 chestOpenT = 0.f, rmbT = 0.f, rmbX = 0.f, rmbY = 0.f, lootEmptyT = 0.f;
    int rmbChest = -1;
    glm::vec4 bagWinRect(0.f);
    // Schließen-Knopf (X) wie bei der Karte: roter Knopf, wächst und leuchtet beim Überfahren; true = angeklickt
    struct CloseX { f32 hover = 0.f; bool prevDown = false; };
    CloseX bagX, charX, lootX, vendorX;
    auto closeRectOf = [](const glm::vec4& panel, f32 slot) {
        const f32 b = std::round(slot * 0.75f);   // gleich groß wie das X der Karte
        return glm::vec4(panel.x + panel.z - b * 0.85f, panel.y - b * 0.15f, b, b);
    };
    struct Thrown { wg::ItemStack st; f32 x, y, vx, vy, t; };
    std::vector<Thrown> thrown;   // weggeworfene Gegenstände (fliegen im Bogen davon und sind weg)   // Rucksackfenster (vom letzten Bild): Klicks darauf gehören der Oberfläche
    bool prevRmbW = false, lootPrevL = false, lootPrevR = false;
    glm::vec3 openStartPos(0.f);
    glm::vec2 lootAnchor(0.f), vendorAnchor(0.f);   // Fenster gehen am Mauszeiger auf
    int prevLoot = -1;
    // Beutefenster: Rahmen und Felder (je Stück ein Feld)
    auto lootLayout = [&](u32 W, u32 H, int n, glm::vec4& panel, glm::vec4* slots, glm::vec4& closeR) {
        const f32 slot = std::round(std::clamp((f32)H * 0.055f, 40.f, 76.f));
        const f32 bs = slot, gap = std::round(bs * 0.14f);
        const int cols = std::max(2, std::min(4, n));
        const f32 w = (f32)cols * bs + (f32)(cols - 1) * gap, h = bs;
        const f32 fr = std::round(bs * 0.55f);
        // am Zeiger aufgehen (rechts neben dem Klick), ganz auf dem Bildschirm
        const f32 x = std::round(std::clamp(lootAnchor.x + bs * 0.6f, fr + 8.f, (f32)W - w - fr - 8.f));
        const f32 y = std::round(std::clamp(lootAnchor.y - h * 0.5f, fr * 1.25f + bs * 0.6f, (f32)H - h - fr - bs * 2.6f));
        panel = { x - fr, y - fr * 1.25f, w + 2.f * fr, h + fr * 2.25f };
        for (int k = 0; k < n; ++k) slots[k] = { x + (f32)(k % 4) * (bs + gap), y, bs, bs };
        closeR = { panel.x + panel.z - fr * 0.95f, panel.y + fr * 0.15f, fr * 0.8f, fr * 0.8f };
    };
    wg::LoginGlobe loginGlobe;   // Erdkugel aus Blöcken hinter dem Einloggen
    bool showcasePending = std::getenv("WG_SHOWCASE") != nullptr;  // nach dem Betreten der Welt: Tiere rund um den Startpunkt setzen (Test: WG_SHOWCASE)
    wg::Look heroLook = wg::Look::defaults(std::getenv("WG_SKIN") ? std::clamp(std::atoi(std::getenv("WG_SKIN")), 0, 3) : 0);   // Test: WG_SKIN=1 Gnomin
    if (const char* lv = std::getenv("WG_LOOK"))   // Test: WG_LOOK=Frisur,Haarfarbe,Bart,Bartfarbe
        std::sscanf(lv, "%d,%d,%d,%d,%d", &heroLook.hair, &heroLook.hairCol, &heroLook.beard, &heroLook.beardCol, &heroLook.tone);
    if (const char* gs = std::getenv("WG_GEARSET")) {   // Test: alle Teile eines Sets anlegen (0 = Einzelstücke 1)
        const int set = std::atoi(gs);
        for (const wg::GearDef& gd : wg::kGear)
            if (set > 0 ? gd.set == set : (gd.set == 0 && gd.id > wg::GLeatherShoes)) heroLook.gear[(size_t)gd.slot] = gd.id;
    }
    std::vector<std::unique_ptr<wg::BlockFigure>> previews;
    for (size_t i = 0; i < sizeof(heroes) / sizeof(heroes[0]); ++i) previews.push_back(std::make_unique<wg::BlockFigure>());
    bgfx::TextureHandle moonTex = BGFX_INVALID_HANDLE, starTex = BGFX_INVALID_HANDLE;
    // alle Texturen aus dem gewählten Theme laden (beim Start und beim Wechsel im Menü)
    auto loadThemeTextures = [&] {
        if (bgfx::isValid(blockTex)) bgfx::destroy(blockTex);
        std::vector<std::string> layerFiles;
        for (const char* f : wg::kBlockLayerFiles) {
            std::string p = wg::Theme::file(std::string("textures/") + f);
            std::error_code ec;
            if (!fs::exists(p, ec)) p = wg::Theme::file("textures/grass.jpg");   // freiwillige Ebenen (Laub)
            layerFiles.push_back(p);
        }
        blockTex = wg::loadTextureArray(layerFiles, 0, 256);   // 256 px je Ebene (eine Geländetextur deckt 2 m)
        {   // mittlere Farbe je Ebene für die Draufsicht auf der Karte
            std::vector<glm::vec3> lc;
            for (const std::string& f : layerFiles) lc.push_back(wg::averageColor(f));
            voxels.setLayerColors(std::move(lc));
        }
        for (int i = 0; i < wg::LCount; ++i) {
            if (bgfx::isValid(layerIcon[i])) bgfx::destroy(layerIcon[i]);
            layerIcon[i] = wg::loadTextureMipmapped(layerFiles[(size_t)i]);
        }
        const std::string skins = wg::Theme::file("skins/gnome_skins.jpg");
        figure.load(wg::Theme::file(wg::looks::skinFile(heroLook.skin)), heroLook, true);
        for (size_t i = 0; i < previews.size(); ++i) previews[i]->load(skins, heroes[i].skin, true);
        animals.init(wg::Theme::file("skins/animal_skins.jpg"));
        chests.init(wg::Theme::file("skins/chests.png"));
        monsters.init(wg::Theme::file("skins/goblin_skins.jpg"), wg::Theme::file("skins/monster_skins.jpg"));
        {   // Kulissen der Charakterauswahl
            static bgfx::TextureHandle bdG = BGFX_INVALID_HANDLE, bdD = BGFX_INVALID_HANDLE;
            if (bgfx::isValid(bdG)) bgfx::destroy(bdG);
            if (bgfx::isValid(bdD)) bgfx::destroy(bdD);
            bdG = wg::loadTextureMipmapped(wg::Theme::file("textures/backdrop_gnome.jpg"), BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
            bdD = wg::loadTextureMipmapped(wg::Theme::file("textures/backdrop_dwarf.jpg"), BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
            frontBackdrops = { bdG, bdD };
        }
        if (bgfx::isValid(moonTex)) bgfx::destroy(moonTex);
        if (bgfx::isValid(starTex)) bgfx::destroy(starTex);
        moonTex = wg::loadTextureMipmapped(wg::Theme::file("textures/moon.jpg"), BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
        if (bgfx::isValid(waterTex)) bgfx::destroy(waterTex);
        if (bgfx::isValid(foamTex)) bgfx::destroy(foamTex);
        waterTex = wg::loadTextureMipmapped(wg::Theme::file("textures/water.jpg"));
        foamTex  = wg::loadTextureMipmapped(wg::Theme::file("textures/foam.png"));
        wg::setWaterTexture(s_waterTex, waterTex);
        starTex = wg::loadTextureMipmapped(wg::Theme::file("textures/stars.png"), BGFX_SAMPLER_V_CLAMP);
    };
    loadThemeTextures();
    wg::Font uiFont;   // Zahlen und Namen in Leiste und Tasche
    uiFont.load(wg::Theme::file("fonts/Sniglet-ExtraBold.ttf"), 48.f);

    wg::GameMenu menu;
    menu.init(assets);
    menu.graphics = &gfx;
    menu.setThemes(wg::Theme::names());
    if (const char* mt = std::getenv("WG_MENUTEST"))
        !std::strcmp(mt, "chars") ? menu.openCharacters() : !std::strcmp(mt, "main") ? menu.open() : menu.openGraphics();
    {
        std::vector<std::string> names;
        for (const Hero& h : heroes) names.push_back(h.name);
        menu.setCharacters(names, 0);
    }
    // Vorbau wie in WoW: Einloggen → Charakterauswahl → Welt betreten
    wg::Characters chars;
    chars.load();
    wg::FrontEnd front;
    front.init(&menu, &chars);
    front.setBackdrops(frontBackdrops.first, frontBackdrops.second);
    for (const char* tv : { "WG_POS", "WG_START", "WG_CAMHIGH", "WG_CAMSIDE", "WG_MENUTEST", "WG_UITEST", "WG_TIME", "WG_NOLOGIN" })
        if (std::getenv(tv)) front.screen = wg::FrontEnd::Screen::InGame;   // Tests: direkt ins Spiel
    if (const char* fs = std::getenv("WG_FRONT"))   // Test: Seite des Vorbaus zeigen (login/select/create)
        front.screen = !std::strcmp(fs, "select") ? wg::FrontEnd::Screen::Select
                     : !std::strcmp(fs, "create") ? wg::FrontEnd::Screen::Create
                     : !std::strcmp(fs, "look") ? wg::FrontEnd::Screen::Appearance : wg::FrontEnd::Screen::Login;
    front.setNewLook(heroLook, "Tüftli");
    if (const char* tt = std::getenv("WG_TURN")) front.turn = (f32)std::atof(tt);   // Test: Figur gedreht zeigen
    wg::Look shownLook = heroLook;
    f32 charSaveT = 0.f;

    wg::Footpaths   footpaths;    // Trampelpfade, die durch Laufen entstehen (gespeichert)
    footpaths.load();
    auto u_wearRect = bgfx::createUniform("u_wearRect", bgfx::UniformType::Vec4);
    wg::UiRenderer  ui;
    auto drawCloseX = [&](CloseX& st, const glm::vec4& r) -> bool {
        f32 cmx = 0.f, cmy = 0.f;
        window.mousePosPixels(cmx, cmy);
        const bool hot = cmx >= r.x && cmx <= r.x + r.z && cmy >= r.y && cmy <= r.y + r.w;
        st.hover += ((hot ? 1.f : 0.f) - st.hover) * 0.25f;
        const bool down = window.mouseButtonDown(SDL_BUTTON_LEFT) || window.mouseButtonDown(SDL_BUTTON_RIGHT);
        const bool click = hot && down && !st.prevDown;
        st.prevDown = down;
        const f32 hv = st.hover, grow = 1.f + 0.08f * hv, k = r.w / 58.f;
        const glm::vec4 g(r.x - r.z * (grow - 1.f) * 0.5f, r.y - r.w * (grow - 1.f) * 0.5f, r.z * grow, r.w * grow);
        if (hv > 0.01f) ui.nineSlice(g.x - 16 * k, g.y - 16 * k, g.z + 32 * k, g.w + 32 * k, menu.glowTex(), { 128, 64 }, 30.f, 30.f * k, { 0.95f, 0.22f, 0.26f, 0.55f * hv });
        const f32 lit = 1.f + 0.18f * hv;
        ui.nineSlice(g.x, g.y, g.z, g.w, menu.buttonTex(), { 256, 96 }, 40.f, 22.f * k, { lit, lit, lit, 1 });
        wg::TextStyle t; t.color = { 0.97f, 0.98f, 1.f, 1.f }; t.outline = { 0.18f, 0.02f, 0.05f, 0.95f }; t.outlineWidth = 0.16f;
        menu.titleFont().drawCentered(ui, g.x + g.z * 0.5f, g.y + g.w * 0.5f, 30.f * k * grow, "X", t);
        return click;
    };
    wg::WorldMap    worldMap;
    worldMap.setSearch(&placeSearch);
    wg::Clouds      clouds;
    ui.init();
    clouds.init();
    bgfx::ProgramHandle cloudProgram = wg::createCloudProgram();
    auto u_time      = bgfx::createUniform("u_time",      bgfx::UniformType::Vec4);
    auto u_cloud     = bgfx::createUniform("u_cloud",     bgfx::UniformType::Vec4);
    auto u_cloudSh   = bgfx::createUniform("u_cloudSh",   bgfx::UniformType::Vec4);   // Wolkenschatten am Boden
    auto u_lightCol  = bgfx::createUniform("u_lightCol",  bgfx::UniformType::Vec4, wg::Chests::kMaxLights);   // Farben der Lichter
    auto u_lava      = bgfx::createUniform("u_lava",      bgfx::UniformType::Vec4);   // Texturebene der Lava
    auto u_lights    = bgfx::createUniform("u_lights",    bgfx::UniformType::Vec4, wg::Chests::kMaxLights + 1);   // Fackeln, Feuer, Höhlenlicht
    f32 timeSec = 0.f;
    wg::PlayerController player;
    // Händler (Demo): steht am Startpunkt, Rechtsklick öffnet seine Waren, Rechtsklick in der Tasche verkauft
    struct Vendor { glm::vec3 pos{ 0.f }; f32 yaw = 0.f; bool placed = false; };
    Vendor vendor;
    wg::BlockFigure vendorFig;
    bool vendorOpen = false, vendorHover = false, vendorPrevR = false;
    int rmbVendor = 0;
    static const u8 kWares[8] = { wg::GWoolBeanie, wg::GStrawHat, wg::GLeatherGloves, wg::GLeatherBelt,
                                  wg::GMountainBoots, wg::GFurMantle, wg::GRedSash, wg::GTinkGoggles };
    auto money = [&]() -> u32& { static u32 none = 0; wg::CharInfo* c = chars.current(); return c ? c->money : none; };
    auto fmtMoney = [](u32 c) {
        std::string s;
        const u32 g = c / 10000, sv = (c / 100) % 100, k = c % 100;
        if (g) s += std::to_string(g) + " Gold";
        if (sv) s += (s.empty() ? "" : " ") + std::to_string(sv) + " Silber";
        if (k || s.empty()) s += (s.empty() ? "" : " ") + std::to_string(k) + " Kupfer";
        return s;
    };
    // Händler unter dem Zeiger (in Reichweite)?
    auto vendorPick = [&](f32 mx, f32 my, u32 W, u32 H) {
        if (!vendor.placed) return false;
        const glm::vec3 pp = player.position();
        if (glm::length(glm::vec2(vendor.pos.x - pp.x, vendor.pos.z - pp.z)) > 4.5f || std::abs(vendor.pos.y - pp.y) > 2.5f) return false;
        const glm::mat4 vp = camera.projectionMatrix() * camera.viewMatrix();
        const glm::vec4 q = vp * glm::vec4(vendor.pos + glm::vec3(0.f, 0.75f, 0.f), 1.f), q2 = vp * glm::vec4(vendor.pos + glm::vec3(0.f, 1.5f, 0.f), 1.f);
        if (q.w <= 0.05f) return false;
        const f32 sx = (q.x / q.w * 0.5f + 0.5f) * (f32)W, sy = (1.f - (q.y / q.w * 0.5f + 0.5f)) * (f32)H;
        const f32 sy2 = (1.f - (q2.y / q2.w * 0.5f + 0.5f)) * (f32)H;
        const f32 r = std::max(40.f, std::abs(sy - sy2) * 1.1f);
        return std::abs(mx - sx) < r * 0.6f && std::abs(my - sy) < r;
    };
    // Händlerfenster: Rahmen, Felder der Waren, Schließen
    auto vendorLayout = [&](u32 W, u32 H, glm::vec4& panel, glm::vec4* slots, glm::vec4& closeR) {
        const f32 slot = std::round(std::clamp((f32)H * 0.055f, 40.f, 76.f));
        const f32 bs = slot, gx = std::round(bs * 1.45f), gy = std::round(bs * 0.62f);
        const f32 w = 4.f * bs + 3.f * gx * 0.55f, h = 2.f * bs + gy;
        const f32 fr = std::round(bs * 0.55f);
        const f32 x = std::round(std::clamp(vendorAnchor.x + bs * 0.6f, fr + 8.f, (f32)W - w - fr - 8.f));
        const f32 y = std::round(std::clamp(vendorAnchor.y - h * 0.5f, fr * 1.25f + bs * 0.8f, (f32)H - h - fr - bs * 3.4f));
        panel = { x - fr, y - fr * 1.25f, w + 2.f * fr, h + fr * 2.25f + bs * 0.9f };
        for (int k = 0; k < 8; ++k) slots[k] = { x + (f32)(k % 4) * (bs + gx * 0.55f), y + (f32)(k / 4) * (bs + gy), bs, bs };
        closeR = { panel.x + panel.z - fr * 0.95f, panel.y + fr * 0.15f, fr * 0.8f, fr * 0.8f };
    };
    player.voxels = &voxels;
    bool flying = false;          // F: freier Flug zum Erkunden
    bool showStats = false;       // F4: bgfx-Statistik
    bool playerPlaced = false;

    auto u_lightDir   = bgfx::createUniform("u_lightDir",   bgfx::UniformType::Vec4);
    auto u_lightColor = bgfx::createUniform("u_lightColor", bgfx::UniformType::Vec4);
    auto u_camPos     = bgfx::createUniform("u_camPos",     bgfx::UniformType::Vec4);
    auto u_fogColor   = bgfx::createUniform("u_fogColor",   bgfx::UniformType::Vec4);
    auto u_fogParams  = bgfx::createUniform("u_fogParams",  bgfx::UniformType::Vec4);
    const u32 skyRgba = 0x9DD3F5ff;

    // ── Tageszeit, Himmel, Schatten ─────────────────────────
    wg::DayNight dayNight;            // 1 Stunde = 1 Tag
    if (const char* tt = std::getenv("WG_TIME")) { dayNight.time = (f32)std::atof(tt); dayNight.realTime = false; }   // Test: feste Startzeit
    bgfx::ProgramHandle skyProgram = wg::createSkyProgram();
    auto u_skyZenith   = bgfx::createUniform("u_skyZenith",   bgfx::UniformType::Vec4);
    auto u_sunDir      = bgfx::createUniform("u_sunDir",      bgfx::UniformType::Vec4);
    auto u_moonDir     = bgfx::createUniform("u_moonDir",     bgfx::UniformType::Vec4);
    auto u_skyParams   = bgfx::createUniform("u_skyParams",   bgfx::UniformType::Vec4);
    auto u_shadowMtx   = bgfx::createUniform("u_shadowMtx",   bgfx::UniformType::Mat4);
    auto u_shadowParams= bgfx::createUniform("u_shadowParams",bgfx::UniformType::Vec4);
    auto u_shadowRange = bgfx::createUniform("u_shadowRange", bgfx::UniformType::Vec4);
    auto s_shadowMap   = bgfx::createUniform("s_shadowMap",   bgfx::UniformType::Sampler);
    auto u_skyPole     = bgfx::createUniform("u_skyPole",     bgfx::UniformType::Vec4);
    auto s_moonTex     = bgfx::createUniform("s_moonTex",     bgfx::UniformType::Sampler);
    auto s_starTex     = bgfx::createUniform("s_starTex",     bgfx::UniformType::Sampler);
    bgfx::VertexLayout skyLayout;
    skyLayout.begin().add(bgfx::Attrib::Position, 3, bgfx::AttribType::Float).end();
    const float skyTri[9] = { -1.f, -1.f, 0.f, 3.f, -1.f, 0.f, -1.f, 3.f, 0.f };
    bgfx::VertexBufferHandle skyVb = bgfx::createVertexBuffer(bgfx::copy(skyTri, sizeof(skyTri)), skyLayout);

    u16 kShadowSize = 2048;
    f32 kShadowHalf = 40.f;
    bgfx::TextureHandle shadowTex = BGFX_INVALID_HANDLE;
    bgfx::FrameBufferHandle shadowFb = BGFX_INVALID_HANDLE;
    bool shadowsOk = false;
    auto makeShadowMap = [&](u16 size) {
        if (bgfx::isValid(shadowFb)) bgfx::destroy(shadowFb);
        const u16 sz = size > 0 ? size : 16;
        kShadowSize = sz;
        shadowTex = bgfx::createTexture2D(sz, sz, false, 1, bgfx::TextureFormat::D16,
            BGFX_TEXTURE_RT | BGFX_SAMPLER_COMPARE_LEQUAL | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
        shadowFb = bgfx::createFrameBuffer(1, &shadowTex, true);
        shadowsOk = size > 0 && bgfx::isValid(shadowFb) && !std::getenv("WG_NOSHADOW");
        wg::setShadowMap(s_shadowMap, shadowTex);
    };
    makeShadowMap(gfx.shadowMapSize());

    // Szenenbild (MSAA/Auflösung nach Einstellung), dann geglättet auf den Bildschirm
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
        if (bgfx::isValid(sceneFb)) bgfx::destroy(sceneFb);
        const f32 sc = std::getenv("WG_SCALE") ? (f32)std::atof(std::getenv("WG_SCALE")) : gfx.renderScale(w, h);
        sceneW = (u16)std::max(16.f, std::round(w * sc));
        sceneH = (u16)std::max(16.f, std::round(h * sc));
        u64 msaa = gfx.msaaTextureFlags();
        const u64 clampF = BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP;
        if (msaa != BGFX_TEXTURE_RT && !bgfx::isTextureValid(0, false, 1, bgfx::TextureFormat::BGRA8, msaa | clampF))
            msaa = BGFX_TEXTURE_RT;
        sceneColor = bgfx::createTexture2D(sceneW, sceneH, false, 1, bgfx::TextureFormat::BGRA8, msaa | clampF);
        const u64 msaaD = (msaa & ~BGFX_TEXTURE_RT) | BGFX_TEXTURE_RT_WRITE_ONLY;
        bgfx::TextureFormat::Enum dfmt = bgfx::TextureFormat::D24S8;
        for (auto f : { bgfx::TextureFormat::D32F, bgfx::TextureFormat::D24S8, bgfx::TextureFormat::D24, bgfx::TextureFormat::D16 })
            if (bgfx::isTextureValid(0, false, 1, f, msaaD | clampF)) { dfmt = f; break; }
        bgfx::TextureHandle depth = bgfx::createTexture2D(sceneW, sceneH, false, 1, dfmt, msaaD | clampF);
        bgfx::TextureHandle att[2] = { sceneColor, depth };
        sceneFb = bgfx::createFrameBuffer(2, att, true);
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
    auto u_water = bgfx::createUniform("u_water", bgfx::UniformType::Vec4);   // Kamera unter Wasser
    auto u_uw    = bgfx::createUniform("u_uw", bgfx::UniformType::Vec4);      // Sicht unter Wasser (Blöcke)
    f32 underwater = 0.f;
    bgfx::VertexLayout postLayout;
    postLayout.begin().add(bgfx::Attrib::Position, 3, bgfx::AttribType::Float)
                      .add(bgfx::Attrib::TexCoord0, 2, bgfx::AttribType::Float).end();
    bgfx::VertexBufferHandle postVb = BGFX_INVALID_HANDLE;
    {
        const bool bl = bgfx::getCaps()->originBottomLeft;
        const f32 v0 = bl ? 0.f : 1.f, v1 = bl ? 2.f : -1.f;
        const float tri[15] = { -1.f, -1.f, 0.f, 0.f, v0,
                                 3.f, -1.f, 0.f, 2.f, v0,
                                -1.f,  3.f, 0.f, 0.f, v1 };
        postVb = bgfx::createVertexBuffer(bgfx::copy(tri, sizeof(tri)), postLayout);
    }

    // Figur auf den Boden der Blockwelt stellen
    // mittlere Bodenhöhe der Gegend (±12 km) für die Wolkenuntergrenze
    auto regionGround = [&](const glm::vec3& c) {
        f32 sum = 0.f; int n = 0;
        for (int i = -2; i <= 2; ++i) for (int j = -2; j <= 2; ++j) {
            sum += std::max(wg::midSurface(world, origin, c.x + i * 6000.f, c.z + j * 6000.f), 0.f); ++n; }
        return sum / n;
    };
    f64 cloudGroundT = 0.0;
    auto placeAt = [&](f32 x, f32 z, f32 heading) {
        const i32 top = voxels.groundTop((i32)std::floor(x), (i32)std::floor(z));
        f32 y = (f32)(top + 1);
        // nicht in einem Baum stehen: nach oben, bis frei
        for (int k = 0; k < 40 && (voxels.solidAt((i32)std::floor(x), (i32)std::floor(y), (i32)std::floor(z))
                                   || voxels.solidAt((i32)std::floor(x), (i32)std::floor(y + 1.f), (i32)std::floor(z))); ++k) y += 1.f;
        // im Wasser gelandet (Meer, See): an die Oberfläche, schwimmend statt am Grund
        if (voxels.blockAt((i32)std::floor(x), (i32)std::floor(y), (i32)std::floor(z)) == wg::BWater) {
            i32 wy = (i32)std::floor(y);
            for (int k = 0; k < 600 && voxels.blockAt((i32)std::floor(x), wy + 1, (i32)std::floor(z)) == wg::BWater; ++k) ++wy;
            y = (f32)(wy + 1) - 0.10f - 0.95f;   // Spiegel 10 % unter der Blockkante, Brust auf Höhe des Spiegels
        }
        player.place({ x, y, z }, heading);
        figure.resetPose();
    };
    auto applyView = [&] { f32 a, b; voxelView(gfx, a, b); voxels.setView(a, b); };

    auto travelTo = [&](f64 lat, f64 lon) {
        WG_LOG_INFO("Reise nach %.4f N, %.4f E", lat, lon);
        voxels.saveEdits();
        origin.set(lat, lon);
        voxels.setCoast(&coastMask);
        voxels.setRivers(&rivers);
        voxels.start(&world, origin);
        settle.start(origin);
        applyView();
        footpaths.invalidate();
        worldMap.resetMinimap();
        f32 px = 0.f, pz = 0.f;
        if (const char* ps = std::getenv("WG_POS")) std::sscanf(ps, "%f,%f", &px, &pz);
        placeAt(px + 0.5f, pz + 0.5f, player.heading());
        player.applyCamera(camera, world, origin);
        clouds.setRegionGround(regionGround(player.position()), true);
        clouds.update(0.f, camera.position(), player.position().y, true);
        flying = false;
    };

    u64 lastTime  = SDL_GetPerformanceCounter();
    const u64 freq = SDL_GetPerformanceFrequency();
    f32 fpsSmooth = 60.f;
    // Klick (kurz, ohne Ziehen) unterscheiden vom Drehen der Kamera
    struct Click { bool down = false; f32 moved = 0.f; f32 t = 0.f; f32 x = 0.f, y = 0.f; } clk[2];
    f64 editSaveT = 0.0;

    while (window.pollEvents()) {
        {   // Bildrate nur mit VSync auf die Bildwiederholrate begrenzen
            static f64 minFrame = -1.0;
            if (minFrame < 0.0) {
                SDL_DisplayMode dm;
                const int hz = SDL_GetCurrentDisplayMode(0, &dm) == 0 && dm.refresh_rate > 0 ? dm.refresh_rate : 60;
                minFrame = 1.0 / (f64)(hz + 2);
            }
            const f64 el = (f64)(SDL_GetPerformanceCounter() - lastTime) / (f64)freq;
            if (gfx.vsync && el < minFrame - 0.0015) SDL_Delay((u32)((minFrame - el) * 1000.0));
        }
        const u64 now2 = SDL_GetPerformanceCounter();
        f32 dt = std::min((f32)(now2 - lastTime) / (f32)freq, 0.1f);
        if (const char* fd = std::getenv("WG_FIXDT")) dt = (f32)std::atof(fd);   // Test: feste Bildzeit (z. B. 120 Hz nachstellen)
        lastTime = now2;
        fpsSmooth = fpsSmooth * 0.95f + (dt > 0.f ? 1.f / dt : 60.f) * 0.05f;
        {   // Test (WG_FPSLOG=1): Bildrate alle 3 s ins Log
            static const bool fpsLog = std::getenv("WG_FPSLOG") != nullptr;
            static f32 acc = 0.f; static i32 nfr = 0;
            if (fpsLog) { acc += dt; ++nfr; if (acc > 3.f) {
                const bgfx::Stats* st = bgfx::getStats();
                const f64 cms = 1000.0 / (f64)st->cpuTimerFreq, gms = 1000.0 / (f64)std::max<i64>(st->gpuTimerFreq, 1);
                std::printf("FPS %.1f  cpu %.2f ms  gpu %.2f ms  draws %u  prims %u  chunks %zu  tris %llu  jobs %d\n",
                            nfr / acc, (st->cpuTimeEnd - st->cpuTimeBegin) * cms, (st->gpuTimeEnd - st->gpuTimeBegin) * gms,
                            st->numDraw, st->numPrims[bgfx::Topology::TriList], voxels.chunkCount(),
                            (unsigned long long)voxels.triangles(), voxels.pendingJobs());
                std::fflush(stdout); acc = 0.f; nfr = 0; } }
        }
        timeSec += dt;
        const u32 sw = renderer.width(), sh = renderer.height();

        const bool fe = front.active();   // Login/Charakterauswahl offen
        if (fe) {
            SDL_SetRelativeMouseMode(SDL_FALSE);
            switch (front.handleInput(window, sw, sh, worldReady)) {
            case wg::FrontEnd::Action::Quit: window.requestClose(); break;
            case wg::FrontEnd::Action::EnterWorld:
                if (wg::CharInfo* c = chars.current()) {
                    heroLook = c->look();
                    // Platzhalter-Ausrüstung zum Ausprobieren (später findet oder verdient man sie)
                    for (const wg::GearDef& gd : wg::kGear)   // nur die Einstiegsstücke; alles andere findet man in Kisten
                        if (gd.id <= wg::GLeatherShoes && !inv.has(gd.id) && heroLook.gear[(size_t)gd.slot] != gd.id) inv.add(gd.id);
                    if (c->hasPos) {   // dort weiterspielen, wo der Charakter zuletzt war
                        travelTo(c->lat, c->lon);
                        placeAt(0.5f, 0.5f, c->heading);
                    }
                    front.screen = wg::FrontEnd::Screen::InGame;
                    chars.save();
                    trans = {}; trans.mode = 2; trans.a = 1.f; trans.screen = true;   // Ladebildschirm, bis die Sicht steht
                    showcasePending = true;   // vorerst: neue Tiere rund um den Startpunkt zeigen
                }
                break;
            default: break;
            }
        }
        auto saveCharPos = [&] {
            wg::CharInfo* c = chars.current();
            if (!c || !worldReady || front.active()) return;
            origin.toLatLon(player.position(), c->lat, c->lon);
            c->heading = player.heading();
            c->hasPos = true;
            chars.save();
        };
        if (!fe && worldReady && (charSaveT += dt) > 20.f) { charSaveT = 0.f; saveCharPos(); }
        if (fe || menu.isOpen() || worldMap.isOpen()) SDL_ShowCursor(SDL_ENABLE);   // Kisten-Zeiger nie hängen lassen
        if (!fe && window.keyPressed(SDL_SCANCODE_ESCAPE)) {
            if (vendorOpen) vendorOpen = false;
            else if (lootChest >= 0 || chestOpening >= 0) { lootChest = -1; chestOpening = -1; }
            else if (charWin.open) { charWin.open = false; if (!bagOpen) inv.returnHeld(); }
            else if (bagOpen) { bagOpen = false; inv.returnHeld(); }
            else if (worldMap.searchActive()) worldMap.closeSearch();   // erst die Suche, dann die Karte
            else if (worldMap.isOpen()) worldMap.setOpen(false, 0, 0);
            else if (menu.isOpen()) menu.close();
            else { menu.open(); SDL_SetRelativeMouseMode(SDL_FALSE); }
        }
        if (menu.isOpen()) {
            switch (menu.handleInput(window, sw, sh)) {
            case wg::GameMenu::Action::Resume: menu.close(); break;
            case wg::GameMenu::Action::Logout:   // zurück zur Charakterauswahl (Ort merken)
                saveCharPos();
                menu.close();
                bagOpen = false;
                charWin.open = false;
                inv.returnHeld();
                worldMap.setOpen(false, 0, 0);
                front.backToSelect();
                break;
            case wg::GameMenu::Action::Quit:   window.requestClose(); break;
            case wg::GameMenu::Action::OpenMap:
                menu.close();
                if (worldReady) { double la, lo; origin.toLatLon(player.position(), la, lo); worldMap.setOpen(true, la, lo); }
                break;
            case wg::GameMenu::Action::SelectCharacter:
                heroLook = wg::Look::defaults(heroes[std::clamp(menu.selectedCharacter, 0, 1)].skin);
                figure.load(wg::Theme::file(wg::looks::skinFile(heroLook.skin)), heroLook);
                shownLook = heroLook;
                menu.close();
                break;
            case wg::GameMenu::Action::GraphicsChanged:
                renderer.setResetFlags(gfx.resetFlags());
                if (gfx.shadowMapSize() != (shadowsOk ? kShadowSize : 0)) makeShadowMap(gfx.shadowMapSize());
                applyView();
                if (gfx.theme != wg::Theme::currentIndex()) {   // anderes Theme: Texturen sofort tauschen
                    const auto& tn = wg::Theme::names();
                    gfx.themeName = tn[(size_t)std::clamp(gfx.theme, 0, (int)tn.size() - 1)];
                    wg::Theme::select(gfx.themeName);
                    loadThemeTextures();
                    front.setBackdrops(frontBackdrops.first, frontBackdrops.second);
                }
                gfx.save();
                break;
            case wg::GameMenu::Action::ToggleDisplayMode:
                menu.fullscreen = !menu.fullscreen;
                window.setDisplayMode(menu.fullscreen ? wg::DisplayMode::Fullscreen : wg::DisplayMode::BorderlessFullscreen);
                break;
            default: break;
            }
        }
        menu.update(dt);
        const bool uiBlocks = menu.isOpen() || fe;

        {   // Figur: in der Auswahl die markierte, im Spiel die eigene
            const wg::Look want = fe ? front.previewLook() : heroLook;
            if (want.skin >= 0 && want != shownLook) { figure.load(wg::Theme::file(wg::looks::skinFile(want.skin)), want); shownLook = want; }
        }

        // ── Welt bereit? ─────────────────────────────────────
        if (!worldReady && downloader.state() == wg::WorldDownloader::State::Ready) {
            if (world.load(downloader.path())) {
                worldMap.init(&world);
                worldMap.setStyle(menu.panelTex(), menu.plaqueTex(), menu.gearTex(), &menu.titleFont());
                worldMap.setButtonStyle(menu.buttonTex(), menu.glowTex());
                worldMap.riverSegments = [&](f64 la0, f64 lo0, f64 la1, f64 lo1, const std::function<void(f64, f64, f64, f64, f32)>& fn) {
                    rivers.forEachSegment(la0, lo0, la1, lo1, fn);
                };
                worldMap.liveSample = [&](f64 la, f64 lo, u32& c) {
                    const glm::vec3 pl = origin.toLocal(la, lo, 0.0);
                    return voxels.sampleTop(pl.x, pl.z, c);
                };
                if (world.hasOceanDepth()) {   // Meerestiefe als Textur für das Wasser
                    const auto& d = world.oceanDepthRaw();
                    depthTex = bgfx::createTexture2D((u16)world.oceanDepthW(), (u16)world.oceanDepthH(), false, 1,
                                                     bgfx::TextureFormat::R8, BGFX_SAMPLER_V_CLAMP, bgfx::copy(d.data(), (u32)d.size()));
                    wg::setOceanDepthTexture(s_depthTex, depthTex);
                }
                        voxels.setCoast(&coastMask);
                        voxels.setRivers(&rivers);
        voxels.setRivers(&rivers);
                        voxels.start(&world, origin);
                settle.start(origin);
                applyView();
                worldReady = true;
            }
        }
        if (worldReady && !playerPlaced) {
            f32 px = 0.f, pz = 0.f;
            if (const char* ps = std::getenv("WG_POS")) std::sscanf(ps, "%f,%f", &px, &pz);
            placeAt(px + 0.5f, pz + 0.5f, std::getenv("WG_HEADING") ? (f32)std::atof(std::getenv("WG_HEADING")) : 0.f);
            player.applyCamera(camera, world, origin);
            clouds.setRegionGround(regionGround(player.position()), true);
            clouds.update(0.f, camera.position(), player.position().y, true);
            playerPlaced = true;
            if (std::getenv("WG_COLDEBUG")) for (int k = 0; k < 5; ++k) voxels.debugColumn(k * 40, k * 40);
            if (const char* ut = std::getenv("WG_UITEST")) {   // Test: Tasche/Karte offen, ein paar Blöcke
                inv.add(wg::BDirt, 40); inv.add(wg::BLogOak, 12); inv.add(wg::BCobble, 64); inv.add(wg::BCobble, 9); inv.add(wg::BLeafOak, 5);
                inv.add(wg::BSand, 3); inv.add(wg::BSnow, 1); inv.add(wg::BGravel, 20); inv.add(wg::BLogBirch, 7); inv.add(wg::BScree, 2);
                if (!std::strcmp(ut, "bag")) bagOpen = true;
                if (!std::strcmp(ut, "char")) {   // Test: Charakterfenster mit Platzhalter-Ausrüstung
                    charWin.open = bagOpen = true;
                    inv.add(wg::GLeatherCap); inv.add(wg::GTravelCloak);
                    heroLook.gear[wg::GShoulders] = wg::GCopperPauldrons;
                    heroLook.gear[wg::GChest] = wg::GLinenShirt; heroLook.gear[wg::GLegs] = wg::GWalkingPants; heroLook.gear[wg::GFeet] = wg::GLeatherShoes;
                }
                if (!std::strcmp(ut, "map")) {
                    double la, lo; origin.toLatLon(player.position(), la, lo); worldMap.setOpen(true, la, lo);
                    if (const char* mz = std::getenv("WG_MAPZOOM")) worldMap.setZoom(std::atof(mz));
                }
            }
        }

        // ── Steuerung ────────────────────────────────────────
        double pLat = 0, pLon = 0;
        origin.toLatLon(player.position(), pLat, pLon);
        if (worldReady && !uiBlocks && !worldMap.searchActive() && window.keyPressed(SDL_SCANCODE_M)) {
            worldMap.setOpen(!worldMap.isOpen(), pLat, pLon);
            SDL_SetRelativeMouseMode(SDL_FALSE);
        }
        bool mapTraveled = false;
        if (worldMap.isOpen() && !uiBlocks) {
            f64 tLat, tLon;
            if (worldMap.handleInput(window, sw, sh, tLat, tLon)) {
                worldMap.setOpen(false, 0, 0); mapTraveled = true;
                startTeleport([&, tLat, tLon] { travelTo(tLat, tLon); });
            }
        }
        if (window.keyPressed(SDL_SCANCODE_F3) && !flying) {   // Ich-Sicht ⇄ hinter der Figur
            gfx.firstPerson = gfx.firstPerson ? 0 : 1;
            gfx.save();
        }
        player.firstPerson = gfx.firstPerson != 0 || std::getenv("WG_EGO") != nullptr;   // Test: WG_EGO Ich-Sicht
        if (window.keyPressed(SDL_SCANCODE_F4)) {
            showStats = !showStats;
            bgfx::setDebug(BGFX_DEBUG_TEXT | (showStats ? BGFX_DEBUG_STATS : 0));
        }
        // Leiste: Tasten 1–9 und Mausrad; Tasche: E
        if (!uiBlocks && worldReady && !worldMap.isOpen()) {
            // Aktionsleiste (später Kampffähigkeiten): Taste 1–9 löst das Feld aus (kurzes Aufleuchten)
            for (int i = 0; i < 9; ++i)
                if (window.keyPressed((SDL_Scancode)(SDL_SCANCODE_1 + i))) actionFlash[i] = 0.25f;
            if (window.keyPressed(SDL_SCANCODE_B) && !flying) {   // Taschen öffnen/schließen
                bagOpen = !bagOpen;
                if (!bagOpen && !charWin.open) inv.returnHeld();
                SDL_SetRelativeMouseMode(SDL_FALSE);
            }
            if (window.keyPressed(SDL_SCANCODE_G) && !flying) {   // Glühwürmchen rufen / wegschicken
                const bool was = caveGuide.wispOn();
                if (!caveGuide.toggleWisp(player.position() + glm::vec3(0.f, 1.6f, 0.f)))
                    toasts.push_back({ caveGuide.underground() ? "Das Glühwürmchen findet hier keinen Weg hinaus" : "Glühwürmchen kommen nur unter der Erde", glm::vec3(0.75f, 0.9f, 0.6f), 0.f });
                else if (!was) toasts.push_back({ "Ein Glühwürmchen zeigt dir den Weg hinaus", glm::vec3(0.72f, 1.f, 0.45f), 0.f });
            }
            if (window.keyPressed(SDL_SCANCODE_C) && !flying) {   // Charakterfenster öffnen/schließen (unabhängig von den Taschen)
                charWin.open = !charWin.open;
                if (!charWin.open && !bagOpen) inv.returnHeld();
                SDL_SetRelativeMouseMode(SDL_FALSE);
            }
        }
        if (uiBlocks && (bagOpen || charWin.open)) { bagOpen = false; charWin.open = false; inv.returnHeld(); }

        // Strahl durch den Mauszeiger (für Markieren, Abbauen, Setzen)
        auto mouseRay = [&](f32 mx, f32 my, glm::vec3& ro, glm::vec3& rd) {
            camera.nearPlane = 0.1f; camera.farPlane = 4000.f;
            const glm::mat4 inv = glm::inverse(camera.projectionMatrix() * camera.viewMatrix());
            const f32 nx = mx / (f32)sw * 2.f - 1.f, ny = 1.f - my / (f32)sh * 2.f;
            const f32 zn = camera.homogeneousDepth ? -1.f : 0.f;
            glm::vec4 a = inv * glm::vec4(nx, ny, zn, 1.f), b = inv * glm::vec4(nx, ny, 1.f, 1.f);
            ro = glm::vec3(a) / a.w; rd = glm::normalize(glm::vec3(b) / b.w - ro);
        };
        const glm::vec3 chest = player.position() + glm::vec3(0.f, 0.9f, 0.f);
        constexpr f32 kReach = 5.5f;
        auto pick = [&](f32 mx, f32 my, wg::RayHit& hit) {
            glm::vec3 ro, rd;
            mouseRay(mx, my, ro, rd);
            if (!voxels.raycast(ro, rd, 14.f, hit)) return false;
            const glm::vec3 c = glm::vec3(hit.block) + 0.5f;
            return glm::length(c - chest) <= kReach;
        };
        f32 hl[4] = { 0.f, 0.f, 0.f, 0.f };

        if (worldReady && !flying) {
            // auch mit offener Tasche oder offenem Charakterfenster läuft man weiter (Klicks auf die Fenster drehen nicht die Kamera)
            const bool control = !worldMap.isOpen() && !uiBlocks && trans.mode == 0;
            if (control) {   // Minikarte: Rad zoomt, Doppelklick reist dorthin
                f64 tLat, tLon;
                if (worldMap.handleMinimapInput(window, sw, sh, pLat, pLon, tLat, tLon))
                    startTeleport([&, tLat, tLon] { travelTo(tLat, tLon); });
            }
            {   // Druck auf eine Leiste (Aktions-, Taschenleiste, Minikarte): bis zum Loslassen gehört die Maus der Oberfläche
                static bool uiPress = false, wasDown = false;
                const bool anyDown = window.mouseButtonDown(SDL_BUTTON_LEFT) || window.mouseButtonDown(SDL_BUTTON_RIGHT);
                if (anyDown && !wasDown) {   // eben gedrückt: wo?
                    f32 mx = 0.f, my = 0.f;
                    window.mousePosPixels(mx, my);
                    const f32 slot = std::round(std::clamp((f32)sh * 0.055f, 40.f, 76.f));
                    const f32 barTop = (f32)sh - slot - std::round(slot * 0.55f) - slot * 0.45f;
                    const f32 actW = 9.f * slot + 8.f * std::round(slot * 0.12f);
                    const bool overAction = my >= barTop && std::abs(mx - (f32)sw * 0.5f) <= actW * 0.5f + slot * 1.3f;
                    const f32 bsl = std::round(slot * 0.9f), bagW = 5.f * bsl + 4.f * std::round(bsl * 0.14f);
                    const bool overBags = my >= barTop && mx >= (f32)sw - bagW - slot * 1.6f;
                    const bool overMini = mx >= (f32)sw - (f32)sh * 0.24f && my <= (f32)sh * 0.30f;
                    bool overLoot = false;
                    if (lootChest >= 0) {
                        glm::vec4 lp, ls[4], lc;
                        lootLayout(sw, sh, (int)chests.items(lootChest).size(), lp, ls, lc);
                        overLoot = mx >= lp.x && mx <= lp.x + lp.z && my >= lp.y && my <= lp.y + lp.w;
                    }
                    auto inR = [&](const glm::vec4& r) { return mx >= r.x && mx <= r.x + r.z && my >= r.y && my <= r.y + r.w; };
                    const bool overWin = (bagOpen && inR(bagWinRect)) || (charWin.open && inR(charWin.layout(sw, sh).panel));
                    uiPress = overAction || overBags || overMini || overLoot || overWin;
                }
                if (!anyDown) uiPress = false;
                wasDown = anyDown;
                player.mouseBlocked = uiPress;
                if (uiPress) SDL_SetRelativeMouseMode(SDL_FALSE);
            }
            if (control) player.update(window, dt, world, origin);
            if (!fe) {   // Tiere sind fest: nicht hindurchlaufen, sie weichen zur Seite aus
                const glm::vec2 push = animals.collide(player.position(), 0.3f);
                if (push.x != 0.f || push.y != 0.f) player.nudge(push);
                glm::vec2 push2 = chests.collide(player.position(), 0.3f) + monsters.collide(player.position(), 0.3f);   // Kisten, Feuer, Wächter sind fest
                if (vendor.placed) {   // der Händler auch
                    const glm::vec2 d(player.position().x - vendor.pos.x, player.position().z - vendor.pos.z);
                    const f32 l = glm::length(d);
                    if (l < 0.75f && l > 1e-4f && std::abs(player.position().y - vendor.pos.y) < 1.8f) push2 += d / l * (0.75f - l);
                }
                if (push2.x != 0.f || push2.y != 0.f) player.nudge(push2);
            }
            // kein Bauspiel: Blöcke werden weder abgebaut noch gesetzt
            (void)mapTraveled; (void)dropOf; (void)pick; (void)clk;
            // Reisen nur über Karte und Minikarte (kein Doppelklick in die Welt)
            if (control && !player.airborne() && !player.swimming() && player.speed() > 0.5f) {
                double fla, flo; origin.toLatLon(player.position(), fla, flo);
                footpaths.step(fla, flo, dt);
            }
            footpaths.update(player.position(), origin, dt);
            if (!fe && !std::getenv("WG_NOANIMALS")) {
                animals.update(dt, player.position(), voxels, origin.lat0 * 1000.0 + origin.lon0);
                chests.update((f32)dt, player.position(), voxels, origin, origin.lat0 * 1000.0 + origin.lon0);
                {   // Kisten: Zeiger, Rechtsklick (kurz, ohne Drehen) und das Öffnen
                    const glm::mat4 vp = camera.projectionMatrix() * camera.viewMatrix();
                    f32 mx = 0.f, my = 0.f;
                    window.mousePosPixels(mx, my);
                    const bool rDown = window.mouseButtonDown(SDL_BUTTON_RIGHT), lDown = window.mouseButtonDown(SDL_BUTTON_LEFT);
                    bool overUiNow = false;   // Maus über einem Fenster: keine Kiste und kein Händler dahinter
                    {
                        auto inR = [&](const glm::vec4& r) { return mx >= r.x && mx <= r.x + r.z && my >= r.y && my <= r.y + r.w; };
                        overUiNow = (bagOpen && inR(bagWinRect)) || (charWin.open && inR(charWin.layout(sw, sh).panel));
                        if (vendorOpen) { glm::vec4 vp2, vs[8], vc; vendorLayout(sw, sh, vp2, vs, vc); overUiNow = overUiNow || inR(vp2); }
                        const f32 slot = std::round(std::clamp((f32)sh * 0.055f, 40.f, 76.f));
                        if (my >= (f32)sh - slot - std::round(slot * 0.55f) - slot * 0.45f) overUiNow = true;   // Leisten unten
                    }
                    chestHover = (control && !overUiNow && !rDown && !lDown && lootChest < 0) ? chests.pick(mx, my, vp, (f32)sw, (f32)sh, player.position()) : -1;
                    if (rDown && !prevRmbW) { rmbT = 0.f; rmbX = mx; rmbY = my; rmbChest = (control && !overUiNow) ? chests.pick(mx, my, vp, (f32)sw, (f32)sh, player.position()) : -1; }
                    if (rDown) rmbT += (f32)dt;
                    if (!rDown && prevRmbW && rmbT < 0.35f && rmbChest >= 0 && chestOpening < 0 && lootChest < 0) {
                        lootAnchor = { rmbX, rmbY };
                        if (chests.isOpened(rmbChest)) lootChest = rmbChest;   // schon offen: gleich hineinschauen
                        else { chestOpening = rmbChest; chestOpenT = 0.f; openStartPos = player.position(); }
                    }
                    prevRmbW = rDown;
                    if (chestOpening >= 0) {
                        chestOpenT += (f32)dt;
                        if (std::getenv("WG_OPENTEST")) { chestOpenT = std::min(chestOpenT, 1.6f); openStartPos = player.position(); }   // Test: halb offen halten
                        // weggehen oder springen bricht ab
                        // jede Bewegung (Laufen, Springen) bricht das Öffnen ab
                        if (glm::distance(player.position(), openStartPos) > 0.06f || player.airborne() || !chests.inReach(chestOpening, player.position())) chestOpening = -1;
                        else if (chestOpenT >= 3.f) { chests.open(chestOpening); lootChest = chestOpening; chestOpening = -1; lootEmptyT = 0.f; }
                    }
                    if (lootChest >= 0 && !chests.inReach(lootChest, player.position())) lootChest = -1;   // weggegangen: Fenster zu
                    // leer und Fenster zu: die Kiste löst sich in Pixel auf; sonst klappt der Deckel wieder zu
                    if (prevLoot >= 0 && lootChest != prevLoot && chests.isOpened(prevLoot) && chests.items(prevLoot).empty()) chests.dissolve(prevLoot);
                    prevLoot = lootChest;
                    chests.setViewing(lootChest);   // Deckel offen, solange man hineinschaut; danach klappt er wieder zu
                    figure.setRolling(chestOpening >= 0);
                    // Händler: schaut einen an, wenn man nah ist; Zeiger darüber, Rechtsklick öffnet die Waren
                    if (vendor.placed) {
                        vendorFig.update((f32)dt, 0.f, 0.f, player.runSpeed, false, false);
                        const glm::vec3 pp = player.position();
                        if (glm::length(glm::vec2(pp.x - vendor.pos.x, pp.z - vendor.pos.z)) < 9.f) {
                            const f32 want = std::atan2(pp.x - vendor.pos.x, pp.z - vendor.pos.z);
                            f32 dA = std::fmod(want - vendor.yaw + 9.42477796f, 6.28318531f) - 3.14159265f;
                            vendor.yaw += dA * std::min(1.f, (f32)dt * 3.f);
                        }
                        vendorHover = control && !overUiNow && !rDown && !lDown && lootChest < 0 && chestHover < 0 && vendorPick(mx, my, sw, sh);
                        if (rDown && !vendorPrevR) rmbVendor = (control && vendorPick(mx, my, sw, sh)) ? 1 : 0;
                        if (!rDown && vendorPrevR && rmbT < 0.35f && rmbVendor) { vendorOpen = true; bagOpen = true; lootChest = -1; vendorAnchor = { rmbX, rmbY }; }
                        vendorPrevR = rDown;
                        if (vendorOpen && glm::length(glm::vec2(pp.x - vendor.pos.x, pp.z - vendor.pos.z)) > 6.f) vendorOpen = false;   // weggegangen
                    }
                }
                {
                    const glm::vec3 pp = player.position();
                    i32 gt = voxels.groundTop((i32)std::floor(pp.x), (i32)std::floor(pp.z));
                if (const f32 rd = wg::VoxelWorld::ravineAt((i32)std::floor(pp.x), (i32)std::floor(pp.z)); rd >= 1.f && pp.y > (f32)gt - rd - 1.f) gt = (i32)pp.y;   // Schlucht: unter freiem Himmel
                    monsters.update((f32)dt, pp, std::clamp(1.f - ((f32)gt - pp.y) / 6.f, 0.f, 1.f), voxels, origin.lat0 * 1000.0 + origin.lon0);
                }
                if (showcasePending && voxels.nearReady(player.position()) && trans.mode == 0) {
                    showcasePending = false;
                    animals.spawnShowcase(player.position(), voxels);
                    chests.spawnShowcase(player.position(), player.heading(), voxels, origin);
                    monsters.spawnShowcase(player.position(), player.heading(), voxels);
                    {   // Händler (Demo): ein Zwerg in Tüftlerkleidung, schräg hinter der Figur
                        const f32 hd = player.heading();
                        const glm::vec3 fw(std::sin(hd), 0.f, std::cos(hd)), sd(std::cos(hd), 0.f, -std::sin(hd));
                        glm::vec3 vp = player.position() - fw * 3.5f + sd * 4.0f;
                        vp.x = std::floor(vp.x) + 0.5f; vp.z = std::floor(vp.z) + 0.5f;
                        vp.y = (f32)voxels.groundTop((i32)std::floor(vp.x), (i32)std::floor(vp.z)) + 1.f;
                        vendor.pos = vp; vendor.yaw = std::atan2(player.position().x - vp.x, player.position().z - vp.z); vendor.placed = true;
                        wg::Look vl = wg::Look::defaults(2);
                        vl.hair = 1; vl.beard = 4; vl.hairCol = vl.beardCol = 7; vl.tone = 2;
                        vl.gear[wg::GHead] = wg::GTinkGoggles; vl.gear[wg::GChest] = wg::GTinkVest; vl.gear[wg::GWaist] = wg::GTinkBelt;
                        vl.gear[wg::GHands] = wg::GTinkGloves; vl.gear[wg::GLegs] = wg::GWalkingPants; vl.gear[wg::GFeet] = wg::GTinkBoots;
                        vendorFig.load(wg::Theme::file(wg::looks::skinFile(vl.skin)), vl, true);
                        if (std::getenv("WG_VENDOROPEN")) { vendorOpen = true; bagOpen = true; inv.add(wg::GStarHat); inv.add(wg::GIronHelm); }   // Test
                    }
                    if (const char* ot = std::getenv("WG_OPENTEST")) {   // Test: vor eine Kiste stellen und öffnen
                        const int ci = 3;
                        const glm::vec3 cpz = chests.chestPos(ci), pp = player.position();
                        const glm::vec3 dir = glm::normalize(glm::vec3(pp.x - cpz.x, 0.f, pp.z - cpz.z));
                        const glm::vec3 at = cpz + dir * 1.7f;
                        player.place({ at.x, (f32)voxels.groundTop((i32)std::floor(at.x), (i32)std::floor(at.z)) + 1.f, at.z }, std::atan2(-dir.x, -dir.z));
                        rmbX = (f32)sw * 0.5f; rmbY = (f32)sh * 0.5f;
                        if (!std::strcmp(ot, "loot")) { chests.open(ci); lootChest = ci; }
                        else { chestOpening = ci; chestOpenT = 0.f; openStartPos = player.position(); }
                    }
                    if (std::getenv("WG_OPENCHESTS"))   // Test: jede zweite Kiste offen
                        for (int ci = 0; ci < (int)chests.count(); ci += 2) (void)chests.open(ci);
                }
                static bool caveTest = false;   // Test: WG_CAVETEST=entrance|inside – zur nächsten Höhle
                if (!caveTest && std::getenv("WG_CAVETEST") && voxels.nearReady(player.position())) {
                    caveTest = true;
                    if (!std::strcmp(std::getenv("WG_CAVETEST"), "cavern")) {   // in die nächste große Halle
                        const glm::vec3 pp = player.position();
                        const i32 cc = wg::VoxelWorld::kCavernCell;
                        bool done = false;
                        for (i32 r = 0; r < 4 && !done; ++r)
                            for (i32 cz = (i32)std::floor(pp.z / (f32)cc) - r; cz <= (i32)std::floor(pp.z / (f32)cc) + r && !done; ++cz)
                                for (i32 cx = (i32)std::floor(pp.x / (f32)cc) - r; cx <= (i32)std::floor(pp.x / (f32)cc) + r && !done; ++cx) {
                                    const wg::VoxelWorld::Cavern v = voxels.cavernOf(cx, cz);
                                    if (!v.has) continue;
                                    const f32 ox = v.x + v.R * 0.45f, oz = v.z;
                                    const i32 ix = (i32)std::floor(ox), iz = (i32)std::floor(oz);
                                    const i32 t = voxels.groundTop(ix, iz);
                                    for (i32 y = v.floorY - 5; y < v.floorY + 8; ++y)
                                        if (voxels.cavernAt(ix, y, iz, t) == 1 && voxels.cavernAt(ix, y + 1, iz, t) == 1 && voxels.cavernAt(ix, y - 1, iz, t) == 0) {
                                            player.place({ ox, (f32)y, oz }, std::atan2(v.x - ox, v.z - oz));
                                            std::printf("Halle bei %.0f %d %.0f R %.0f H %.0f\n", ox, y, oz, v.R, v.H); std::fflush(stdout);
                                            done = true; break;
                                        }
                                }
                        caveTest = true;
                    }
                    if (!std::strcmp(std::getenv("WG_CAVETEST"), "adit")) {   // vor einen Stollen stellen
                        glm::vec3 m; glm::vec2 d;
                        if (voxels.findAdit(player.position(), m, d)) {
                            const glm::vec3 at = m - glm::vec3(d.x, 0.f, d.y) * 7.f;
                            const i32 t = voxels.groundTop((i32)std::floor(at.x), (i32)std::floor(at.z));
                            player.place({ at.x, (f32)t + 1.f, at.z }, std::atan2(d.x, d.y));
                            std::printf("Stollen bei %.0f %.0f %.0f  Spieler top %d\n", m.x, m.y, m.z, t);
                            for (int l = -2; l <= 12; l += 2) {
                                const i32 bx = (i32)std::floor(m.x + d.x * (f32)l), bz = (i32)std::floor(m.z + d.y * (f32)l);
                                std::printf("  l=%d top %d  y0 %d y1 %d y2 %d caveAir %d\n", l, voxels.groundTop(bx, bz),
                                    (int)voxels.solidAt(bx, (i32)m.y, bz), (int)voxels.solidAt(bx, (i32)m.y + 1, bz), (int)voxels.solidAt(bx, (i32)m.y + 2, bz),
                                    (int)voxels.caveAir(bx, (i32)m.y, bz, voxels.groundTop(bx, bz)));
                            }
                            std::fflush(stdout);
                        }
                        caveTest = true;
                    }
                    if (!std::strcmp(std::getenv("WG_CAVETEST"), "ravine")) {   // an den Rand der nächsten Schlucht stellen
                        const glm::vec3 p0 = player.position();
                        bool rf = false;
                        for (i32 rr = 0; rr < 1400 && !rf; rr += 4)
                            for (i32 k = 0; k < 96 && !rf; ++k) {
                                const f32 ang = (f32)k / 96.f * 6.2831853f;
                                const i32 x = (i32)std::floor(p0.x + std::cos(ang) * (f32)rr), z = (i32)std::floor(p0.z + std::sin(ang) * (f32)rr);
                                if (wg::VoxelWorld::ravineAt(x, z) < 12.f || voxels.surfaceAt(x, z).water) continue;
                                if (std::getenv("WG_RAVIN")) {   // Test: unten in der Schlucht stehen, längs schauen
                                    const i32 t0 = voxels.groundTop(x, z);
                                    const f32 rd = wg::VoxelWorld::ravineAt(x, z);
                                    player.place({ (f32)x + 0.5f, (f32)(t0 - (i32)std::floor(rd) + 1), (f32)z + 0.5f }, ang + 1.57f);
                                    rf = true; break;
                                }
                                const f32 ba = ang + 1.2f;
                                const f32 bx = (f32)x + std::cos(ba) * 14.f, bz = (f32)z + std::sin(ba) * 14.f;
                                const i32 t = voxels.groundTop((i32)std::floor(bx), (i32)std::floor(bz));
                                player.place({ bx, (f32)t + 1.f, bz }, std::atan2((f32)x - bx, (f32)z - bz));
                                std::printf("Schlucht bei %d,%d Tiefe %.1f\n", x, z, wg::VoxelWorld::ravineAt(x, z)); std::fflush(stdout);
                                rf = true;
                            }
                        caveTest = true;
                    }
                    const bool inside = std::strcmp(std::getenv("WG_CAVETEST"), "entrance") != 0;
                    const glm::vec3 p0 = player.position();
                    bool found = false;
                    if (!std::strcmp(std::getenv("WG_CAVETEST"), "adit") || !std::strcmp(std::getenv("WG_CAVETEST"), "cavern") || !std::strcmp(std::getenv("WG_CAVETEST"), "ravine")) found = true;
                    for (i32 rr = 0; rr < 900 && !found; rr += 3)
                        for (i32 k = 0; k < 64 && !found; ++k) {
                            const f32 ang = (f32)k / 64.f * 6.2831853f;
                            const i32 x = (i32)std::floor(p0.x + std::cos(ang) * (f32)rr), z = (i32)std::floor(p0.z + std::sin(ang) * (f32)rr);
                            const wg::VoxelWorld::Surface sf = voxels.surfaceAt(x, z);
                            if (sf.water) continue;
                            if (inside) {
                                const i32 fy = voxels.caveFloor(x, z, sf.top);
                                if (fy == INT_MIN || !voxels.caveAir(x, fy + 2, z, sf.top)) continue;
                                if (std::getenv("WG_WISP")) {   // Test: nur eine Stelle, von der ein Weg hinaus führt (nicht zu kurz)
                                    if (sf.top - fy < 6 || !caveGuide.findExit({ (f32)x + 0.5f, (f32)fy, (f32)z + 0.5f }, voxels) || caveGuide.path().size() < 25) continue;
                                }
                                player.place({ (f32)x + 0.5f, (f32)fy, (f32)z + 0.5f }, ang);
                                found = true;
                            } else if (voxels.caveAir(x, sf.top, z, sf.top) && voxels.caveAir(x, sf.top - 2, z, sf.top)) {
                                const f32 bx = (f32)x - std::cos(ang) * 9.f, bz = (f32)z - std::sin(ang) * 9.f;
                                const wg::VoxelWorld::Surface s2 = voxels.surfaceAt((i32)std::floor(bx), (i32)std::floor(bz));
                                player.place({ bx, (f32)s2.top + 1.f, bz }, std::atan2((f32)x - bx, (f32)z - bz));
                                found = true;
                            }
                            if (found) std::printf("Höhle bei %d,%d (r %d)\n", x, z, rr), std::fflush(stdout);
                        }
                }
                static f32 torchTestT = 0.f;   // Test: WG_CAVETEST=torch – vor die erste Fackel stellen
                if (std::getenv("WG_CAVETEST") && !std::strcmp(std::getenv("WG_CAVETEST"), "torch") && torchTestT >= 0.f) {
                    torchTestT += (f32)dt;
                    glm::vec3 tp, td;
                    for (size_t ti = 0; torchTestT > 20.f && chests.torchAt(ti, tp, td); ++ti) {
                        if (glm::length(td) < 0.5f) continue;
                        const glm::vec3 at = tp + td * 1.8f;
                        const i32 fy = (i32)std::floor(tp.y - 1.75f);
                        if (!voxels.solidAt((i32)std::floor(at.x), fy - 1, (i32)std::floor(at.z)) || voxels.solidAt((i32)std::floor(at.x), fy, (i32)std::floor(at.z))) continue;
                        player.place({ at.x, (f32)fy, at.z }, std::atan2(-td.x, -td.z));
                        std::printf("Fackeltest bei %.1f %.1f %.1f\n", at.x, (f32)fy, at.z); std::fflush(stdout);
                        torchTestT = -1.f;
                        break;
                    }
                }
                static bool testSpawned = false;   // Test: WG_ANIMALS=1 setzt alle vier Arten vor die Figur
                if (!testSpawned && std::getenv("WG_ANIMALS") && voxels.nearReady(player.position())) {
                    testSpawned = true;
                    const char* av = std::getenv("WG_ANIMALS");
                    const int only = !std::strcmp(av, "sheep") ? 0 : !std::strcmp(av, "horse") ? 1 : !std::strcmp(av, "cat") ? 2 : !std::strcmp(av, "dog") ? 3 : -1;
                    animals.spawnTest(player.position(), player.heading(), voxels, only);
                }
            }
            {   // unter der Erde? (nicht in Schluchten) – Fackel in die Hand, Weg hinaus suchen
                const glm::vec3 pp = player.position();
                const i32 ix = (i32)std::floor(pp.x), iz = (i32)std::floor(pp.z);
                bool under = false;
                if (worldReady && !fe) {
                    const i32 gt = voxels.groundTop(ix, iz);
                    under = (f32)gt - pp.y > 3.5f && wg::VoxelWorld::ravineAt(ix, iz) < 1.f;
                }
                caveGuide.update((f32)dt, pp, under, voxels);
                handTorch = !fe && !player.swimming() && (under || dayNight.ambient < 0.40f);   // in Höhlen und nachts
                figure.setTorch(handTorch);
                chests.setDraft(caveGuide.hasExit(), caveGuide.draft(), pp);
                chests.setWisp(caveGuide.wispOn(), caveGuide.wispPos());
                worldMap.setCaveMap(under, &caveGuide.seen(), pp.x, pp.z);
                if (std::getenv("WG_WISP") && caveGuide.hasExit() && !caveGuide.wispOn()) {   // Test: Glühwürmchen gleich rufen
                    caveGuide.toggleWisp(pp + glm::vec3(0.f, 1.6f, 0.f));
                    const glm::ivec3 t6 = caveGuide.path()[std::min<size_t>(8, caveGuide.path().size() - 1)];
                    player.place(pp, std::atan2((f32)t6.x + 0.5f - pp.x, (f32)t6.z + 0.5f - pp.z));
                    std::printf("Glühwürmchen: Weg %zu Schritte\n", caveGuide.path().size()); std::fflush(stdout);
                }
            }
            figure.update(dt, control ? player.fwdSpeed() : 0.f, control ? player.sideSpeed() : 0.f,
                          player.runSpeed, player.airborne(), player.swimming());
            player.applyCamera(camera, world, origin);
            if (std::getenv("WG_CAVETEST")) {   // Test: Kamera in der Höhle
                static int cn = 0;
                static f32 ct = 0.f; ct += (f32)dt; (void)cn;
                if (ct > 5.f) { ct = 0.f;
                    const glm::vec3 c = camera.position(), pp = player.position();
                    std::printf("CAM %.1f %.1f %.1f solid %d  PL %.1f %.1f %.1f solidHead %d top %d\n", c.x, c.y, c.z,
                                (int)voxels.solidAt((i32)std::floor(c.x), (i32)std::floor(c.y), (i32)std::floor(c.z)), pp.x, pp.y, pp.z,
                                (int)voxels.solidAt((i32)std::floor(pp.x), (i32)std::floor(pp.y + 1.5f), (i32)std::floor(pp.z)),
                                voxels.groundTop((i32)std::floor(pp.x), (i32)std::floor(pp.z)));
                    std::fflush(stdout);
                }
            }
            if (std::getenv("WG_JITLOG")) {   // Test: Höhe, Boden, Tempo je Bild
                static int jn = 0;
                if (jn++ < 300 && jn > 60)
                    std::printf("JIT y=%.5f vis=%.5f air=%d fwd=%.4f camY=%.5f camX=%.5f dt=%.4f\n", player.position().y, player.visualPos().y, (int)player.airborne(),
                                player.fwdSpeed(), camera.position().y, camera.position().x, (f32)dt), std::fflush(stdout);
            }
            if (fe) {
                const glm::vec3 base = player.visualPos();
                const f32 hd = player.heading();
                const glm::vec3 fwd(std::sin(hd), 0.f, std::cos(hd));
                if (front.showFigure()) {
                    // wie in WoW: die Figur steht mittig vor der Kamera und schaut sie an
                    camera.lookAt(base + fwd * 3.4f + glm::vec3(0.f, 1.05f, 0.f), base + glm::vec3(0.f, 0.70f, 0.f) - fwd * 0.2f);
                } else {
                    // Einloggen: Kamera kreist langsam und hoch über dem Startort
                    const f32 ang = (f32)timeSec * 0.035f;
                    glm::vec3 c = base + glm::vec3(std::sin(ang) * 46.f, 22.f, std::cos(ang) * 46.f);
                    // nie im Berg: über dem Gelände unter der Kamera und auf halbem Weg zur Mitte bleiben
                    static f32 camLift = 0.f;
                    f32 need = 0.f;
                    for (const f32 t : { 0.f, 0.33f, 0.66f }) {
                        const glm::vec3 q = c + (base - c) * t;
                        need = std::max(need, (f32)(voxels.groundTop((i32)std::floor(q.x), (i32)std::floor(q.z)) + 1) + 8.f - (q.y + (1.f - t) * 0.f));
                    }
                    need = std::max(need, 0.f);
                    if (need > camLift) camLift += (need - camLift) * std::min(1.f, (f32)dt * 8.f);   // schnell hoch
                    else camLift += (need - camLift) * std::min(1.f, (f32)dt * 0.8f);                // langsam runter
                    c.y += camLift;
                    camera.lookAt(c, base + glm::vec3(0.f, 4.f, 0.f));
                }
            }
        } else if (!worldMap.isOpen() && !uiBlocks) {
            const bool fast = window.keyDown(SDL_SCANCODE_LSHIFT) || window.keyDown(SDL_SCANCODE_RSHIFT);
            camera.moveSpeed = fast ? 2000.f : 150.f;
            // rechte Maustaste gehalten: in Blickrichtung fliegen (Höhe ändern); sonst/linke Taste: waagerecht, nur umschauen
            camera.levelMove = !window.mouseButtonDown(SDL_BUTTON_RIGHT);
            camera.processKeyboard(
                window.keyDown(SDL_SCANCODE_W) || window.keyDown(SDL_SCANCODE_UP),
                window.keyDown(SDL_SCANCODE_S) || window.keyDown(SDL_SCANCODE_DOWN),
                window.keyDown(SDL_SCANCODE_A) || window.keyDown(SDL_SCANCODE_LEFT),
                window.keyDown(SDL_SCANCODE_D) || window.keyDown(SDL_SCANCODE_RIGHT),
                window.keyDown(SDL_SCANCODE_E) || window.keyDown(SDL_SCANCODE_PAGEUP),
                window.keyDown(SDL_SCANCODE_Q) || window.keyDown(SDL_SCANCODE_PAGEDOWN),
                dt);
            {   // nicht unter die Erde fliegen: mindestens 2 m über dem Gelände (Säulen rund um die Kamera)
                glm::vec3 c = camera.position();
                i32 top = INT_MIN;
                for (int dz = -1; dz <= 1; ++dz)
                    for (int dx = -1; dx <= 1; ++dx)
                        top = std::max(top, voxels.groundTop((i32)std::floor(c.x) + dx, (i32)std::floor(c.z) + dz));
                const f32 minY = (f32)(top + 1) + 2.f;
                if (c.y < minY) { c.y = minY; camera.setPosition(c); }
            }
            const bool look = window.mouseButtonDown(SDL_BUTTON_RIGHT) || window.mouseButtonDown(SDL_BUTTON_LEFT);
            SDL_SetRelativeMouseMode(look ? SDL_TRUE : SDL_FALSE);
            i32 dx = 0, dy = 0;
            window.mouseRelMotion(dx, dy);
            if (look) camera.processMouse(dx, dy);
        }
        if (worldReady) {
            // Orte in der Nähe (nur Namen: Schild an der Minikarte)
            if ((villageT += dt) > 0.7) {
                villageT = 0.0;
                const glm::vec3 fp = flying ? camera.position() : player.position();
                double la, lo; origin.toLatLon(fp, la, lo);
                settle.update(la, lo);
                coastMask.update(la, lo);
                rivers.update(la, lo);
                if (worldMap.isOpen() && worldMap.viewSpanDeg() < 6.0) {   // Karte: Flussdaten auch dort, wo man hinschaut
                    const glm::dvec2 mc = worldMap.viewCenter();
                    rivers.update(mc.x, mc.y);
                }
                {   // neue Küsten- oder Flusskacheln geladen: die Gegend neu bauen
                    static u32 seenCoast = 0, seenRivers = 0;
                    if (coastMask.version() != seenCoast || rivers.version() != seenRivers) {
                        seenCoast = coastMask.version();
                        seenRivers = rivers.version();
                        voxels.invalidateArea({ fp.x - 60000.f, fp.z - 60000.f, fp.x + 60000.f, fp.z + 60000.f });
                    }
                }
                std::vector<wg::Place> pl;
                settle.near({ fp.x, fp.z }, 4500.f, pl);
                std::sort(pl.begin(), pl.end(), [&](const wg::Place& a, const wg::Place& b) {
                    return glm::length(a.pos - glm::vec2(fp.x, fp.z)) < glm::length(b.pos - glm::vec2(fp.x, fp.z)); });
                {   // Ortsname für die Minikarte: in welchem Ort steht man (Einzugsbereich nach Größe)?
                    static const f32 kReach[5] = { 280.f, 650.f, 1400.f, 2600.f, 4200.f };
                    const wg::Place* here = nullptr; f32 bestScore = 1e9f;
                    for (const wg::Place& p : pl) {
                        const f32 d = glm::length(p.pos - glm::vec2(fp.x, fp.z));
                        const f32 reach = kReach[std::min<u8>(p.cls, 4)];
                        if (d > reach || p.name.empty()) continue;
                        const f32 score = d / reach;
                        if (score < bestScore) { bestScore = score; here = &p; }
                    }
                    worldMap.setPlaceName(here ? here->name : std::string());
                }
            }
            voxels.update(flying ? camera.position() : player.position());
            editSaveT += dt;
            if (editSaveT > 30.0) { editSaveT = 0.0; voxels.saveEdits(); if (inv.dirty) inv.save(); }
        }

        double camLat = 0, camLon = 0;
        origin.toLatLon(camera.position(), camLat, camLon);
        if (worldReady && (cloudGroundT += dt) > 3.0) { cloudGroundT = 0.0; clouds.setRegionGround(regionGround(player.position())); }
        if (worldReady) { clouds.update(dt, camera.position(), player.position().y); clouds.updateOro(world, origin, camera.position()); }
        if (worldReady) { double la, lo; origin.toLatLon(player.position(), la, lo); dayNight.latitude = la; dayNight.longitude = lo; dayNight.placed = true; }
        dayNight.update(dt);

        // ── Zeichnen ─────────────────────────────────────────
        f32 lod0 = 128.f, maxD = 20000.f;
        voxelView(gfx, lod0, maxD);
        // fern bis zum Rand der Wolkenschicht (sonst schneidet die Sichtweite/der Nebel die Wolken als Linie ab)
        const f32 farEnd = std::max(maxD * 1.05f, gfx.clouds ? wg::Clouds::kRadius * 0.95f : 0.f);
        const bgfx::ViewId VIEW_SHADOW = 0, VIEW_FAR = 1, VIEW_NEAR = 2;
        makeSceneFb();
        const u16 vw = sceneW, vh = sceneH;
        const bgfx::ViewId VIEW_DOWN = 3, VIEW_BLUR_H = 4, VIEW_BLUR_V = 5, VIEW_POST = 6;
        bgfx::setViewFrameBuffer(VIEW_FAR, sceneFb);
        bgfx::setViewFrameBuffer(VIEW_NEAR, sceneFb);
        auto proj = [&](f32 n, f32 f) { camera.nearPlane = n; camera.farPlane = f; return camera.projectionMatrix(); };
        const glm::mat4 view = camera.viewMatrix();
        constexpr f32 kSplit = 1500.f;   // Grenze nah/fern (eigener Tiefenbereich je Ansicht)

        renderer.setViewClear(VIEW_FAR, skyRgba);
        renderer.setViewRect(VIEW_FAR, 0, 0, vw, vh);
        const glm::mat4 projFar = proj(kSplit * 0.98f, farEnd);
        renderer.setViewTransform(VIEW_FAR, view, projFar);
        bgfx::setViewMode(VIEW_FAR, bgfx::ViewMode::Sequential);
        bgfx::touch(VIEW_FAR);
        bgfx::setViewClear(VIEW_NEAR, BGFX_CLEAR_DEPTH, 0, 1.f, 0);
        renderer.setViewRect(VIEW_NEAR, 0, 0, vw, vh);
        const glm::mat4 projNear = proj(0.08f, kSplit);
        renderer.setViewTransform(VIEW_NEAR, view, projNear);
        bgfx::touch(VIEW_NEAR);
        wg::Frustum frNear, frFar;
        frNear.set(projNear * view);
        frFar.set(projFar * view);

        {   // Himmel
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
            {   // Wolken im Himmel: Licht, Kamera, Muster (vor dem Himmel setzen)
                const f32 dimS = gfx.clouds ? clouds.sunDim() : 1.f;
                const float lcS[4] = { dayNight.lightColor.r * dimS, dayNight.lightColor.g * dimS, dayNight.lightColor.b * dimS, dayNight.ambient };
                bgfx::setUniform(u_lightColor, lcS);
                const glm::vec3 cp = camera.position();
                const float cpos[4] = { cp.x, cp.y, cp.z, 0.f };
                bgfx::setUniform(u_camPos, cpos);
                clouds.setShadeUniforms(u_cloud, u_cloudSh, timeSec, gfx.clouds != 0);
            }
            bgfx::setVertexBuffer(0, skyVb);
            if (bgfx::isValid(moonTex)) bgfx::setTexture(0, s_moonTex, moonTex);
            if (bgfx::isValid(starTex)) bgfx::setTexture(1, s_starTex, starTex);
            bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A);
            wg::Clouds::bindOro();
            bgfx::submit(VIEW_FAR, skyProgram);
        }

        // Schattenkarte: Figur und Blöcke um die Figur aus Sicht des Lichts
        // Matrix der Figur erst jetzt (nach Bewegung und Kamera) – sonst hinkt sie ein Bild hinterher und zittert
        // (in der Charakterauswahl mit ◀ ▶ drehbar)
        glm::mat4 figMat = player.worldMatrix();
        chests.setHandTorch(handTorch && figure.torchAmount() > 0.5f, figure.handPoint(figMat) + glm::vec3(0.f, 0.30f, 0.f), player.heading(), !player.firstPerson);   // Ich-Sicht: nur das Licht
        if (fe) figMat = glm::rotate(glm::translate(glm::mat4(1.f), player.visualPos()), player.heading() + front.turn, glm::vec3(0, 1, 0));
        const f32 shadowAmount = shadowsOk && worldReady && !flying ? dayNight.shadowStrength : 0.f;
        glm::mat4 shadowMtxKeep(1.f);
        {
            const glm::vec3 pp = player.position();
            const glm::vec3 L = dayNight.lightDir;
            const glm::vec3 upv = std::abs(L.y) > 0.99f ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0);
            kShadowHalf = gfx.shadows >= 4 ? 64.f : gfx.shadows == 3 ? 48.f : 36.f;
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
            shadowMtxKeep = shadowMtx;
            bgfx::setUniform(u_shadowMtx, &shadowMtx[0][0]);
            const float spar[4] = { shadowAmount, 1.f / kShadowSize, pp.x, pp.z };
            const float srng[4] = { kShadowHalf * 0.7f, kShadowHalf * 0.95f, gfx.shadows <= 1 ? 0.f : gfx.shadows >= 4 ? 2.f : 1.f, 0.f };
            bgfx::setUniform(u_shadowParams, spar);
            bgfx::setUniform(u_shadowRange, srng);
            if (shadowsOk) {
                bgfx::setViewFrameBuffer(VIEW_SHADOW, shadowFb);
                bgfx::setViewRect(VIEW_SHADOW, 0, 0, kShadowSize, kShadowSize);
                bgfx::setViewClear(VIEW_SHADOW, BGFX_CLEAR_DEPTH, 0, 1.f, 0);
                bgfx::setViewTransform(VIEW_SHADOW, &lv[0][0], &lp[0][0]);
                bgfx::touch(VIEW_SHADOW);
                if (shadowAmount > 0.f) {
                    wg::enableShadowBinding(false);
                    if (!std::getenv("WG_NOSH2")) figure.drawDepth(VIEW_SHADOW, shadowFigureProgram, figMat);
                    if (!fe) animals.drawDepth(VIEW_SHADOW, shadowFigureProgram, player.position(), 45.f);
                    if (!fe) chests.drawDepth(VIEW_SHADOW, shadowFigureProgram, player.position(), 45.f);
                    if (!fe) monsters.drawDepth(VIEW_SHADOW, shadowFigureProgram, player.position(), 45.f);
                    if (!fe && vendor.placed && vendorFig.valid())
                        vendorFig.drawDepth(VIEW_SHADOW, shadowFigureProgram, glm::rotate(glm::translate(glm::mat4(1.f), vendor.pos), vendor.yaw, glm::vec3(0, 1, 0)));
                    if (!std::getenv("WG_NOSH2")) voxels.drawShadow(VIEW_SHADOW, shadowBlockProgram, pp, kShadowHalf * 1.2f);
                    wg::enableShadowBinding(true);
                }
            }
        }

        {   // Fackeln und Feuer (Echtzeit-Licht) und Himmelslicht der Figuren (in Höhlen dunkel)
            glm::vec4 L[wg::Chests::kMaxLights + 1] = {}, LC[wg::Chests::kMaxLights] = {};
            const int nl = (worldReady && !fe) ? chests.lights(camera.position(), L, LC) : 0;
            bgfx::setUniform(u_lightCol, &LC[0][0], wg::Chests::kMaxLights);
            f32 skyF = 1.f;
            if (worldReady && !fe) {
                const glm::vec3 pp = player.position();
                const i32 gt = voxels.groundTop((i32)std::floor(pp.x), (i32)std::floor(pp.z));
                skyF = std::clamp(1.f - ((f32)gt - pp.y) / 6.f, 0.f, 1.f);
            }
            L[wg::Chests::kMaxLights] = glm::vec4((f32)nl, skyF, 0.f, 0.f);
            { const float lv[4] = { (f32)wg::TLava, 0.f, 0.f, 0.f }; bgfx::setUniform(u_lava, lv); }
            bgfx::setUniform(u_lights, &L[0][0], wg::Chests::kMaxLights + 1);
        }
        if (worldReady) {
            const glm::vec3 lightDir = dayNight.lightDir;
            const float ld[4] = { lightDir.x, lightDir.y, lightDir.z, 0.f };
            const f32 dim = gfx.clouds ? clouds.sunDim() : 1.f;   // stärker bewölkt: etwas trüber
            const float lc[4] = { dayNight.lightColor.r * dim, dayNight.lightColor.g * dim, dayNight.lightColor.b * dim, dayNight.ambient };
            const glm::vec3 cp = camera.position();
            const float cpos[4] = { cp.x, cp.y, cp.z, 0.f };
            // Dunst am Rand der Sicht; mit Nebel (Einstellung) früher und dichter
            const f32 hk = gfx.hazeScale();   // Dunst/Unschärfe in der Ferne (0 = ganz weg)
            const f32 fs = gfx.fog > 0 ? maxD * 0.20f : hk <= 0.f ? maxD * 0.85f : maxD * 0.40f;
            const float fogP[4] = { fs, maxD * 0.95f, 1.f, hk };
            {   // Wasser: Figur (Schaumringe), Ursprung (Meerestiefe), Qualität, kein Loch
                const glm::vec3 pp = player.position();
                // Ringe nur, wenn die Figur wirklich im Wasser steht (Füße im Wasserblock), sanft ein- und ausblenden
                static f32 wet = 0.f;
                const bool inWaterNow = voxels.blockAt((i32)std::floor(pp.x), (i32)std::floor(pp.y + 0.15f), (i32)std::floor(pp.z)) == wg::BWater;
                wet += ((inWaterNow ? 1.f : 0.f) - wet) * (1.f - std::exp(-(f32)dt * 4.f));
                const float up[4] = { pp.x, pp.y, pp.z, wet };
                const float geo[4] = { (f32)origin.lat0, (f32)origin.lon0, (f32)(1.0 / origin.metersPerDegLat), (f32)(1.0 / origin.metersPerDegLon) };
                const float qual[4] = { 2.f, 2.f, 0.f, 0.f };
                const float noHole[4] = { 1e30f, 1e30f, -1e30f, -1e30f };
                bgfx::setUniform(u_player, up);
                bgfx::setUniform(u_geo, geo);
                bgfx::setUniform(u_quality, qual);
                bgfx::setUniform(u_holeRect, noHole);
            }
            bgfx::setUniform(u_lightDir, ld);
            bgfx::setUniform(u_lightColor, lc);
            bgfx::setUniform(u_camPos, cpos);
            bgfx::setUniform(u_fogParams, fogP);
            { const glm::vec4 wr = footpaths.rect(); bgfx::setUniform(u_wearRect, &wr[0]); }
            bgfx::setUniform(u_hl, hl);
            {   // Kamera unter Wasser: wie tief, wo ist der Spiegel? (für trübe Sicht in der Tiefe)
                const glm::vec3 c = camera.position();
                const i32 ix = (i32)std::floor(c.x), iz = (i32)std::floor(c.z);
                i32 iy = (i32)std::floor(c.y + 0.15f);
                f32 uw[4] = { 0.f, 0.f, 0.f, 0.f };
                if (voxels.blockAt(ix, iy, iz) == wg::BWater) {
                    while (iy < (i32)std::floor(c.y) + 400 && voxels.blockAt(ix, iy + 1, iz) == wg::BWater) ++iy;
                    const f32 surf = (f32)(iy + 1) - 0.10f;
                    uw[0] = 1.f; uw[1] = std::max(surf - c.y, 0.f); uw[2] = surf;
                }
                bgfx::setUniform(u_uw, uw);
            }
            {   // Schattenwerte direkt vor den Blöcken (gelten sicher für alle folgenden Zeichnungen)
                const glm::vec3 pp = player.position();
                const float spar[4] = { shadowAmount, 1.f / kShadowSize, pp.x, pp.z };
                const float srng[4] = { kShadowHalf * 0.7f, kShadowHalf * 0.95f, gfx.shadows <= 1 ? 0.f : gfx.shadows >= 4 ? 2.f : 1.f, 0.f };
                bgfx::setUniform(u_shadowParams, spar);
                bgfx::setUniform(u_shadowRange, srng);
                bgfx::setUniform(u_shadowMtx, &shadowMtxKeep[0][0]);
            }
            const float tm[4] = { timeSec, 0, 0, 0 };
            bgfx::setUniform(u_time, tm);
            clouds.setShadeUniforms(u_cloud, u_cloudSh, timeSec, gfx.clouds != 0);

            static const char* skip = std::getenv("WG_SKIP");   // Test: Teile weglassen (Messung)
            auto skipped = [&](const char* n) { return skip && std::strstr(skip, n); };
            if (!skipped("vox")) voxels.draw(VIEW_FAR, blockProgram, frFar, cp, kSplit * 0.98f, farEnd);
            if (!skipped("water")) voxels.drawWater(VIEW_FAR, waterProgram, frFar, cp, kSplit * 0.98f, farEnd);
            // (die flache Wolkenfläche ist ersetzt durch Wolken mit Volumen in Himmel, Blöcken und Wasser)
            if (!skipped("vox")) voxels.draw(VIEW_NEAR, blockProgram, frNear, cp, 0.f, kSplit);
            if (!skipped("fig") && !player.firstPerson && !fe) figure.draw(VIEW_NEAR, figureProgram, figMat);   // Ich-Sicht: Figur unsichtbar (Schatten bleibt)
            if (!skipped("fig") && !fe) animals.draw(VIEW_NEAR, figureProgram, cp, 160.f);
            if (!skipped("fig") && !fe) chests.draw(VIEW_NEAR, figureProgram, cp, 140.f);
            if (!skipped("fig") && !fe) monsters.draw(VIEW_NEAR, figureProgram, cp, 120.f);
            if (!skipped("fig") && !fe && vendor.placed && vendorFig.valid())
                vendorFig.draw(VIEW_NEAR, figureProgram, glm::rotate(glm::translate(glm::mat4(1.f), vendor.pos), vendor.yaw, glm::vec3(0, 1, 0)));
            if (!fe) {   // Feuer und Rauch als Partikel (durchscheinend, nach allem Festen)
                const f32 amb = std::clamp((dayNight.lightColor.r + dayNight.lightColor.g + dayNight.lightColor.b) / 3.f + dayNight.ambient * 0.5f, 0.f, 1.f);
                chests.drawParticles(VIEW_NEAR, cp, camera.forward(), amb);
            }
            if (!skipped("water")) voxels.drawWater(VIEW_NEAR, waterProgram, frNear, cp, 0.f, kSplit);   // durchsichtig: zuletzt
        }

        // ── Glanz/Tiefenwirkung ──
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
        {
            bgfx::setViewFrameBuffer(VIEW_POST, BGFX_INVALID_HANDLE);
            bgfx::setViewRect(VIEW_POST, 0, 0, (u16)renderer.width(), (u16)renderer.height());
            bgfx::setViewClear(VIEW_POST, BGFX_CLEAR_NONE);
            bgfx::touch(VIEW_POST);
            if (bgfx::isValid(postProgram)) {
                const f32 up = (f32)renderer.width() / (f32)std::max<u16>(sceneW, 1);
                const float pp[4] = { 1.f / sceneW, 1.f / sceneH, gfx.fxaa() ? 1.f : 0.f, std::clamp((up - 1.f) * 0.9f, 0.f, 0.45f) };
                bgfx::setUniform(u_post, pp);
                static const char* gEnv = std::getenv("WG_GRADE");
                float gr[4] = { look ? 1.f : 0.f, 0.35f, 0.55f, 0.45f };
                if (gEnv) std::sscanf(gEnv, "%f,%f,%f", &gr[1], &gr[2], &gr[3]);
                bgfx::setUniform(u_grade, gr);
                {   // Kamera im Wasser? weich ein- und ausblenden
                    const glm::vec3 c = camera.position();
                    const bool inW = worldReady && voxels.blockAt((i32)std::floor(c.x), (i32)std::floor(c.y + 0.15f), (i32)std::floor(c.z)) == wg::BWater;
                    underwater += ((inW ? 1.f : 0.f) - underwater) * (1.f - std::exp(-dt * 25.f));
                    // Tiefe unter der Oberfläche: nach oben zählen, bis kein Wasser mehr kommt
                    f32 camDepth = 0.f;
                    if (inW) {
                        i32 y = (i32)std::floor(c.y + 0.15f);
                        const i32 bx = (i32)std::floor(c.x), bz = (i32)std::floor(c.z);
                        int k = 0;
                        while (k < 400 && voxels.blockAt(bx, y + 1, bz) == wg::BWater) { ++y; ++k; }
                        camDepth = (f32)(y + 1) - 0.10f - c.y;
                        if (k >= 400) camDepth = 400.f;
                    }
                    const float uw[4] = { underwater, timeSec, camDepth, 0.f };   // sofort, ohne Nachlauf (sonst kurz heller Grund)
                    bgfx::setUniform(u_water, uw);
                }
                bgfx::setTexture(0, s_scene, sceneColor);
                bgfx::setTexture(1, s_blur, look ? blurTex[2] : sceneColor);
                bgfx::setVertexBuffer(0, postVb);
                bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A);
                bgfx::submit(VIEW_POST, postProgram);
            }
        }

        // ── Oberfläche: Minikarte / Weltkarte / Schnellwahl ──
        if (worldReady && !fe) {
            worldMap.update(pLat, pLon, dt);
            {   // Uhr unter der Minikarte: Ortszeit an der Stelle der Figur
                const f64 hh = dayNight.clockHours();
                const int mins = (int)std::floor(hh * 60.0) % (24 * 60);
                char buf[16];
                std::snprintf(buf, sizeof buf, "%02d:%02d", mins / 60, mins % 60);
                worldMap.setClock(buf);
            }
            const f32 hd = player.heading();
            const f32 mapAngle = std::atan2(std::sin(hd), -std::cos(hd));
            ui.begin(7, sw, sh);
            if (worldMap.isOpen()) {
                worldMap.drawMap(ui, sw, sh, pLat, pLon, mapAngle);
                if (uiFont.valid()) {   // Quellenhinweis (Pflicht der Lizenz ODbL)
                    const std::string src = "Ortsnamen © OpenStreetMap-Mitwirkende (ODbL), Overture Maps · Flüsse: RiverATLAS (HydroATLAS), CC-BY 4.0";
                    const f32 px = std::round(std::clamp((f32)sh * 0.016f, 11.f, 18.f));
                    wg::TextStyle ts;
                    uiFont.draw(ui, (f32)sw - uiFont.measure(src, px) - px, (f32)sh - px * 1.6f, px, src, ts);
                }
            }
            else {
                worldMap.drawMinimap(ui, sw, sh, pLat, pLon, mapAngle);
                // Leiste unten in der Mitte, darüber (E) die Tasche
                const f32 slot = std::round(std::clamp((f32)sh * 0.055f, 40.f, 76.f)), gap = std::round(slot * 0.12f);
                const f32 total = 9.f * slot + 8.f * gap, x0 = std::round(((f32)sw - total) * 0.5f), y0 = (f32)sh - slot - std::round(slot * 0.55f);
                f32 mx = 0.f, my = 0.f;
                window.mousePosPixels(mx, my);
                int hover = -1;
                auto drawItem = [&](f32 x, f32 y, f32 sz, const wg::ItemStack& st) {
                    if (st.empty()) return;
                    if (wg::isGear(st.id)) { wg::CharWindow::drawGearIcon(ui, x, y, sz, st.id); return; }
                    if (st.id >= wg::BCount) return;
                    const wg::BlockInfo& bi = wg::kBlocks[st.id];
                    const u8 layer = wg::isLog(st.id) ? bi.side : bi.top;
                    glm::vec4 tint(1.f);
                    if (wg::isLeaf(st.id)) tint = st.id == wg::BLeafAutumn ? glm::vec4(1.f, 0.62f, 0.25f, 1.f) : glm::vec4(0.62f, 0.80f, 0.48f, 1.f);
                    const f32 pad = std::round(sz * 0.08f);
                    ui.rect(x + pad, y + pad, sz - 2.f * pad, sz - 2.f * pad, tint, layerIcon[layer]);
                    if (st.count > 1 && uiFont.valid()) {
                        wg::TextStyle ts; ts.outlineWidth = 0.22f;
                        const std::string n = std::to_string(st.count);
                        const f32 px = std::round(sz * 0.36f);
                        uiFont.draw(ui, x + sz - uiFont.measure(n, px) - pad * 0.6f, y + sz - px * 1.05f, px, n, ts);
                    }
                };
                auto drawSlot = [&](int i, f32 x, f32 y, f32 sz, bool sel) {
                    const f32 b = sel ? std::round(sz * 0.09f) : std::round(sz * 0.05f);
                    ui.rect(x - b, y - b, sz + 2.f * b, sz + 2.f * b, sel ? glm::vec4(0.95f, 0.25f, 0.30f, 1.f) : glm::vec4(0.08f, 0.11f, 0.15f, 0.85f));
                    ui.rect(x, y, sz, sz, glm::vec4(0.30f, 0.25f, 0.21f, 0.75f));
                    if (mx >= x && mx < x + sz && my >= y && my < y + sz) hover = i;
                    drawItem(x, y, sz, inv.slot[i]);
                };
                {   // Verzierung: Steinrahmen wie im Menü, an beiden Enden drehende Kupfer-Zahnräder
                    const f32 pad = std::round(slot * 0.34f);
                    const f32 cy = y0 + slot * 0.5f;
                    for (const f32 sd : { -1.f, 1.f }) {
                        const f32 ex = sd < 0.f ? x0 - pad : x0 + total + pad;
                        // großes Rad halb hinter dem Rahmen, kleines greift oben ein (dreht gegenläufig)
                        ui.image({ ex + sd * slot * 0.10f, cy }, glm::vec2(slot * 1.55f), sd * (f32)timeSec * 0.35f, menu.gearTex(), { 1, 1, 1, 1 });
                        ui.image({ ex + sd * slot * 0.78f, cy - slot * 0.62f }, glm::vec2(slot * 0.95f),
                                 -sd * (f32)timeSec * 0.35f * 1.55f / 0.95f + 0.2f, menu.gearTex(), { 1, 1, 1, 1 });
                    }
                    ui.nineSlice(x0 - pad, y0 - pad, total + 2.f * pad, slot + 2.f * pad, menu.panelTex(), { 256, 256 }, 72.f,
                                 std::round(slot * 0.62f), { 1, 1, 1, 1 });
                    // Kupferkappen an den Enden mit Niete
                    for (const f32 sd : { -1.f, 1.f }) {
                        const f32 w = std::round(slot * 0.22f), h = slot + pad * 1.2f;
                        const f32 ex = sd < 0.f ? x0 - pad - w * 0.5f : x0 + total + pad - w * 0.5f;
                        ui.rect(ex, cy - h * 0.5f, w, h, glm::vec4(0.55f, 0.30f, 0.16f, 1.f));
                        ui.rect(ex + w * 0.18f, cy - h * 0.5f + w * 0.18f, w * 0.30f, h - w * 0.36f, glm::vec4(0.86f, 0.56f, 0.32f, 0.9f));
                        ui.rect(ex + w * 0.25f, cy - w * 0.25f, w * 0.5f, w * 0.5f, glm::vec4(0.95f, 0.78f, 0.50f, 1.f));
                    }
                }
                if (uiFont.valid()) {   // Hinweis an der Kiste und Meldungen zur Beute
                    wg::TextStyle ts; ts.outlineWidth = 0.22f;
                    const f32 tp = std::round(slot * 0.36f);
                    {   // am Zeiger: Hinweis über einer Kiste, beim Öffnen Zahnrad und kleiner Ladebalken
                        f32 cx = 0.f, cy = 0.f;
                        window.mousePosPixels(cx, cy);
                        if (chestOpening >= 0) { cx = rmbX; cy = rmbY; }
                        const f32 g = std::round(slot * 0.62f);
                        if (chestOpening >= 0) {
                            const f32 k = std::clamp(chestOpenT / 3.f, 0.f, 1.f);
                            ui.image({ cx + g * 0.9f, cy + g * 0.2f }, glm::vec2(g), (f32)timeSec * 3.2f, menu.gearTex(), { 1, 1, 1, 1 });
                            const f32 bw = std::round(g * 2.1f), bh = std::max(5.f, std::round(g * 0.16f)), bx = cx + g * 0.35f, by = cy + g * 0.85f;
                            ui.rect(bx - 2.f, by - 2.f, bw + 4.f, bh + 4.f, glm::vec4(0.10f, 0.07f, 0.05f, 0.9f));
                            ui.rect(bx, by, bw, bh, glm::vec4(0.20f, 0.16f, 0.13f, 0.95f));
                            ui.rect(bx, by, bw * k, bh, glm::vec4(0.86f, 0.50f, 0.24f, 1.f));   // Kupfer
                        } else if (chestHover >= 0) {
                            // eigener Zeiger über einer Kiste: kleine Truhe, deren Deckel auf- und zuklappt, ein Zahnrad dreht sich,
                            // Funkeln – man sieht sofort: hier lässt sich etwas öffnen
                            const f32 u = std::round(slot * 0.07f);   // Kunstpixel
                            const f32 tt = (f32)timeSec;
                            const f32 bob = std::round(std::sin(tt * 5.f) * u * 0.8f);
                            const f32 ox = cx - 4.f * u, oy = cy - 4.f * u + bob;
                            auto px = [&](f32 a, f32 b, f32 w, f32 h, const glm::vec4& col) { ui.rect(ox + a * u, oy + b * u, w * u, h * u, col); };
                            const glm::vec4 wood(0.55f, 0.33f, 0.16f, 1.f), dark(0.30f, 0.17f, 0.08f, 1.f), gold(0.98f, 0.78f, 0.28f, 1.f), black(0.06f, 0.04f, 0.03f, 1.f);
                            const f32 lid = std::max(0.f, std::sin(tt * 3.2f)) * 3.f;   // Deckel hebt sich
                            px(-0.5f, 3.5f, 9.f, 6.f, black);                 // Umriss Rumpf
                            px(0, 4, 8, 5, wood); px(0, 6, 8, 1, gold); px(3.5f, 5.5f, 1, 2, gold);   // Rumpf, Band, Schloss
                            px(-0.5f, 0.5f - lid, 9.f, 3.5f, black);          // Deckel
                            px(0, 1.f - lid, 8, 2.5f, dark); px(0, 1.f - lid, 8, 0.8f, wood);
                            if (lid > 0.5f) px(1, 3.5f - lid * 0.4f, 6, lid * 0.6f, glm::vec4(1.f, 0.85f, 0.35f, 0.9f));   // Schimmer aus der Kiste
                            ui.image({ ox + 10.f * u, oy + 8.f * u }, glm::vec2(u * 6.f), tt * 2.2f, menu.gearTex(), { 1, 1, 1, 1 });
                            for (int k = 0; k < 3; ++k) {   // Funkeln
                                const f32 ph = std::fmod(tt * 1.4f + (f32)k * 0.33f, 1.f);
                                const f32 sx = (f32)((k * 5) % 9) - 0.5f, sy = -1.5f - ph * 4.f;
                                px(sx, sy, 1, 1, glm::vec4(1.f, 0.95f, 0.6f, 1.f - ph));
                            }
                        }
                        if (vendorHover && chestOpening < 0 && chestHover < 0) {   // über dem Händler: ein paar kleine Münzen (Gold, Silber, Kupfer) hüpfen und drehen sich
                            const f32 u = std::round(slot * 0.07f);
                            const f32 tt = (f32)timeSec;
                            const glm::vec4 col[3] = { { 0.98f, 0.80f, 0.25f, 1.f }, { 0.86f, 0.88f, 0.92f, 1.f }, { 0.86f, 0.50f, 0.26f, 1.f } };
                            for (int k = 0; k < 3; ++k) {
                                const f32 ph = tt * 4.f + (f32)k * 2.1f;
                                const f32 hop = std::abs(std::sin(ph)) * u * 4.f;
                                const f32 wdt = std::max(0.25f, std::abs(std::cos(tt * 3.f + (f32)k))) * 5.f * u;   // dreht sich (schmaler)
                                const f32 x = cx + (f32)k * 5.5f * u + (5.f * u - wdt) * 0.5f, y = cy - hop + (f32)(k % 2) * 2.f * u;
                                // runde Münze (gedreht: schmaler), Rand, Glanz
                                ui.rect(x + wdt * 0.2f - u * 0.5f, y - u * 0.5f, wdt * 0.6f + u, 6.f * u, glm::vec4(0.15f, 0.10f, 0.04f, 0.9f));
                                ui.rect(x - u * 0.5f, y + u * 0.8f, wdt + u, 3.4f * u + u, glm::vec4(0.15f, 0.10f, 0.04f, 0.9f));
                                ui.rect(x + wdt * 0.2f, y, wdt * 0.6f, 5.f * u, col[k]);
                                ui.rect(x, y + u * 1.2f, wdt, 2.6f * u, col[k]);
                                ui.rect(x + wdt * 0.3f, y + u, wdt * 0.25f, u * 1.2f, glm::vec4(1.f, 1.f, 1.f, 0.55f));   // Glanz
                            }
                            wg::TextStyle th = ts; th.color = glm::vec4(1.f, 0.92f, 0.70f, 1.f);
                            uiFont.draw(ui, cx + 18.f * u, cy - u, tp * 0.8f, "Rechtsklick – handeln", th);
                        }
                        SDL_ShowCursor(chestHover >= 0 || vendorHover ? SDL_DISABLE : SDL_ENABLE);   // beim Öffnen bleibt der normale Zeiger   // dort ersetzt das eigene Bild den Zeiger
                    }
                    // Geldbetrag mit kleinen Münzen (Gold, Silber, Kupfer); gibt die Breite zurück
                    auto drawMoney = [&](f32 x, f32 y, f32 px, u32 c, bool draw) {
                        const u32 v[3] = { c / 10000, (c / 100) % 100, c % 100 };
                        const glm::vec4 col[3] = { { 0.98f, 0.80f, 0.25f, 1.f }, { 0.86f, 0.88f, 0.92f, 1.f }, { 0.86f, 0.50f, 0.26f, 1.f } };
                        f32 cx2 = x;
                        bool any = false;
                        for (int k = 0; k < 3; ++k) {
                            if (!v[k] && !(k == 2 && !any)) continue;
                            any = true;
                            const std::string n = std::to_string(v[k]);
                            if (draw) { wg::TextStyle tm = ts; tm.color = glm::vec4(1.f, 0.97f, 0.9f, 1.f); uiFont.draw(ui, cx2, y, px, n, tm); }
                            cx2 += uiFont.measure(n, px) + px * 0.15f;
                            const f32 cs = px * 0.62f, cy2 = y + px * 0.22f;
                            if (draw) {   // kleine runde Münze mit Rand und Glanz
                                const glm::vec4 rim(0.15f, 0.10f, 0.04f, 0.95f), dk(glm::vec3(col[k]) * 0.7f, 1.f);
                                auto disc = [&](f32 x, f32 y, f32 d, const glm::vec4& c4) {
                                    ui.rect(x + d * 0.25f, y, d * 0.5f, d, c4);
                                    ui.rect(x, y + d * 0.25f, d, d * 0.5f, c4);
                                    ui.rect(x + d * 0.12f, y + d * 0.12f, d * 0.76f, d * 0.76f, c4);
                                };
                                disc(cx2 - 1.f, cy2 - 1.f, cs + 2.f, rim);
                                disc(cx2, cy2, cs, dk);
                                disc(cx2 + cs * 0.14f, cy2 + cs * 0.14f, cs * 0.72f, col[k]);
                                ui.rect(cx2 + cs * 0.3f, cy2 + cs * 0.22f, cs * 0.22f, cs * 0.18f, glm::vec4(1.f, 1.f, 1.f, 0.6f));
                            }
                            cx2 += cs + px * 0.45f;
                        }
                        return cx2 - x;
                    };
                    if (vendorOpen) {   // Händlerfenster: Rechtsklick kauft, Rechtsklick in der Tasche verkauft
                        glm::vec4 vpnl, vs[8], vc;
                        vendorLayout(sw, sh, vpnl, vs, vc);
                        ui.nineSlice(vpnl.x, vpnl.y, vpnl.z, vpnl.w, menu.panelTex(), { 256, 256 }, 72.f, std::round(slot * 0.62f), { 1, 1, 1, 0.97f });
                        {
                            const f32 tw = vpnl.z * 0.7f, th = std::round(slot * 0.62f), tx = vpnl.x + (vpnl.z - tw) * 0.5f, tyy = vpnl.y - th * 0.45f;
                            ui.image({ tx, tyy + th * 0.5f }, glm::vec2(th * 1.1f), (f32)timeSec * 0.3f, menu.gearTex(), { 1, 1, 1, 1 });
                            ui.image({ tx + tw, tyy + th * 0.5f }, glm::vec2(th * 0.9f), -(f32)timeSec * 0.37f, menu.gearTex(), { 1, 1, 1, 1 });
                            ui.nineSlice(tx, tyy, tw, th, menu.plaqueTex(), { 320, 96 }, 44.f, std::round(th * 0.55f), { 1, 1, 1, 1 });
                            wg::TextStyle plq; plq.color = { 0.08f, 0.13f, 0.20f, 1.f }; plq.outline = { 0.92f, 0.97f, 1.f, 0.55f }; plq.outlineWidth = 0.06f;
                            menu.titleFont().drawCentered(ui, tx + tw * 0.5f, tyy + th * 0.5f, std::round(th * 0.48f), "Brömmels Tüftelladen", plq);
                        }
                        f32 vmx = 0.f, vmy = 0.f;
                        window.mousePosPixels(vmx, vmy);
                        const bool rD = window.mouseButtonDown(SDL_BUTTON_RIGHT), lD = window.mouseButtonDown(SDL_BUTTON_LEFT);
                        static bool vPrevR = false, vPrevL = false;
                        const bool rP = rD && !vPrevR, lP = lD && !vPrevL;
                        vPrevR = rD; vPrevL = lD;
                        int hk = -1;
                        for (int k = 0; k < 8; ++k) {
                            const glm::vec4& r = vs[k];
                            const bool hov = vmx >= r.x && vmx < r.x + r.z && vmy >= r.y && vmy < r.y + r.w;
                            if (hov) hk = k;
                            const wg::GearDef* d = wg::gearDef(kWares[k]);
                            const glm::vec3 qc = d ? wg::qualityColor(d->quality) : glm::vec3(0.5f);
                            ui.rect(r.x - 2.f, r.y - 2.f, r.z + 4.f, r.w + 4.f, glm::vec4(qc * (hov ? 1.f : 0.7f), 1.f));
                            ui.rect(r.x, r.y, r.z, r.w, glm::vec4(0.12f, 0.10f, 0.09f, 0.95f));
                            wg::CharWindow::drawGearIcon(ui, r.x, r.y, r.z, kWares[k]);
                            if (d) drawMoney(r.x, r.y + r.w + tp * 0.1f, tp * 0.62f, wg::gearBuyPrice(*d), true);
                        }
                        // eigenes Geld unten
                        {
                            const f32 my2 = vpnl.y + vpnl.w - slot * 0.95f;
                            wg::TextStyle tl = ts; tl.color = glm::vec4(0.85f, 0.88f, 0.94f, 1.f);
                            uiFont.draw(ui, vs[0].x, my2, tp * 0.8f, "Dein Geld:", tl);
                            drawMoney(vs[0].x + uiFont.measure("Dein Geld:", tp * 0.8f) + tp * 0.4f, my2, tp * 0.8f, money(), true);
                        }
                        (void)vc;
                        const glm::vec4 vcx = closeRectOf(vpnl, slot);
                        const bool overX = vmx >= vcx.x && vmx < vcx.x + vcx.z && vmy >= vcx.y && vmy < vcx.y + vcx.w;
                        drawCloseX(vendorX, vcx);
                        if ((lP || rP) && overX) vendorOpen = false;
                        else if (rP && hk >= 0) {   // kaufen
                            const wg::GearDef* d = wg::gearDef(kWares[hk]);
                            const u32 price = d ? wg::gearBuyPrice(*d) : 0;
                            if (d && money() < price) {
                                const std::string m = "Nicht genug Geld.";
                                auto it = std::find_if(toasts.begin(), toasts.end(), [&](const Toast& t) { return t.text == m; });
                                if (it != toasts.end()) it->t = 0.f; else toasts.push_back({ m, glm::vec3(1.f, 0.22f, 0.18f), 0.f });
                            } else if (d && inv.add(d->id)) {
                                money() -= price; chars.save(); inv.dirty = true;
                                toasts.push_back({ std::string("Gekauft: ") + d->name + " für " + fmtMoney(price), wg::qualityColor(d->quality), 0.f });
                            } else if (d) {
                                const std::string m = "Deine Tasche ist voll.";
                                auto it = std::find_if(toasts.begin(), toasts.end(), [&](const Toast& t) { return t.text == m; });
                                if (it != toasts.end()) it->t = 0.f; else toasts.push_back({ m, glm::vec3(1.f, 0.22f, 0.18f), 0.f });
                            }
                        }
                        if (hk >= 0) {   // Tooltip mit Preis
                            if (const wg::GearDef* d = wg::gearDef(kWares[hk])) {
                                const std::string l2 = std::string(wg::gearSlotName(d->slot)) + "  ·  " + wg::qualityName(d->quality);
                                const f32 w = std::max(uiFont.measure(d->name, tp), uiFont.measure(l2, tp * 0.7f)) + tp;
                                ui.rect(vmx + 14.f, vmy + 12.f, w, tp * 2.2f, glm::vec4(0.04f, 0.05f, 0.08f, 0.92f));
                                ui.rect(vmx + 14.f, vmy + 12.f, w, 2.f, glm::vec4(wg::qualityColor(d->quality), 1.f));
                                wg::TextStyle tn = ts; tn.color = glm::vec4(wg::qualityColor(d->quality), 1.f);
                                uiFont.draw(ui, vmx + 14.f + tp * 0.5f, vmy + 15.f, tp, d->name, tn);
                                wg::TextStyle ti = ts; ti.color = glm::vec4(0.80f, 0.84f, 0.90f, 1.f);
                                uiFont.draw(ui, vmx + 14.f + tp * 0.5f, vmy + 15.f + tp * 1.1f, tp * 0.7f, l2, ti);
                            }
                        }
                    }
                    if (lootChest >= 0) {   // Beutefenster: Rechtsklick nimmt ein Stück, Umschalt + Klick nimmt alles
                        const std::vector<u8> items = chests.items(lootChest);
                        const int n = (int)items.size();
                        glm::vec4 lp, ls[4], lc;
                        lootLayout(sw, sh, std::max(n, 1), lp, ls, lc);
                        static const char* kMatName[8] = { "Holzkiste", "Eisenkiste", "Steinkiste", "Goldkiste", "Silberkiste", "Kupferkiste", "Kristallkiste", "Strandgutkiste" };
                        static const int kRank[8] = { 1, 3, 4, 7, 6, 5, 8, 2 };
                        const int mat = chests.materialOf(lootChest);
                        ui.nineSlice(lp.x, lp.y, lp.z, lp.w, menu.panelTex(), { 256, 256 }, 72.f, std::round(slot * 0.62f), { 1, 1, 1, 0.97f });
                        {
                            const f32 tw = lp.z * 0.86f, th = std::round(slot * 0.58f), tx = lp.x + (lp.z - tw) * 0.5f, tyy = lp.y - th * 0.45f;
                            ui.image({ tx, tyy + th * 0.5f }, glm::vec2(th * 1.1f), (f32)timeSec * 0.3f, menu.gearTex(), { 1, 1, 1, 1 });
                            ui.nineSlice(tx, tyy, tw, th, menu.plaqueTex(), { 320, 96 }, 44.f, std::round(th * 0.55f), { 1, 1, 1, 1 });
                            wg::TextStyle plq; plq.color = { 0.08f, 0.13f, 0.20f, 1.f }; plq.outline = { 0.92f, 0.97f, 1.f, 0.55f }; plq.outlineWidth = 0.06f;
                            const std::string title = std::string(kMatName[mat]) + "  (" + std::to_string(kRank[mat]) + ")";
                            menu.titleFont().drawCentered(ui, tx + tw * 0.5f, tyy + th * 0.5f, std::round(th * 0.46f), title, plq);
                        }
                        f32 lmx = 0.f, lmy = 0.f;
                        window.mousePosPixels(lmx, lmy);
                        const bool lD = window.mouseButtonDown(SDL_BUTTON_LEFT), rD = window.mouseButtonDown(SDL_BUTTON_RIGHT);
                        const bool lP = lD && !lootPrevL, rP = rD && !lootPrevR;
                        lootPrevL = lD; lootPrevR = rD;
                        const bool shift = window.keyDown(SDL_SCANCODE_LSHIFT) || window.keyDown(SDL_SCANCODE_RSHIFT);
                        int hoverK = -1;
                        for (int k = 0; k < n; ++k) {
                            const glm::vec4& r = ls[k];
                            const bool hov = lmx >= r.x && lmx < r.x + r.z && lmy >= r.y && lmy < r.y + r.w;
                            if (hov) hoverK = k;
                            const wg::GearDef* d = wg::gearDef(items[(size_t)k]);
                            const glm::vec3 qc = d ? wg::qualityColor(d->quality) : glm::vec3(0.5f);
                            ui.rect(r.x - 2.f, r.y - 2.f, r.z + 4.f, r.w + 4.f, glm::vec4(qc * (hov ? 1.f : 0.7f), 1.f));
                            ui.rect(r.x, r.y, r.z, r.w, glm::vec4(0.12f, 0.10f, 0.09f, 0.95f));
                            wg::CharWindow::drawGearIcon(ui, r.x, r.y, r.z, items[(size_t)k]);
                        }
                        if (n == 0) {
                            wg::TextStyle te = ts; te.color = glm::vec4(0.8f, 0.84f, 0.9f, 1.f);
                            uiFont.drawCentered(ui, lp.x + lp.z * 0.5f, ls[0].y + ls[0].w * 0.5f, tp, "leer", te);
                        }
                        // Schließen (X)
                        (void)lc;
                        const glm::vec4 lcx = closeRectOf(lp, slot);
                        const bool overX = lmx >= lcx.x && lmx < lcx.x + lcx.z && lmy >= lcx.y && lmy < lcx.y + lcx.w;
                        drawCloseX(lootX, lcx);
                        auto takeOne = [&](int k) {
                            const u8 id = chests.items(lootChest)[(size_t)k];
                            const wg::GearDef* d = wg::gearDef(id);
                            if (inv.add(id)) {
                                chests.take(lootChest, k);
                                inv.dirty = true;
                                if (d) toasts.push_back({ std::string("Erhalten: ") + d->name, wg::qualityColor(d->quality), 0.f });
                                return true;
                            }
                            // wie in WoW: rote Meldung oben (nicht mehrfach stapeln, bei erneutem Klick neu anzeigen)
                            const std::string full = "Deine Tasche ist voll.";
                            auto it = std::find_if(toasts.begin(), toasts.end(), [&](const Toast& t) { return t.text == full; });
                            if (it != toasts.end()) it->t = 0.f;
                            else toasts.push_back({ full, glm::vec3(1.f, 0.22f, 0.18f), 0.f });
                            return false;
                        };
                        if ((lP || rP) && overX) lootChest = -1;
                        else if ((lP || rP) && hoverK >= 0 && shift) {   // alles nehmen
                            while (!chests.items(lootChest).empty() && takeOne(0)) {}
                        } else if (rP && hoverK >= 0) takeOne(hoverK);
                        if (lootChest >= 0 && hoverK >= 0) {   // Tooltip
                            if (const wg::GearDef* d = wg::gearDef(items[(size_t)hoverK])) {
                                const std::string l2 = std::string(wg::gearSlotName(d->slot)) + "  ·  " + wg::qualityName(d->quality) + (d->set ? std::string("  ·  Set: ") + wg::gearSetName(d->set) : std::string());
                                const f32 w = std::max(uiFont.measure(d->name, tp), uiFont.measure(l2, tp * 0.7f)) + tp;
                                ui.rect(lmx + 14.f, lmy + 12.f, w, tp * 2.2f, glm::vec4(0.04f, 0.05f, 0.08f, 0.92f));
                                ui.rect(lmx + 14.f, lmy + 12.f, w, 2.f, glm::vec4(wg::qualityColor(d->quality), 1.f));
                                wg::TextStyle tn = ts; tn.color = glm::vec4(wg::qualityColor(d->quality), 1.f);
                                uiFont.draw(ui, lmx + 14.f + tp * 0.5f, lmy + 15.f, tp, d->name, tn);
                                wg::TextStyle ti = ts; ti.color = glm::vec4(0.80f, 0.84f, 0.90f, 1.f);
                                uiFont.draw(ui, lmx + 14.f + tp * 0.5f, lmy + 15.f + tp * 1.1f, tp * 0.7f, l2, ti);
                            }
                        }
                        // leer: kurz danach schließen
                        if (lootChest >= 0 && chests.items(lootChest).empty()) { lootEmptyT += (f32)dt; if (lootEmptyT > 0.6f) lootChest = -1; }
                        else lootEmptyT = 0.f;
                    } else { lootPrevL = window.mouseButtonDown(SDL_BUTTON_LEFT); lootPrevR = window.mouseButtonDown(SDL_BUTTON_RIGHT); }
                    f32 ty = (f32)sh * 0.16f;
                    for (size_t k = 0; k < toasts.size(); ++k) {
                        Toast& t = toasts[k];
                        t.t += (f32)dt;
                        const f32 a = std::clamp(t.t / 0.25f, 0.f, 1.f) * std::clamp((5.0f - t.t) / 0.8f, 0.f, 1.f);   // sanft ein und aus
                        const f32 w = uiFont.measure(t.text, tp * 1.1f);
                        wg::TextStyle tt = ts; tt.color = glm::vec4(t.col, a); tt.outline.a *= a;
                        uiFont.draw(ui, (f32)sw * 0.5f - w * 0.5f, ty, tp * 1.1f, t.text, tt);
                        ty += tp * 1.5f;
                    }
                    toasts.erase(std::remove_if(toasts.begin(), toasts.end(), [](const Toast& t) { return t.t > 5.0f; }), toasts.end());
                }
                for (int i = 0; i < 9; ++i) {   // Aktionsleiste: leere Felder mit Tastennummer
                    actionFlash[i] = std::max(0.f, actionFlash[i] - dt);
                    const f32 x = x0 + (f32)i * (slot + gap);
                    const bool lit = actionFlash[i] > 0.f;
                    const f32 b = std::round(slot * 0.05f);
                    ui.rect(x - b, y0 - b, slot + 2.f * b, slot + 2.f * b, lit ? glm::vec4(0.95f, 0.25f, 0.30f, 1.f) : glm::vec4(0.08f, 0.11f, 0.15f, 0.85f));
                    ui.rect(x, y0, slot, slot, lit ? glm::vec4(0.55f, 0.45f, 0.30f, 0.85f) : glm::vec4(0.30f, 0.25f, 0.21f, 0.75f));
                    if (uiFont.valid()) {
                        wg::TextStyle ts; ts.outlineWidth = 0.22f; ts.color = glm::vec4(0.92f, 0.97f, 1.f, 0.9f);
                        uiFont.draw(ui, x + slot * 0.08f, y0 + slot * 0.02f, std::round(slot * 0.30f), std::to_string(i + 1), ts);
                    }
                }
                // Charakterfenster und Tasche: Ziehen und Ablegen (oder Klicken), Rechtsklick legt an / ab
                wg::CharInfo* curChar = chars.current();
                auto setGear = [&](int g, u8 id) {
                    heroLook.gear[(size_t)g] = id;
                    if (curChar) { curChar->gear = heroLook.gear; chars.save(); }
                };
                const int gearHover = charWin.slotAt(mx, my, sw, sh);
                badT = std::max(0.f, badT - dt);
                if (badT <= 0.f) badSlot = -1;
                if (charWin.open) {
                    char sub[96];
                    std::snprintf(sub, sizeof sub, "Stufe %d  ·  %s", curChar ? curChar->level : 1, wg::looks::raceName(heroLook.skin));
                    charWin.draw(ui, menu, uiFont, sw, sh, curChar ? curChar->name : std::string("Gast"), sub, heroLook, gearHover, badSlot, (f32)timeSec);
                    if (drawCloseX(charX, closeRectOf(charWin.layout(sw, sh).panel, slot))) { charWin.open = false; if (!bagOpen) inv.returnHeld(); }
                }
                // Taschenleiste unten rechts (wie in WoW, 5 Plätze; der erste ist der Rucksack)
                const f32 bsl = std::round(slot * 0.9f), bgap = std::round(bsl * 0.14f);
                const f32 barW = 5.f * bsl + 4.f * bgap;
                const f32 barX = (f32)sw - barW - std::round(slot * 0.55f), barY = y0 + (slot - bsl) * 0.5f;
                {
                    const f32 pad = std::round(bsl * 0.30f);
                    ui.image({ barX - pad, barY + bsl * 0.5f }, glm::vec2(bsl * 1.25f), -(f32)timeSec * 0.35f, menu.gearTex(), { 1, 1, 1, 1 });
                    ui.nineSlice(barX - pad, barY - pad, barW + 2.f * pad, bsl + 2.f * pad, menu.panelTex(), { 256, 256 }, 72.f,
                                 std::round(bsl * 0.6f), { 1, 1, 1, 1 });
                    const bool shift = window.keyDown(SDL_SCANCODE_LSHIFT) || window.keyDown(SDL_SCANCODE_RSHIFT);
                    for (int b = 0; b < 5; ++b) {
                        const f32 x = barX + (f32)(4 - b) * (bsl + bgap);   // Rucksack ganz rechts, weitere Taschen links davon
                        const bool over = mx >= x && mx < x + bsl && my >= barY && my < barY + bsl;
                        const bool lit = b == 0 && bagOpen;
                        const f32 fr = std::round(bsl * (over ? 0.08f : 0.05f));
                        ui.rect(x - fr, barY - fr, bsl + 2.f * fr, bsl + 2.f * fr,
                                lit ? glm::vec4(0.95f, 0.70f, 0.40f, 1.f) : over ? glm::vec4(0.80f, 0.52f, 0.30f, 1.f) : glm::vec4(0.55f, 0.32f, 0.17f, 1.f));
                        ui.rect(x, barY, bsl, bsl, glm::vec4(0.07f, 0.08f, 0.10f, 0.92f));
                        const f32 u = bsl / 16.f;
                        auto px = [&](f32 a, f32 c, f32 w, f32 h, const glm::vec4& col) { ui.rect(x + a * u, barY + c * u, w * u, h * u, col); };
                        if (b == 0) {   // Rucksack: Leder mit Klappe und Schnalle
                            const glm::vec4 L(0.55f, 0.36f, 0.20f, 1.f), D(0.36f, 0.22f, 0.12f, 1.f), H(0.72f, 0.50f, 0.30f, 1.f), G(0.92f, 0.70f, 0.32f, 1.f);
                            px(5, 2, 6, 2, D); px(3, 4, 10, 10, L); px(3, 4, 10, 4, H); px(3, 8, 10, 1, D); px(7, 7, 2, 3, G); px(3, 13, 10, 1, D);
                        } else {        // leerer Taschenplatz: angedeutete Tasche
                            const glm::vec4 E(0.35f, 0.40f, 0.48f, 0.35f);
                            px(5, 3, 6, 2, E); px(4, 5, 8, 8, E);
                        }
                        if (over && window.leftClicked()) {
                            if (shift) bagOpen = !bagOpen;            // Umschalt-Klick: alle Taschen
                            else if (b == 0) bagOpen = !bagOpen;      // Klick: diese Tasche
                            if (!bagOpen && !charWin.open) inv.returnHeld();
                        }
                        if (over && uiFont.valid() && inv.held.empty()) {
                            wg::TextStyle ts; ts.outlineWidth = 0.22f;
                            const std::string tip = b == 0 ? "Rucksack (16 Plätze)  ·  B" : "Leerer Taschenplatz";
                            const f32 tp = std::round(slot * 0.30f);
                            uiFont.draw(ui, std::min(mx + 12.f, (f32)sw - uiFont.measure(tip, tp) - 8.f), my - tp * 1.6f, tp, tip, ts);
                        }
                    }
                }
                if (bagOpen) {
                    // Fenster des Rucksacks rechts über der Taschenleiste (wie in WoW)
                    const f32 bs = std::round(slot * 1.0f), bg = std::round(bs * 0.12f);
                    const f32 bw = 4.f * bs + 3.f * bg;
                    const f32 bx = std::round((f32)sw - bw - slot * 0.9f), by = std::round(barY - bw - slot * 1.1f);
                    // Menüstil: Steinrahmen, Holzschild mit Namen, kleines Zahnrad
                    const f32 frame = std::round(bs * 0.55f);
                    bagWinRect = { bx - frame, by - frame * 1.2f - bs * 0.6f, bw + 2.f * frame, bw + frame * 2.2f + bs * 0.6f };
                    ui.nineSlice(bx - frame, by - frame * 1.2f, bw + 2.f * frame, bw + frame * 2.2f, menu.panelTex(), { 256, 256 }, 72.f,
                                 std::round(bs * 0.7f), { 1, 1, 1, 0.97f });
                    const f32 tw = bw * 0.78f, th = std::round(bs * 0.62f), tx = bx + (bw - tw) * 0.5f, ty = by - frame * 1.2f - th * 0.45f;
                    ui.image({ tx + tw, ty + th * 0.5f }, glm::vec2(th * 1.15f), (f32)timeSec * 0.3f, menu.gearTex(), { 1, 1, 1, 1 });
                    ui.nineSlice(tx, ty, tw, th, menu.plaqueTex(), { 320, 96 }, 44.f, std::round(th * 0.55f), { 1, 1, 1, 1 });
                    {
                        wg::TextStyle plq;
                        plq.color = { 0.08f, 0.13f, 0.20f, 1.f };
                        plq.outline = { 0.92f, 0.97f, 1.f, 0.55f };
                        plq.outlineWidth = 0.06f;
                        menu.titleFont().drawCentered(ui, tx + tw * 0.5f, ty + th * 0.5f, std::round(th * 0.5f), "Rucksack", plq);
                    }
                    for (int k = 0; k < wg::Inventory::kBag; ++k)
                        drawSlot(wg::Inventory::kHotbar + k, bx + (f32)(k % 4) * (bs + bg), by + (f32)(k / 4) * (bs + bg), bs, false);
                    if (drawCloseX(bagX, closeRectOf(bagWinRect, slot))) { bagOpen = false; inv.returnHeld(); vendorOpen = false; }
                }
                if (bagOpen || charWin.open) {
                    const int bagHover = hover >= wg::Inventory::kHotbar ? hover : -1;
                    const int target = bagHover >= 0 ? bagHover : gearHover >= 0 ? 100 + gearHover : -1;
                    const bool lDown = window.mouseButtonDown(SDL_BUTTON_LEFT), rDown = window.mouseButtonDown(SDL_BUTTON_RIGHT);
                    const bool lPress = lDown && !prevLDown, lRelease = !lDown && prevLDown, rPress = rDown && !prevRDown;
                    // auf ein Feld legen (Tasche: wie bisher; Ausrüstung: nur Passendes, wird getauscht)
                    auto place = [&](int t) {
                        if (t < 100) { inv.click(t, false); return; }
                        const int g = t - 100;
                        const wg::GearDef* d = wg::gearDef(inv.held.id);
                        if (!d || d->slot != g) { badSlot = g; badT = 0.35f; return; }
                        const u8 old = heroLook.gear[(size_t)g];
                        setGear(g, inv.held.id);
                        inv.held = old ? wg::ItemStack{ old, 1 } : wg::ItemStack{};
                        inv.dirty = true;
                    };
                    auto pick = [&](int t) {
                        if (t < 100) { if (!inv.slot[t].empty()) inv.click(t, false); return; }
                        const int g = t - 100;
                        if (const u8 id = heroLook.gear[(size_t)g]) { inv.held = { id, 1 }; setGear(g, 0); inv.dirty = true; }
                    };
                    // außerhalb von Tasche, Charakterfenster und Leisten: Gehaltenes wegwerfen
                    auto inR = [&](const glm::vec4& r) { return mx >= r.x && mx <= r.x + r.z && my >= r.y && my <= r.y + r.w; };
                    const bool overUi = hover >= 0 || gearHover >= 0 || (bagOpen && inR(bagWinRect)) || (charWin.open && inR(charWin.layout(sw, sh).panel))
                                     || my > (f32)sh - slot * 2.2f;
                    auto throwAway = [&] {
                        if (inv.held.empty()) return;
                        const f32 dir = mx < (f32)sw * 0.5f ? -1.f : 1.f;
                        thrown.push_back({ inv.held, mx - slot * 0.5f, my - slot * 0.5f, dir * (220.f + 120.f * (f32)(thrown.size() % 3)), -520.f, 0.f });
                        if (const wg::GearDef* d = wg::gearDef(inv.held.id)) toasts.push_back({ std::string(d->name) + " weggeworfen", glm::vec3(0.75f), 0.f });
                        inv.held = {};
                        inv.dirty = true;
                        dragFrom = -1;
                    };
                    if (lPress && target >= 0) {
                        if (inv.held.empty()) { pick(target); dragFrom = inv.held.empty() ? -1 : target; }
                        else { place(target); dragFrom = -1; }
                    } else if (lPress && !inv.held.empty() && !overUi) {
                        throwAway();
                    } else if (lRelease) {
                        if (dragFrom >= 0 && target >= 0 && target != dragFrom && !inv.held.empty()) place(target);
                        else if (dragFrom >= 0 && !overUi && !inv.held.empty()) throwAway();   // aus der Tasche gezogen und draußen losgelassen
                        dragFrom = -1;
                    }
                    if (rPress && inv.held.empty() && vendorOpen && bagHover >= 0 && wg::isGear(inv.slot[bagHover].id)) {   // an den Händler verkaufen
                        const wg::GearDef* d = wg::gearDef(inv.slot[bagHover].id);
                        const u32 price = wg::gearSellPrice(*d);
                        money() += price; chars.save();
                        toasts.push_back({ std::string("Verkauft: ") + d->name + " für " + fmtMoney(price), glm::vec3(1.f, 0.86f, 0.4f), 0.f });
                        inv.slot[bagHover] = {};
                        inv.dirty = true;
                    } else if (rPress && inv.held.empty()) {
                        if (bagHover >= 0 && wg::isGear(inv.slot[bagHover].id)) {   // aus der Tasche anlegen
                            const wg::GearDef* d = wg::gearDef(inv.slot[bagHover].id);
                            const u8 old = heroLook.gear[(size_t)d->slot];
                            setGear(d->slot, d->id);
                            inv.slot[bagHover] = old ? wg::ItemStack{ old, 1 } : wg::ItemStack{};
                            inv.dirty = true;
                        } else if (gearHover >= 0 && heroLook.gear[(size_t)gearHover] && inv.add(heroLook.gear[(size_t)gearHover])) {
                            setGear(gearHover, 0);   // ablegen in die Tasche
                        }
                    }
                    prevLDown = lDown; prevRDown = rDown;
                    // Tooltip
                    if (inv.held.empty() && uiFont.valid()) {
                        u8 tipId = 0;
                        if (bagHover >= 0 && !inv.slot[bagHover].empty()) tipId = inv.slot[bagHover].id;
                        else if (gearHover >= 0) tipId = heroLook.gear[(size_t)gearHover];
                        wg::TextStyle ts; ts.outlineWidth = 0.22f;
                        const f32 tp = std::round(slot * 0.34f);
                        if (const wg::GearDef* d = wg::gearDef(tipId)) {
                            const std::string l2 = std::string(wg::gearSlotName(d->slot)) + "  ·  " + wg::qualityName(d->quality);
                            const std::string l3 = d->info;
                            const std::string l4 = vendorOpen ? std::string("Verkaufspreis: ") + fmtMoney(wg::gearSellPrice(*d))
                                                              : d->set ? std::string("Set: ") + wg::gearSetName(d->set) : std::string();
                            const int lines = !l4.empty() ? 4 : 3;
                            f32 w = std::max(uiFont.measure(d->name, tp), std::max(uiFont.measure(l2, tp * 0.7f), uiFont.measure(l3, tp * 0.7f)));
                            if (!l4.empty()) w = std::max(w, uiFont.measure(l4, tp * 0.7f));
                            w += tp;
                            const f32 h = tp * (1.3f + 0.85f * (f32)(lines - 1)) + tp * 0.3f;
                            ui.rect(mx + 10.f, my - 12.f, w, h, glm::vec4(0.04f, 0.05f, 0.08f, 0.92f));
                            ui.rect(mx + 10.f, my - 12.f, w, 2.f, glm::vec4(wg::qualityColor(d->quality), 1.f));
                            wg::TextStyle tn = ts; tn.color = glm::vec4(wg::qualityColor(d->quality), 1.f);   // Farbe der Seltenheit wie in WoW
                            uiFont.draw(ui, mx + 10.f + tp * 0.5f, my - 8.f, tp, d->name, tn);
                            wg::TextStyle ti = ts; ti.color = glm::vec4(0.80f, 0.84f, 0.90f, 1.f);
                            uiFont.draw(ui, mx + 10.f + tp * 0.5f, my - 8.f + tp * 1.15f, tp * 0.7f, l2, ti);
                            wg::TextStyle tq = ts; tq.color = glm::vec4(0.95f, 0.82f, 0.45f, 1.f);
                            uiFont.draw(ui, mx + 10.f + tp * 0.5f, my - 8.f + tp * 2.0f, tp * 0.7f, "„" + l3 + "“", tq);
                            if (!l4.empty()) { wg::TextStyle tsx = ts; tsx.color = glm::vec4(1.f, 0.86f, 0.30f, 1.f); uiFont.draw(ui, mx + 10.f + tp * 0.5f, my - 8.f + tp * 2.85f, tp * 0.7f, l4, tsx); }
                        } else if (tipId && tipId < wg::BCount) {
                            uiFont.draw(ui, mx + 14.f, my - 10.f, tp, wg::kBlocks[tipId].name, ts);
                        } else if (gearHover >= 0) {
                            uiFont.draw(ui, mx + 14.f, my - 10.f, tp * 0.8f, std::string(wg::gearSlotName(gearHover)) + " – leer", ts);
                        }
                    }
                    for (Thrown& t : thrown) {   // weggeworfen: im Bogen davon, wird kleiner und ist weg
                        t.t += (f32)dt;
                        const f32 k = std::clamp(t.t / 0.75f, 0.f, 1.f), sz = slot * (1.f - k);
                        const f32 x = t.x + t.vx * t.t + slot * 0.5f * k, y = t.y + t.vy * t.t + 1300.f * t.t * t.t + slot * 0.5f * k;
                        if (sz > 2.f) drawItem(x, y, sz, t.st);
                    }
                    thrown.erase(std::remove_if(thrown.begin(), thrown.end(), [](const Thrown& t) { return t.t > 0.75f; }), thrown.end());
                    drawItem(mx - slot * 0.5f, my - slot * 0.5f, slot, inv.held);   // gehaltener Gegenstand am Zeiger
                } else { prevLDown = prevRDown = false; dragFrom = -1; }
            }
        }
        front.update(dt);
        if (fe || front.active()) {
            ui.begin(7, sw, sh);
            if (front.screen == wg::FrontEnd::Screen::Login) {
                // Einloggen: keine Spielwelt, sondern Sterne und die Erde aus Blöcken, die sich langsam dreht
                static bool globeInit = false;
                if (!globeInit) {   // vorgebackene Erde – sonst ersatzweise aus den Weltdaten, sobald sie geladen sind
                    if (!loginGlobe.loadBaked(wg::Theme::file("textures/globe_blocks.bin"))) loginGlobe.init();
                    globeInit = true;
                }
                if (worldReady && !loginGlobe.real()) loginGlobe.build(&world);
                if (const char* bp = std::getenv("WG_BAKEGLOBE")) {   // Werkzeug: Erde backen
                    static bool baked = false;
                    if (worldReady && !baked) { baked = true; std::printf("Erdkugel gebacken: %d\n", (int)wg::LoginGlobe::bakeTo(&world, bp)); std::fflush(stdout); }
                }
                loginGlobe.update();
                const f32 W = (f32)sw, H = (f32)sh;
                const f32 tt = (f32)SDL_GetTicks64() / 1000.f;
                for (int k = 0; k < 24; ++k) {   // Weltraum: oben tiefblau, unten schwarz
                    const f32 t0 = (f32)k / 24.f;
                    ui.rect(0, H * t0, W, H / 24.f + 1.f, { 0.025f + 0.03f * (1.f - t0), 0.03f + 0.04f * (1.f - t0), 0.07f + 0.07f * (1.f - t0), 1.f });
                }
                for (u32 k = 0; k < 520; ++k) {  // Sterne ziehen ganz langsam vorbei, manche funkeln
                    u32 hsh = k * 2654435761u; hsh ^= hsh >> 15; hsh *= 2246822519u; hsh ^= hsh >> 13;
                    const f32 depth = 0.5f + (f32)((hsh >> 4) % 100u) / 100.f;   // nähere Sterne etwas schneller
                    const f32 x = std::fmod((f32)(hsh & 0xFFFF) / 65535.f * W + tt * 2.2f * depth, W);
                    const f32 y = (f32)((hsh >> 16) & 0xFFFF) / 65535.f * H;
                    const f32 big = (hsh % 23u == 0) ? 3.f : (hsh % 5u == 0 ? 2.f : 1.f);
                    const f32 tw = 0.55f + 0.45f * std::sin(tt * (0.6f + (f32)(k % 7) * 0.35f) + (f32)k);
                    const f32 warm = (f32)((hsh >> 8) % 3) * 0.06f;
                    ui.rect(std::round(x), std::round(y), big, big, { 0.85f + warm, 0.90f, 1.f - warm, (0.35f + 0.65f * tw) * (big > 1.f ? 1.f : 0.8f) });
                }
                loginGlobe.draw(8, figureProgram, sw, sh, W * 0.5f, H * 0.56f, H * 0.40f, tt,
                                u_lightDir, u_lightColor, u_camPos, u_shadowParams, u_cloudSh);
                ui.begin(9, sw, sh);   // Anmeldefeld über der Kugel
            }
            const f32 prog = downloader.state() == wg::WorldDownloader::State::Ready ? 0.9f : downloader.progress() * 0.9f;
            front.draw(ui, sw, sh, worldReady, worldReady ? 1.f : prog);
        }
        // Übergang abwickeln: 1 abdunkeln (¼ s) → Aktion → 2 schwarz/Ladebildschirm bis die Sicht fertig ist → 3 aufhellen
        if (trans.mode != 0) {
            trans.t += (f32)dt;
            if (trans.mode == 1) {
                trans.a = std::min(1.f, trans.a + (f32)dt / 0.25f);
                if (trans.a >= 1.f) { if (trans.action) trans.action(); trans.action = nullptr; trans.mode = 2; trans.t = 0.f; }
            } else if (trans.mode == 2) {
                if ((worldReady && trans.t > 0.3f && voxels.viewReady() >= 0.999f) || trans.t > 25.f) { trans.mode = 3; trans.t = 0.f; }
            } else {
                trans.a = std::max(0.f, trans.a - (f32)dt / (trans.screen ? 0.6f : 0.4f));
                if (trans.a <= 0.f) trans = {};
            }
            if (trans.a > 0.f && !fe) {
                ui.begin(7, sw, sh);
                if (trans.screen) {
                    // Ladebildschirm im Menüstil: dunkler Grund, Schild, Zahnräder, Fortschrittsbalken
                    const f32 s = (f32)sh / 1080.f, a = trans.a;
                    ui.rect(0, 0, (f32)sw, (f32)sh, { 0.05f, 0.06f, 0.09f, a });
                    ui.rect(0, 0, (f32)sw, (f32)sh, { 1, 1, 1, a }, menu.vignetteTex());
                    const f32 pw = 560.f * s, ph = 190.f * s, px = ((f32)sw - pw) * 0.5f, py = (f32)sh * 0.56f - ph * 0.5f;
                    const f32 tt = (f32)SDL_GetTicks64() / 1000.f;
                    ui.image({ (f32)sw * 0.5f - 150.f * s, py + 4.f * s }, glm::vec2(118.f * s), tt * 0.5f, menu.gearTex(), { 1, 1, 1, a });
                    ui.image({ (f32)sw * 0.5f + 150.f * s, py + 4.f * s }, glm::vec2(92.f * s), -tt * 0.5f * 118.f / 92.f, menu.gearTex(), { 1, 1, 1, a });
                    ui.nineSlice(px, py, pw, ph, menu.panelTex(), { 256, 256 }, 72.f, 60.f * s, { 1, 1, 1, a });
                    const f32 tw = 330.f * s, th = 70.f * s;
                    ui.nineSlice(px + (pw - tw) * 0.5f, py - th * 0.42f, tw, th, menu.plaqueTex(), { 320, 96 }, 44.f, 38.f * s, { 1, 1, 1, a });
                    wg::TextStyle ts; ts.color = { 1.f, 0.93f, 0.80f, a }; ts.outline = { 0.18f, 0.08f, 0.03f, 0.95f * a }; ts.outlineWidth = 0.16f;
                    menu.titleFont().drawCentered(ui, (f32)sw * 0.5f, py - th * 0.42f + th * 0.5f, 30.f * s, "Die Welt entsteht", ts);
                    const f32 prog = worldReady ? voxels.viewReady() : 0.f;
                    const f32 bx = px + 60.f * s, bw = pw - 120.f * s, by = py + ph * 0.55f, bh = 18.f * s;
                    ui.rect(bx - 3.f * s, by - 3.f * s, bw + 6.f * s, bh + 6.f * s, { 0.10f, 0.07f, 0.05f, a });
                    ui.rect(bx, by, bw, bh, { 0.20f, 0.16f, 0.13f, a });
                    ui.rect(bx, by, bw * std::clamp(prog, 0.f, 1.f), bh, { 0.80f, 0.45f, 0.22f, a });   // Kupfer
                } else {
                    ui.rect(0, 0, (f32)sw, (f32)sh, { 0.f, 0.f, 0.f, trans.a });
                }
            }
        }
        if (menu.visible()) {
            if (!worldReady) ui.begin(7, sw, sh);
            menu.draw(ui, sw, sh);
            f32 cardA = 0.f;
            const auto cards = menu.characterCards(sw, sh, cardA);
            if (cardA > 0.5f && bgfx::isValid(figureProgram)) {
                const float ld[4] = { -0.35f, -0.75f, -0.55f, 0.f };
                const float lc[4] = { 1.0f, 0.97f, 0.90f, 0.55f };
                const float cpv[4] = { 0.f, 0.75f, 3.2f, 0.f };
                const float noShadow[4] = { 0.f, 1.f / kShadowSize, 0.f, 0.f };
                bgfx::setUniform(u_lightDir, ld);
                bgfx::setUniform(u_lightColor, lc);
                bgfx::setUniform(u_camPos, cpv);
                bgfx::setUniform(u_shadowParams, noShadow);
            { const float noCloud[4] = { 0.f, 0.f, 0.f, 0.f }; bgfx::setUniform(u_cloudSh, noCloud); }   // keine Wolkenschatten auf der Bühne
                for (size_t i = 0; i < cards.size() && i < previews.size(); ++i) {
                    if (!previews[i]->valid()) continue;
                    const bgfx::ViewId pvView = (bgfx::ViewId)(10 + i);
                    const glm::vec4 r = cards[i];
                    bgfx::setViewRect(pvView, (u16)r.x, (u16)r.y, (u16)std::max(r.z, 1.f), (u16)std::max(r.w, 1.f));
                    bgfx::setViewClear(pvView, BGFX_CLEAR_DEPTH, 0, 1.f, 0);
                    bgfx::setViewMode(pvView, bgfx::ViewMode::Sequential);
                    const glm::mat4 pv = glm::lookAt(glm::vec3(0.f, 0.80f, 3.2f), glm::vec3(0.f, 0.65f, 0.f), glm::vec3(0, 1, 0));
                    const bool hd = bgfx::getCaps()->homogeneousDepth;
                    const glm::mat4 pp = hd ? glm::perspectiveRH_NO(glm::radians(30.f), r.z / std::max(r.w, 1.f), 0.1f, 20.f)
                                            : glm::perspectiveRH_ZO(glm::radians(30.f), r.z / std::max(r.w, 1.f), 0.1f, 20.f);
                    bgfx::setViewTransform(pvView, &pv[0][0], &pp[0][0]);
                    bgfx::touch(pvView);
                    previews[i]->update(dt, 0.f, 0.f, player.runSpeed, false, false);
                    const glm::mat4 w = glm::rotate(glm::mat4(1.f), 0.35f * std::sin(timeSec * 0.4f + (f32)i * 1.7f), glm::vec3(0, 1, 0));
                    previews[i]->draw(pvView, figureProgram, w);
                }
            }
        }

        // Charakterauswahl und -erstellung: die Figur auf dem Podest der Kulisse, immer gut beleuchtet
        if (fe && front.showFigure() && figure.valid() && bgfx::isValid(figureProgram) && front.previewLook().skin >= 0) {
            const bgfx::ViewId fv = 15;
            const float ld[4] = { -0.42f, -0.62f, -0.66f, 0.f };   // Licht von vorn oben links
            float lc[4] = { 1.02f, 0.97f, 0.88f, 0.72f };   // hell und warm, gutes Umgebungslicht
            if (std::getenv("WG_DBGRED")) { lc[0] = 3.f; lc[1] = 0.f; lc[2] = 0.f; }
            const float cpv[4] = { 0.f, 1.05f, 5.6f, 0.f };
            const float noShadow[4] = { 0.f, 1.f / kShadowSize, 0.f, 0.f };
            bgfx::setUniform(u_lightDir, ld);
            bgfx::setUniform(u_lightColor, lc);
            bgfx::setUniform(u_camPos, cpv);
            bgfx::setUniform(u_shadowParams, noShadow);
            { const float noCloud[4] = { 0.f, 0.f, 0.f, 0.f }; bgfx::setUniform(u_cloudSh, noCloud); }   // keine Wolkenschatten auf der Bühne
            bgfx::setViewRect(fv, 0, 0, (u16)sw, (u16)sh);
            bgfx::setViewClear(fv, BGFX_CLEAR_DEPTH, 0, 1.f, 0);
            bgfx::setViewMode(fv, bgfx::ViewMode::Sequential);   // in Aufrufreihenfolge (Licht gilt für alle Teile)
            // Podest der Kulisse: Mitte unten (Füße bei ~79 % der Bildhöhe)
            // Zwerge stehen auf demselben Podest und wirken entsprechend größer
            const glm::mat4 pv = glm::lookAt(glm::vec3(0.f, 1.05f, 5.6f), glm::vec3(0.f, 0.90f, 0.f), glm::vec3(0, 1, 0));
            const bool hd = bgfx::getCaps()->homogeneousDepth;
            const f32 asp = (f32)sw / std::max((f32)sh, 1.f);
            const glm::mat4 pp = hd ? glm::perspectiveRH_NO(glm::radians(30.f), asp, 0.1f, 30.f)
                                    : glm::perspectiveRH_ZO(glm::radians(30.f), asp, 0.1f, 30.f);
            bgfx::setViewTransform(fv, &pv[0][0], &pp[0][0]);
            const glm::mat4 w = glm::rotate(glm::mat4(1.f), front.turn, glm::vec3(0, 1, 0));
            bgfx::touch(fv);
            // Licht erst jetzt setzen: Werte gelten für den nächsten Aufruf (sonst hängen sie am touch und
            // die Figur bekäme das Licht der Spielwelt – abends dunkel und grau)
            bgfx::setUniform(u_lightDir, ld);
            bgfx::setUniform(u_lightColor, lc);
            bgfx::setUniform(u_camPos, cpv);
            bgfx::setUniform(u_shadowParams, noShadow);
            { const float noCloud[4] = { 0.f, 0.f, 0.f, 0.f }; bgfx::setUniform(u_cloudSh, noCloud); }
            figure.draw(fv, figureProgram, w);
        }

        // Charakterfenster: die eigene Figur auf ihrer Bühne (dreht sich langsam)
        if (charWin.open && !fe && figure.valid() && bgfx::isValid(figureProgram)) {
            { glm::vec4 L0[wg::Chests::kMaxLights + 1] = {}; L0[wg::Chests::kMaxLights] = glm::vec4(0.f, 1.f, 0.f, 0.f);   // Bühne: ohne Höhle und Fackeln
              bgfx::setUniform(u_lights, &L0[0][0], wg::Chests::kMaxLights + 1); }
            const glm::vec4 r = charWin.layout(sw, sh).figure;
            const bgfx::ViewId cv = 14;
            const float ld[4] = { -0.35f, -0.75f, -0.55f, 0.f };
            const float lc[4] = { 1.0f, 0.97f, 0.90f, 0.55f };
            const float cpv[4] = { 0.f, 0.8f, 3.6f, 0.f };
            const float noShadow[4] = { 0.f, 1.f / kShadowSize, 0.f, 0.f };
            bgfx::setUniform(u_lightDir, ld);
            bgfx::setUniform(u_lightColor, lc);
            bgfx::setUniform(u_camPos, cpv);
            bgfx::setUniform(u_shadowParams, noShadow);
            { const float noCloud[4] = { 0.f, 0.f, 0.f, 0.f }; bgfx::setUniform(u_cloudSh, noCloud); }   // keine Wolkenschatten auf der Bühne
            bgfx::setViewRect(cv, (u16)r.x, (u16)r.y, (u16)std::max(r.z, 1.f), (u16)std::max(r.w, 1.f));
            bgfx::setViewClear(cv, BGFX_CLEAR_DEPTH, 0, 1.f, 0);
            bgfx::setViewMode(cv, bgfx::ViewMode::Sequential);
            const f32 big = heroLook.dwarf() ? 1.12f : 1.f;   // Zwerge sind größer: etwas weiter weg
            const glm::mat4 pv = glm::lookAt(glm::vec3(0.f, 0.78f * big, 3.4f * big), glm::vec3(0.f, 0.68f * big, 0.f), glm::vec3(0, 1, 0));
            const bool hd = bgfx::getCaps()->homogeneousDepth;
            const f32 asp = r.z / std::max(r.w, 1.f);
            const glm::mat4 pp = hd ? glm::perspectiveRH_NO(glm::radians(30.f), asp, 0.1f, 20.f)
                                    : glm::perspectiveRH_ZO(glm::radians(30.f), asp, 0.1f, 20.f);
            bgfx::setViewTransform(cv, &pv[0][0], &pp[0][0]);
            // mit gedrückter linker Maustaste auf der Figur nach links und rechts drehen (sonst wiegt sie sich sanft)
            static f32 charTurn = 0.f, charDragX = 0.f;
            static bool charDrag = false;
            {
                f32 cmx = 0.f, cmy = 0.f;
                window.mousePosPixels(cmx, cmy);
                const bool ld = window.mouseButtonDown(SDL_BUTTON_LEFT);
                const bool overFig = cmx >= r.x && cmx <= r.x + r.z && cmy >= r.y && cmy <= r.y + r.w;
                if (ld && !charDrag && overFig && inv.held.empty()) { charDrag = true; charDragX = cmx; }
                if (!ld) charDrag = false;
                if (charDrag) { charTurn += (cmx - charDragX) * 0.012f; charDragX = cmx; }
            }
            const glm::mat4 w = glm::rotate(glm::mat4(1.f), charTurn + (charDrag ? 0.f : 0.25f * std::sin((f32)timeSec * 0.35f)), glm::vec3(0, 1, 0));
            bgfx::touch(cv);
            // Licht erst jetzt setzen: Werte gelten für den nächsten Aufruf (sonst hängen sie am touch und
            // die Figur bekäme das Licht der Spielwelt – abends dunkel und grau)
            bgfx::setUniform(u_lightDir, ld);
            bgfx::setUniform(u_lightColor, lc);
            bgfx::setUniform(u_camPos, cpv);
            bgfx::setUniform(u_shadowParams, noShadow);
            { const float noCloud[4] = { 0.f, 0.f, 0.f, 0.f }; bgfx::setUniform(u_cloudSh, noCloud); }
            figure.draw(cv, figureProgram, w);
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
            bgfx::dbgTextPrintf(1, 1, 0x4f, "Welt-Download fehlgeschlagen: %s", downloader.error().c_str());
            bgfx::dbgTextPrintf(1, 2, 0x0f, "Lege %s in den Ordner des Spiels und starte neu.", kWorldFile);
            break;
        case S::Ready:
            if (fe) break;   // Login/Auswahl: keine Infozeilen
            bgfx::dbgTextPrintf(1, 1, 0x0f, "%s | %.0f fps | %.3f N  %.3f E | %02d:%02d Uhr | Stuecke %zu",
                renderer.backendName(), fpsSmooth, camLat, camLon,
                (int)dayNight.hours(), (int)(std::fmod(dayNight.hours(), 1.f) * 60.f),
                voxels.chunkCount());
            if (worldMap.isOpen())
                bgfx::dbgTextPrintf(1, 2, 0x0e, "WELTKARTE%s | Mausrad: Zoom | Ziehen: verschieben | Doppelklick: dorthin reisen | M/ESC: schliessen",
                    worldMap.worldReady() ? "" : " (wird erstellt ...)");
            else if (flying)
                bgfx::dbgTextPrintf(1, 2, 0x07, "FLUG: WASD | Q/E runter/hoch | Shift schnell | Maus halten: umsehen | F landen");
            else
                bgfx::dbgTextPrintf(1, 2, 0x07, "1-9: Aktionsleiste | B: Tasche | C: Charakter | G: Gluehwuermchen | Mausrad: Zoom | F3: Ansicht | ESC: Menue | M: Karte");
            break;
        }

        renderer.endFrame();
    }

    if (worldReady && !front.active() && chars.current()) {   // Ort des Charakters merken
        wg::CharInfo* c = chars.current();
        origin.toLatLon(player.position(), c->lat, c->lon);
        c->heading = player.heading();
        c->hasPos = true;
        chars.save();
    }
    // Reihenfolge wichtig: erst alle Grafikdaten freigeben, dann die Grafik abschalten
    voxels.shutdown();
    settle.shutdown();
    footpaths.release();
    bgfx::destroy(u_wearRect);
    clouds.release();
    figure.release();
    animals.release();
    chests.release();
    monsters.release();
    loginGlobe.release();
    for (auto& p : previews) p->release();
    worldMap.shutdown();
    menu.shutdown();
    ui.shutdown();
    for (auto p : { blockProgram, blockWaterProgram, shadowBlockProgram, figureProgram, shadowFigureProgram, cloudProgram, skyProgram,
                    postProgram, downProgram, blurProgram })
        if (bgfx::isValid(p)) bgfx::destroy(p);
    for (auto u : { s_blocks, u_hl, u_time, u_cloud, u_cloudSh, u_lightDir, u_lightColor, u_camPos, u_fogColor, u_fogParams,
                    u_skyZenith, u_sunDir, u_moonDir, u_skyParams, u_shadowMtx, u_shadowParams, u_shadowRange, s_shadowMap,
                    u_skyPole, s_moonTex, s_starTex, s_scene, u_post, s_blur, u_grade })
        bgfx::destroy(u);
    for (auto t : { blockTex, moonTex, starTex, waterTex, foamTex, depthTex }) if (bgfx::isValid(t)) bgfx::destroy(t);
    for (auto u : { s_waterTex, s_foamTex, s_depthTex, u_player, u_geo, u_quality, u_holeRect }) bgfx::destroy(u);
    if (bgfx::isValid(waterProgram)) bgfx::destroy(waterProgram);
    for (auto t : layerIcon) if (bgfx::isValid(t)) bgfx::destroy(t);
    inv.returnHeld();
    inv.save();
    uiFont.release();
    bgfx::destroy(skyVb);
    bgfx::destroy(postVb);
    bgfx::destroy(u_water);
    bgfx::destroy(u_uw);
    if (bgfx::isValid(shadowFb)) bgfx::destroy(shadowFb);
    if (bgfx::isValid(sceneFb)) bgfx::destroy(sceneFb);
    for (auto& fb : blurFb) if (bgfx::isValid(fb)) bgfx::destroy(fb);
    renderer.shutdown();
    if (handCursor) SDL_FreeCursor(handCursor);
    window.shutdown();
    curl_global_cleanup();
    WG_LOG_INFO("WorldGame beendet");
    return 0;
}
