#include "Shaders.h"
#include "core/Log.h"
#include "core/Platform.h"

#include <cstdint>

// Von bgfx_compile_shaders(... AS_HEADERS) erzeugt; pro Plattform nur ein Profil
#include "vs_terrain.sc.bin.h"
#include "fs_terrain.sc.bin.h"
#include "vs_char.sc.bin.h"
#include "fs_char.sc.bin.h"
#include "vs_grass.sc.bin.h"
#include "fs_grass.sc.bin.h"
#include "vs_ui.sc.bin.h"
#include "fs_ui.sc.bin.h"

#if WG_MACOS
    #define WG_SHADER(name) name##_mtl
#elif WG_WINDOWS
    #define WG_SHADER(name) name##_dxbc
#else
    #define WG_SHADER(name) name##_spv
#endif

namespace wg {

namespace {
bgfx::ShaderHandle make(const uint8_t* data, uint32_t size, const char* name) {
    bgfx::ShaderHandle h = bgfx::createShader(bgfx::makeRef(data, size));
    if (!bgfx::isValid(h)) WG_LOG_ERROR("Shader %s ungültig", name);
    bgfx::setName(h, name);
    return h;
}
} // namespace

bgfx::ProgramHandle createTerrainProgram() {
    bgfx::ShaderHandle vs = make(WG_SHADER(vs_terrain), sizeof(WG_SHADER(vs_terrain)), "vs_terrain");
    bgfx::ShaderHandle fs = make(WG_SHADER(fs_terrain), sizeof(WG_SHADER(fs_terrain)), "fs_terrain");
    return bgfx::createProgram(vs, fs, true);
}

bgfx::ProgramHandle createCharacterProgram() {
    bgfx::ShaderHandle vs = make(WG_SHADER(vs_char), sizeof(WG_SHADER(vs_char)), "vs_char");
    bgfx::ShaderHandle fs = make(WG_SHADER(fs_char), sizeof(WG_SHADER(fs_char)), "fs_char");
    return bgfx::createProgram(vs, fs, true);
}

bgfx::ProgramHandle createGrassProgram() {
    bgfx::ShaderHandle vs = make(WG_SHADER(vs_grass), sizeof(WG_SHADER(vs_grass)), "vs_grass");
    bgfx::ShaderHandle fs = make(WG_SHADER(fs_grass), sizeof(WG_SHADER(fs_grass)), "fs_grass");
    return bgfx::createProgram(vs, fs, true);
}

bgfx::ProgramHandle createUiProgram() {
    bgfx::ShaderHandle vs = make(WG_SHADER(vs_ui), sizeof(WG_SHADER(vs_ui)), "vs_ui");
    bgfx::ShaderHandle fs = make(WG_SHADER(fs_ui), sizeof(WG_SHADER(fs_ui)), "fs_ui");
    return bgfx::createProgram(vs, fs, true);
}

} // namespace wg
