#include "Renderer.h"
#include "core/Log.h"
#include <bgfx/platform.h>

namespace wg {

bool Renderer::init(void* nativeWindowHandle, void* nativeDisplayHandle,
                    const RendererConfig& cfg)
{
    m_width  = cfg.width;
    m_height = cfg.height;

    bgfx::PlatformData pd{};
    pd.nwh = nativeWindowHandle;
    pd.ndt = nativeDisplayHandle;   // only used on Linux (X11 Display*)
    bgfx::setPlatformData(pd);

    bgfx::Init init;
    // Let bgfx choose the best backend for the current platform:
    //   Windows → DirectX 11  (falls back to DX12 if supported)
    //   macOS   → Metal
    //   Linux   → Vulkan
    init.type               = bgfx::RendererType::Count; // auto
    init.vendorId           = BGFX_PCI_ID_NONE;
    init.resolution.width   = m_width;
    init.resolution.height  = m_height;
    init.resolution.reset   = cfg.vsync ? BGFX_RESET_VSYNC : BGFX_RESET_NONE;

    if (!bgfx::init(init)) {
        WG_LOG_ERROR("bgfx::init failed");
        return false;
    }

    if (cfg.debug) {
        bgfx::setDebug(BGFX_DEBUG_TEXT | BGFX_DEBUG_STATS);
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
    bgfx::reset(width, height, BGFX_RESET_VSYNC);
}

bgfx::RendererType::Enum Renderer::backendType() const {
    return bgfx::getRendererType();
}

const char* Renderer::backendName() const {
    return bgfx::getRendererName(bgfx::getRendererType());
}

} // namespace wg
