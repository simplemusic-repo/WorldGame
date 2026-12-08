#pragma once
#include "core/Types.h"
#include <bgfx/bgfx.h>
#include <glm/glm.hpp>

// ─────────────────────────────────────────────────────────────
//  Renderer.h  –  thin bgfx wrapper
//  bgfx auto-selects: DX11/12 (Win), Metal (Mac), Vulkan (Linux)
// ─────────────────────────────────────────────────────────────

namespace wg {

struct RendererConfig {
    u32  width  = 1280;
    u32  height = 720;
    bool vsync  = true;
    bool debug  = false;
};

class Renderer {
public:
    Renderer() = default;
    ~Renderer();

    bool init(void* nativeWindowHandle, void* nativeDisplayHandle,
              const RendererConfig& cfg);
    void shutdown();

    void beginFrame();
    void endFrame();

    void setViewClear(u16 viewId, u32 rgba = 0x87CEEBff);  // sky blue default
    void setViewRect (u16 viewId, u16 x, u16 y, u16 w, u16 h);
    void setViewTransform(u16 viewId,
                          const glm::mat4& view,
                          const glm::mat4& proj);

    void reset(u32 width, u32 height);
    // VSync/Kantenglättung ändern (Grafikeinstellungen)
    void setResetFlags(u32 flags) { m_resetFlags = flags; reset(m_width, m_height); }

    [[nodiscard]] bgfx::RendererType::Enum backendType() const;
    [[nodiscard]] const char* backendName()              const;
    [[nodiscard]] u32 width()  const { return m_width;  }
    [[nodiscard]] u32 height() const { return m_height; }

private:
    u32  m_width  = 0;
    u32  m_height = 0;
    u32  m_resetFlags = 0;
    bool m_init   = false;
};

} // namespace wg
