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

    u32 flags = SDL_WINDOW_SHOWN;
    if (cfg.resizable)  flags |= SDL_WINDOW_RESIZABLE;
    if (cfg.fullscreen) flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;

    m_window = SDL_CreateWindow(
        cfg.title.c_str(),
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        (int)cfg.width, (int)cfg.height,
        flags
    );

    if (!m_window) {
        WG_LOG_ERROR("SDL_CreateWindow failed: %s", SDL_GetError());
        return false;
    }

    WG_LOG_INFO("Window created  %ux%u  \"%s\"", cfg.width, cfg.height, cfg.title.c_str());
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

    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        switch (e.type) {
            case SDL_QUIT:
                m_shouldClose = true;
                break;
            case SDL_WINDOWEVENT:
                if (e.window.event == SDL_WINDOWEVENT_RESIZED) {
                    u32 w = (u32)e.window.data1;
                    u32 h = (u32)e.window.data2;
                    WG_LOG_DEBUG("Window resized %ux%u", w, h);
                    if (onResize) onResize(w, h);
                }
                break;
            case SDL_MOUSEMOTION:
                m_mouseDx += e.motion.xrel;
                m_mouseDy += e.motion.yrel;
                break;
            case SDL_KEYDOWN:
                if (e.key.keysym.scancode == SDL_SCANCODE_ESCAPE)
                    m_shouldClose = true;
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
    SDL_GetWindowSize(m_window, &w, &h);
    return (u32)w;
}

u32 Window::height() const {
    int w = 0, h = 0;
    SDL_GetWindowSize(m_window, &w, &h);
    return (u32)h;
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
