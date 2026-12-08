#include "Renderer.h"
#include "core/Log.h"
#include <bgfx/bgfx.h>

namespace wg {

bool Renderer::init(void* nativeWindowHandle, void* nativeDisplayHandle,
                    const RendererConfig& cfg)
{
    m_width  = cfg.width;
    m_height = cfg.height;
    // VSync: Bildaufbau im Takt des Monitors (kein Zerreißen)
    m_resetFlags = cfg.vsync ? BGFX_RESET_VSYNC : BGFX_RESET_NONE;
    WG_LOG_INFO("VSync %s", cfg.vsync ? "an" : "aus");

    bgfx::Init init;
    // Let bgfx choose the best backend for the current platform:
    //   Windows → DirectX 11  (falls back to DX12 if supported)
    //   macOS   → Metal
    //   Linux   → Vulkan
    init.type     = bgfx::RendererType::Count; // auto
    init.vendorId = BGFX_PCI_ID_NONE;
    init.fallback = true;                      // ältere GPUs: nächstbestes Backend

    // Fenster-Handles (neue bgfx-API: über swapChain statt PlatformData)
    init.swapChain.nwh    = nativeWindowHandle;
    init.swapChain.ndt    = nativeDisplayHandle; // nur Linux (X11 Display*)
    init.swapChain.width  = m_width;
    init.swapChain.height = m_height;
    init.reset            = m_resetFlags;

    if (!bgfx::init(init)) {
        WG_LOG_ERROR("bgfx::init failed");
        return false;
    }

    if (cfg.debug) {
        bgfx::setDebug(BGFX_DEBUG_TEXT);   // Statistik mit F3 (sonst verdeckt sie die Infozeile)
    }

    m_init = true;
    WG_LOG_INFO("Renderer initialised  backend=%s  %ux%u",
                bgfx::getRendererName(bgfx::getRendererType()),
                m_width, m_height);
    return true;
}

void Renderer::shutdown() {
    if (m_init) {
        bgfx::shutdown();
        m_init = false;
        WG_LOG_INFO("Renderer shut down");
    }
}

Renderer::~Renderer() { shutdown(); }

void Renderer::beginFrame() {
    // nothing per-frame at this level yet; views are set externally
}

void Renderer::endFrame() {
    bgfx::frame();
}

void Renderer::setViewClear(u16 viewId, u32 rgba) {
    bgfx::setViewClear(viewId,
        BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH | BGFX_CLEAR_STENCIL,
        rgba, 1.0f, 0);
}

void Renderer::setViewRect(u16 viewId, u16 x, u16 y, u16 w, u16 h) {
    bgfx::setViewRect(viewId, x, y, w, h);
}

void Renderer::setViewTransform(u16 viewId,
                                const glm::mat4& view,
                                const glm::mat4& proj)
{
    bgfx::setViewTransform(viewId,
        &view[0][0],
        &proj[0][0]);
}

void Renderer::reset(u32 width, u32 height) {
    m_width  = width;
    m_height = height;
    bgfx::SwapChain sc;
    sc.width  = width;
    sc.height = height;
    bgfx::reset(m_resetFlags, &sc);
}

bgfx::RendererType::Enum Renderer::backendType() const {
    return bgfx::getRendererType();
}

const char* Renderer::backendName() const {
    return bgfx::getRendererName(bgfx::getRendererType());
}

} // namespace wg
