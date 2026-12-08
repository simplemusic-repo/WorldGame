#include "core/Window.h"
#include "core/Log.h"
#include "core/Platform.h"
#include "renderer/Renderer.h"
#include "camera/Camera.h"
#include "terrain/TileManager.h"

#include <bgfx/bgfx.h>
#include <glm/glm.hpp>

#include <cstdlib>
#include <string>
#include <filesystem>

namespace fs = std::filesystem;

// ─────────────────────────────────────────────────────────────
//  Cache directory (platform-specific)
// ─────────────────────────────────────────────────────────────
static std::string getCacheDir() {
#if WG_WINDOWS
    const char* appdata = std::getenv("LOCALAPPDATA");
    return std::string(appdata ? appdata : ".") + "/WorldGame/cache";
#elif WG_MACOS
    const char* home = std::getenv("HOME");
    return std::string(home ? home : ".") + "/Library/Caches/WorldGame";
#else
    const char* home = std::getenv("HOME");
    return std::string(home ? home : ".") + "/.cache/WorldGame";
#endif
}

// ─────────────────────────────────────────────────────────────
//  Entry point
// ─────────────────────────────────────────────────────────────
int main(int /*argc*/, char** /*argv*/) {
    WG_LOG_INFO("WorldGame starting on %s", WG_PLATFORM_NAME);

    // ── Window ───────────────────────────────────────────────
    wg::Window window;
    wg::WindowConfig winCfg;
    winCfg.title  = "WorldGame";
    winCfg.width  = 1280;
    winCfg.height = 720;
    if (!window.init(winCfg)) return 1;

    // ── Renderer ─────────────────────────────────────────────
    wg::Renderer renderer;
    wg::RendererConfig renCfg;
    renCfg.width  = winCfg.width;
    renCfg.height = winCfg.height;
    renCfg.debug  = true;

    auto handles = window.nativeHandles();
    if (!renderer.init(handles.nativeWindow, handles.nativeDisplay, renCfg)) return 1;

    WG_LOG_INFO("Backend: %s", renderer.backendName());

    // Handle window resize
    window.onResize = [&](u32 w, u32 h) {
        renderer.reset(w, h);
    };

    // ── Camera ───────────────────────────────────────────────
    wg::Camera camera;
    camera.setPosition({ 0.f, 800.f, 0.f });
    camera.setAspect((f32)winCfg.width / (f32)winCfg.height);

    // ── Terrain ──────────────────────────────────────────────
    std::string cacheDir = getCacheDir();
    fs::create_directories(cacheDir);
    WG_LOG_INFO("Cache dir: %s", cacheDir.c_str());

    wg::TileManagerConfig tileCfg;
    tileCfg.zoomLevel   = 10;
    tileCfg.loadRadius  = 3;
    tileCfg.maxCached   = 64;
    tileCfg.workerCount = 2;
    tileCfg.cacheDir    = cacheDir;

    wg::TileManager tiles;
    if (!tiles.init(tileCfg)) return 1;

    // ── Shader uniforms ───────────────────────────────────────
    bgfx::UniformHandle u_lightDir   = bgfx::createUniform("u_lightDir",   bgfx::UniformType::Vec4);
    bgfx::UniformHandle u_lightColor = bgfx::createUniform("u_lightColor", bgfx::UniformType::Vec4);

    // Placeholder: shader program will be loaded properly in Phase 2
    // For now we just clear the screen and confirm everything runs.
    bgfx::ProgramHandle terrainShader = BGFX_INVALID_HANDLE;
    // TODO Phase 2: terrainShader = loadShaderProgram("cel/vs_terrain", "cel/fs_terrain");

    // ── Timing ───────────────────────────────────────────────
    u64 lastTime  = SDL_GetPerformanceCounter();
    u64 frequency = SDL_GetPerformanceFrequency();

    // ── Main loop ─────────────────────────────────────────────
    while (window.pollEvents()) {
        // Delta time
        u64 now = SDL_GetPerformanceCounter();
        f32 dt  = (f32)(now - lastTime) / (f32)frequency;
        lastTime = now;
        dt = std::min(dt, 0.1f);  // cap at 100ms

        // ── Camera input ─────────────────────────────────────
        bool fwd  = window.keyDown(SDL_SCANCODE_W) || window.keyDown(SDL_SCANCODE_UP);
        bool bwd  = window.keyDown(SDL_SCANCODE_S) || window.keyDown(SDL_SCANCODE_DOWN);
        bool left = window.keyDown(SDL_SCANCODE_A) || window.keyDown(SDL_SCANCODE_LEFT);
        bool rght = window.keyDown(SDL_SCANCODE_D) || window.keyDown(SDL_SCANCODE_RIGHT);
        bool up   = window.keyDown(SDL_SCANCODE_E) || window.keyDown(SDL_SCANCODE_PAGEUP);
        bool down = window.keyDown(SDL_SCANCODE_Q) || window.keyDown(SDL_SCANCODE_PAGEDOWN);

        camera.processKeyboard(fwd, bwd, left, rght, up, down, dt);

        // Mouse look only when right button held
        if (window.mouseButtonDown(SDL_BUTTON_RIGHT)) {
            SDL_SetRelativeMouseMode(SDL_TRUE);
            i32 dx = 0, dy = 0;
            window.mouseRelMotion(dx, dy);
            camera.processMouse(dx, dy);
        } else {
            SDL_SetRelativeMouseMode(SDL_FALSE);
        }

        // ── Terrain streaming ─────────────────────────────────
        tiles.update(camera.position());
        tiles.uploadPendingTiles();

        // ── Render ────────────────────────────────────────────
        const u16 VIEW_WORLD = 0;

        renderer.setViewClear(VIEW_WORLD, 0x87CEEBff);  // BotW sky blue
        renderer.setViewRect (VIEW_WORLD, 0, 0,
                              (u16)renderer.width(),
                              (u16)renderer.height());
        renderer.setViewTransform(VIEW_WORLD,
                                  camera.viewMatrix(),
                                  camera.projectionMatrix());

        // Light: sun from upper-left, warm white
        float lightDir[4]   = { -0.6f, -0.8f, -0.4f, 0.f };
        float lightColor[4] = { 1.0f,  0.95f,  0.85f, 0.25f };  // w=ambient
        bgfx::setUniform(u_lightDir,   lightDir);
        bgfx::setUniform(u_lightColor, lightColor);

        // Touch view 0 so bgfx clears even without geometry yet
        bgfx::touch(VIEW_WORLD);

        // Draw terrain (skipped until terrainShader is valid)
        if (bgfx::isValid(terrainShader))
            tiles.drawAll(terrainShader, VIEW_WORLD);

        // Debug overlay
        bgfx::dbgTextClear();
        bgfx::dbgTextPrintf(0, 0, 0x0f,
            "WorldGame | Backend: %s | Tiles ready=%d loading=%d pending=%d | "
            "Cam (%.0f, %.0f, %.0f) | WASD+QE=move  RMB=look  ESC=quit",
            renderer.backendName(),
            tiles.tilesReady(), tiles.tilesLoading(), tiles.tilesPending(),
            camera.position().x, camera.position().y, camera.position().z);

        renderer.endFrame();
    }

    // ── Cleanup ───────────────────────────────────────────────
    tiles.shutdown();
    bgfx::destroy(u_lightDir);
    bgfx::destroy(u_lightColor);
    renderer.shutdown();
    window.shutdown();

    WG_LOG_INFO("WorldGame shutdown cleanly");
    return 0;
}
