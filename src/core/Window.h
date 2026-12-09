#pragma once
#include "Types.h"
#include <string>
#include <functional>
#include <vector>
#include <SDL.h>

// ─────────────────────────────────────────────────────────────
//  Window.h  –  SDL2 window wrapper (platform-agnostic)
// ─────────────────────────────────────────────────────────────

namespace wg {

// Nur zwei Anzeigearten (später im Setup wählbar)
enum class DisplayMode {
    BorderlessFullscreen,   // Fenster-Vollbild ohne Rahmen (Standard)
    Fullscreen,             // echtes Vollbild
};

struct WindowConfig {
    std::string title = "WorldGame";
    DisplayMode mode  = DisplayMode::BorderlessFullscreen;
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
    // Größe in echten Pixeln (Retina-Displays: größer als in Punkten)
    [[nodiscard]] u32 width()  const;
    [[nodiscard]] u32 height() const;
    void setDisplayMode(DisplayMode mode);
    [[nodiscard]] bool shouldClose() const { return m_shouldClose; }

    // Input helpers
    [[nodiscard]] bool keyDown(SDL_Scancode key) const;
    [[nodiscard]] bool mouseButtonDown(int button) const;
    [[nodiscard]] void mouseRelMotion(i32& dx, i32& dy) const;
    // Mausrad-Bewegung in diesem Frame (positiv = vom Nutzer weg)
    [[nodiscard]] f32 mouseWheel() const { return m_wheel; }
    void consumeWheel() { m_wheel = 0.f; }   // z. B. wenn die Minikarte das Rad benutzt hat
    // Mausposition in Pixeln; Klick / Doppelklick (links) in diesem Frame
    void mousePosPixels(f32& x, f32& y) const;
    [[nodiscard]] bool leftClicked() const { return m_clicked; }
    [[nodiscard]] bool doubleClicked() const { return m_doubleClick; }
    // Maustaste in diesem Frame gedrückt (SDL_BUTTON_LEFT … SDL_BUTTON_X2 = Daumentasten)
    [[nodiscard]] bool mouseButtonPressed(int button) const { return (m_pressedButtons >> button) & 1u; }
    // Eingetippte Zeichen in diesem Frame (unabhängig von der Tastaturbelegung)
    [[nodiscard]] bool typed(char c) const { return m_text.find(c) != std::string::npos; }
    [[nodiscard]] const std::string& typedText() const { return m_text; }   // in diesem Bild getippte Zeichen (UTF-8)
    void requestClose() { m_shouldClose = true; }

    // Taste wurde in diesem Frame neu gedrückt
    [[nodiscard]] bool keyPressed(SDL_Scancode key) const {
        for (auto k : m_pressed) if (k == key) return true;
        return false;
    }

    // Resize callback
    std::function<void(u32 w, u32 h)> onResize;

private:
    SDL_Window* m_window      = nullptr;
    bool        m_shouldClose = false;
    mutable i32 m_mouseDx = 0;
    mutable i32 m_mouseDy = 0;
    f32 m_wheel = 0.f;
    std::vector<SDL_Scancode> m_pressed;
    std::string m_text;
    bool m_doubleClick = false;
    bool m_clicked = false;
    u32  m_pressedButtons = 0;
};

} // namespace wg
