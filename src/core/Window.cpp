#include "Window.h"
#include "Log.h"
#include "Platform.h"
#include <SDL_syswm.h>

namespace wg {

bool Window::init(const WindowConfig& cfg) {
    SDL_SetMainReady(); // wir nutzen unser eigenes main() (SDL_MAIN_HANDLED)
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) != 0) {
        WG_LOG_ERROR("SDL_Init failed: %s", SDL_GetError());
        return false;
    }

    SDL_DisplayMode dm{};
    SDL_GetDesktopDisplayMode(0, &dm);
    u32 flags = SDL_WINDOW_SHOWN | SDL_WINDOW_ALLOW_HIGHDPI
              | (cfg.mode == DisplayMode::Fullscreen ? SDL_WINDOW_FULLSCREEN
                                                     : SDL_WINDOW_FULLSCREEN_DESKTOP);
    m_window = SDL_CreateWindow(
        cfg.title.c_str(),
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        dm.w > 0 ? dm.w : 1280, dm.h > 0 ? dm.h : 720,
        flags
    );

    if (!m_window) {
        WG_LOG_ERROR("SDL_CreateWindow failed: %s", SDL_GetError());
        return false;
    }

    SDL_StartTextInput();   // für tastaturunabhängige Zeichen wie "*"
    WG_LOG_INFO("Fenster: %ux%u Pixel, %s", width(), height(),
                cfg.mode == DisplayMode::Fullscreen ? "Vollbild" : "Fenster-Vollbild");
    return true;
}

void Window::shutdown() {
    if (m_window) {
        SDL_DestroyWindow(m_window);
        m_window = nullptr;
    }
    SDL_Quit();
}

Window::~Window() { shutdown(); }

bool Window::pollEvents() {
    m_mouseDx = 0;
    m_mouseDy = 0;
    m_wheel   = 0.f;
    m_pressed.clear();
    m_text.clear();
    m_doubleClick = false;
    m_clicked = false;
    m_pressedButtons = 0;

    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        switch (e.type) {
            case SDL_QUIT:
                m_shouldClose = true;
                break;
            case SDL_WINDOWEVENT:
                if (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
                    const u32 w = width(), h = height();   // in Pixeln
                    WG_LOG_DEBUG("Window resized %ux%u", w, h);
                    if (onResize) onResize(w, h);
                }
                break;
            case SDL_MOUSEMOTION:
                m_mouseDx += e.motion.xrel;
                m_mouseDy += e.motion.yrel;
                break;
            case SDL_MOUSEWHEEL:
                m_wheel += e.wheel.preciseY;
                break;
            case SDL_KEYDOWN:
                if (!e.key.repeat) m_pressed.push_back(e.key.keysym.scancode);
                break;
            case SDL_TEXTINPUT:          // tastaturunabhängig, z. B. "*" auf deutscher Tastatur
                m_text += e.text.text;
                break;
            case SDL_MOUSEBUTTONDOWN:
                m_pressedButtons |= 1u << e.button.button;
                if (e.button.button == SDL_BUTTON_LEFT) {
                    m_clicked = true;
                    if (e.button.clicks >= 2) m_doubleClick = true;
                }
                break;
        }
    }
    return !m_shouldClose;
}

WindowHandles Window::nativeHandles() const {
    WindowHandles h{};
    SDL_SysWMinfo info{};
    SDL_VERSION(&info.version);
    if (!SDL_GetWindowWMInfo(m_window, &info)) {
        WG_LOG_ERROR("SDL_GetWindowWMInfo failed: %s", SDL_GetError());
        return h;
    }

#if WG_WINDOWS
    h.nativeWindow  = (void*)info.info.win.window;
    h.nativeDisplay = nullptr;
#elif WG_MACOS
    h.nativeWindow  = (void*)info.info.cocoa.window;
    h.nativeDisplay = nullptr;
#elif WG_LINUX
    h.nativeWindow  = (void*)(uintptr_t)info.info.x11.window;
    h.nativeDisplay = (void*)info.info.x11.display;
#endif
    return h;
}

u32 Window::width() const {
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(m_window, &w, &h);
    return (u32)w;
}

u32 Window::height() const {
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(m_window, &w, &h);
    return (u32)h;
}

void Window::mousePosPixels(f32& x, f32& y) const {
    int mx = 0, my = 0, pw = 0, ph = 0, ww = 0, wh = 0;
    SDL_GetMouseState(&mx, &my);
    SDL_GetWindowSizeInPixels(m_window, &pw, &ph);
    SDL_GetWindowSize(m_window, &ww, &wh);
    x = ww > 0 ? (f32)mx * (f32)pw / (f32)ww : (f32)mx;
    y = wh > 0 ? (f32)my * (f32)ph / (f32)wh : (f32)my;
}

void Window::setDisplayMode(DisplayMode mode) {
    SDL_SetWindowFullscreen(m_window, mode == DisplayMode::Fullscreen
                                          ? SDL_WINDOW_FULLSCREEN : SDL_WINDOW_FULLSCREEN_DESKTOP);
}

bool Window::keyDown(SDL_Scancode key) const {
    const u8* state = SDL_GetKeyboardState(nullptr);
    return state && state[key];
}

bool Window::mouseButtonDown(int button) const {
    return (SDL_GetMouseState(nullptr, nullptr) & SDL_BUTTON(button)) != 0;
}

void Window::mouseRelMotion(i32& dx, i32& dy) const {
    dx = m_mouseDx;
    dy = m_mouseDy;
}

} // namespace wg
