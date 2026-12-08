#pragma once
#include "Types.h"
#include <string>
#include <functional>
#include <SDL.h>

// ─────────────────────────────────────────────────────────────
//  Window.h  –  SDL2 window wrapper (platform-agnostic)
// ─────────────────────────────────────────────────────────────

namespace wg {

struct WindowConfig {
    std::string title  = "WorldGame";
    u32         width  = 1280;
    u32         height = 720;
    bool        resizable = true;
    bool        fullscreen = false;
};

struct WindowHandles {
    void* nativeWindow  = nullptr;   // HWND / NSWindow* / X11 Window
    void* nativeDisplay = nullptr;   // only valid on Linux (Display*)
};

class Window {
public:
    Window() = default;
    ~Window();

    bool init(const WindowConfig& cfg);
    void shutdown();

    // Returns false when the user closes the window
    bool pollEvents();

    [[nodiscard]] WindowHandles nativeHandles() const;
    [[nodiscard]] u32 width()  const;
    [[nodiscard]] u32 height() const;
    [[nodiscard]] bool shouldClose() const { return m_shouldClose; }

    // Input helpers
    [[nodiscard]] bool keyDown(SDL_Scancode key) const;
    [[nodiscard]] bool mouseButtonDown(int button) const;
    [[nodiscard]] void mouseRelMotion(i32& dx, i32& dy) const;

    // Resize callback
    std::function<void(u32 w, u32 h)> onResize;

private:
    SDL_Window* m_window      = nullptr;
    bool        m_shouldClose = false;
    mutable i32 m_mouseDx = 0;
    mutable i32 m_mouseDy = 0;
};

} // namespace wg
