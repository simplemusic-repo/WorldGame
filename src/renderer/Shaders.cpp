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
#include "vs_water.sc.bin.h"
#include "fs_water.sc.bin.h"
#include "vs_rock.sc.bin.h"
#include "vs_cloud.sc.bin.h"
#include "fs_cloud.sc.bin.h"
#include "fs_map.sc.bin.h"
#include "vs_skin.sc.bin.h"
#include "fs_skin.sc.bin.h"
#include "fs_rock.sc.bin.h"
#include "fs_text.sc.bin.h"
#include "vs_sky.sc.bin.h"
#include "fs_sky.sc.bin.h"
#include "fs_shadow_rock.sc.bin.h"
#include "fs_shadow_skin.sc.bin.h"
#include "vs_tree.sc.bin.h"
#include "fs_tree.sc.bin.h"
#include "fs_shadow_tree.sc.bin.h"
#include "vs_plant.sc.bin.h"
#include "fs_plant.sc.bin.h"
#include "vs_post.sc.bin.h"
#include "fs_post.sc.bin.h"
#include "fs_down.sc.bin.h"
#include "fs_blur.sc.bin.h"
#include "vs_block.sc.bin.h"
#include "fs_block.sc.bin.h"
#include "fs_bwater.sc.bin.h"
#include "fs_shadow_block.sc.bin.h"
#include "vs_figure.sc.bin.h"
#include "fs_figure.sc.bin.h"
#include "fs_shadow_figure.sc.bin.h"

#if WG_MACOS
    #define WG_SHADER(name) name##_mtl
#elif WG_WINDOWS
    #define WG_SHADER(name) name##_dxbc
#else
    #define WG_SHADER(name) name##_spv
#endif

namespace wg {

namespace {
bgfx::UniformHandle g_shadowSampler = BGFX_INVALID_HANDLE;
bgfx::UniformHandle g_rockSampler = BGFX_INVALID_HANDLE;
bgfx::TextureHandle g_rockTex = BGFX_INVALID_HANDLE;
bgfx::UniformHandle g_texSampler[2] = { BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE };
bgfx::TextureHandle g_tex[2] = { BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE };
bgfx::TextureHandle g_shadowTex = BGFX_INVALID_HANDLE;
bool g_shadowOn = true;
} // namespace

void setShadowMap(bgfx::UniformHandle sampler, bgfx::TextureHandle tex) { g_shadowSampler = sampler; g_shadowTex = tex; }
void enableShadowBinding(bool on) { g_shadowOn = on; }
void setRockTexture(bgfx::UniformHandle sampler, bgfx::TextureHandle tex) { g_rockSampler = sampler; g_rockTex = tex; }
bgfx::UniformHandle g_waterSampler = BGFX_INVALID_HANDLE;
bgfx::TextureHandle g_waterTex = BGFX_INVALID_HANDLE;
void setWaterTexture(bgfx::UniformHandle sampler, bgfx::TextureHandle tex) { g_waterSampler = sampler; g_waterTex = tex; }
bgfx::UniformHandle g_depthSampler = BGFX_INVALID_HANDLE;
bgfx::TextureHandle g_depthTex = BGFX_INVALID_HANDLE;
void setOceanDepthTexture(bgfx::UniformHandle sampler, bgfx::TextureHandle tex) { g_depthSampler = sampler; g_depthTex = tex; }
void bindWaterTexture() {
    if (bgfx::isValid(g_waterSampler) && bgfx::isValid(g_waterTex)) bgfx::setTexture(5, g_waterSampler, g_waterTex);
    if (bgfx::isValid(g_depthSampler) && bgfx::isValid(g_depthTex)) bgfx::setTexture(6, g_depthSampler, g_depthTex);
}

void setGroundTextures(bgfx::UniformHandle mountainSampler, bgfx::TextureHandle mountain,
                       bgfx::UniformHandle grassSampler, bgfx::TextureHandle grass) {
    g_texSampler[0] = mountainSampler; g_tex[0] = mountain;
    g_texSampler[1] = grassSampler;    g_tex[1] = grass;
}
bgfx::UniformHandle g_macroSampler = BGFX_INVALID_HANDLE;
bgfx::TextureHandle g_macroTex = BGFX_INVALID_HANDLE;
void setMacroTexture(bgfx::UniformHandle sampler, bgfx::TextureHandle tex) { g_macroSampler = sampler; g_macroTex = tex; }
bgfx::UniformHandle g_screeSampler = BGFX_INVALID_HANDLE;
bgfx::TextureHandle g_screeTex = BGFX_INVALID_HANDLE;
void setScreeTexture(bgfx::UniformHandle sampler, bgfx::TextureHandle tex) { g_screeSampler = sampler; g_screeTex = tex; }
bgfx::UniformHandle g_stageSampler[16];
bgfx::TextureHandle g_stageTex[16];
bool g_stageInit = false;
void setStageTexture(uint8_t stage, bgfx::UniformHandle sampler, bgfx::TextureHandle tex) {
    if (!g_stageInit) {
        for (int i = 0; i < 16; ++i) { g_stageSampler[i] = BGFX_INVALID_HANDLE; g_stageTex[i] = BGFX_INVALID_HANDLE; }
        g_stageInit = true;
    }
    if (stage < 16) { g_stageSampler[stage] = sampler; g_stageTex[stage] = tex; }
}
bgfx::UniformHandle g_forestSampler = BGFX_INVALID_HANDLE;
bgfx::TextureHandle g_forestTex = BGFX_INVALID_HANDLE;
void setForestFloorTexture(bgfx::UniformHandle sampler, bgfx::TextureHandle tex) { g_forestSampler = sampler; g_forestTex = tex; }
bgfx::UniformHandle g_canyonSampler = BGFX_INVALID_HANDLE;
bgfx::TextureHandle g_canyonTex = BGFX_INVALID_HANDLE;
bgfx::UniformHandle g_sandSampler = BGFX_INVALID_HANDLE, g_crackSampler = BGFX_INVALID_HANDLE;
bgfx::TextureHandle g_sandTex = BGFX_INVALID_HANDLE, g_crackTex = BGFX_INVALID_HANDLE;
void setDesertTextures(bgfx::UniformHandle sandS, bgfx::TextureHandle sand, bgfx::UniformHandle crackS, bgfx::TextureHandle crack) {
    g_sandSampler = sandS; g_sandTex = sand; g_crackSampler = crackS; g_crackTex = crack;
}
bgfx::UniformHandle g_snowSampler = BGFX_INVALID_HANDLE;
bgfx::TextureHandle g_snowTex = BGFX_INVALID_HANDLE;
void setSnowTexture(bgfx::UniformHandle sampler, bgfx::TextureHandle tex) { g_snowSampler = sampler; g_snowTex = tex; }
bgfx::UniformHandle g_wearSampler = BGFX_INVALID_HANDLE;
bgfx::TextureHandle g_wearTex = BGFX_INVALID_HANDLE;
void setWearTexture(bgfx::UniformHandle sampler, bgfx::TextureHandle tex) { g_wearSampler = sampler; g_wearTex = tex; }
void bindWear() {
    if (bgfx::isValid(g_wearSampler) && bgfx::isValid(g_wearTex)) bgfx::setTexture(11, g_wearSampler, g_wearTex);
}
void bindForestFloor() {
    bindWear();   // Trampelpfade (Abnutzungskarte)
    if (bgfx::isValid(g_forestSampler) && bgfx::isValid(g_forestTex)) bgfx::setTexture(12, g_forestSampler, g_forestTex);
    if (bgfx::isValid(g_snowSampler) && bgfx::isValid(g_snowTex)) bgfx::setTexture(13, g_snowSampler, g_snowTex);
    if (bgfx::isValid(g_sandSampler) && bgfx::isValid(g_sandTex)) bgfx::setTexture(14, g_sandSampler, g_sandTex);
    if (bgfx::isValid(g_crackSampler) && bgfx::isValid(g_crackTex)) bgfx::setTexture(15, g_crackSampler, g_crackTex);
    static bgfx::UniformHandle s_canyonWall = bgfx::createUniform("s_canyonWall", bgfx::UniformType::Sampler);
    if (bgfx::isValid(g_canyonTex)) bgfx::setTexture(0, s_canyonWall, g_canyonTex);
}
void setCanyonTexture(bgfx::UniformHandle sampler, bgfx::TextureHandle tex) { g_canyonSampler = sampler; g_canyonTex = tex; }
void bindCanyon() {
    if (bgfx::isValid(g_canyonSampler) && bgfx::isValid(g_canyonTex)) bgfx::setTexture(6, g_canyonSampler, g_canyonTex);
}
void bindShadowMap() {
    bindWaterTexture();
    if (g_stageInit)
        for (uint8_t i = 0; i < 16; ++i)
            if (bgfx::isValid(g_stageSampler[i]) && bgfx::isValid(g_stageTex[i])) bgfx::setTexture(i, g_stageSampler[i], g_stageTex[i]);
    if (bgfx::isValid(g_screeSampler) && bgfx::isValid(g_screeTex)) bgfx::setTexture(8, g_screeSampler, g_screeTex);
    if (bgfx::isValid(g_macroSampler) && bgfx::isValid(g_macroTex)) bgfx::setTexture(7, g_macroSampler, g_macroTex);
    for (int i = 0; i < 2; ++i)
        if (bgfx::isValid(g_texSampler[i]) && bgfx::isValid(g_tex[i]))
            bgfx::setTexture((uint8_t)(2 + i), g_texSampler[i], g_tex[i]);   // Bergboden (2), Grasboden (3)
    if (g_shadowOn && bgfx::isValid(g_shadowSampler) && bgfx::isValid(g_shadowTex))
        bgfx::setTexture(4, g_shadowSampler, g_shadowTex);
    if (bgfx::isValid(g_rockSampler) && bgfx::isValid(g_rockTex))
        bgfx::setTexture(1, g_rockSampler, g_rockTex);   // Felstextur (Gelände, Steine)
}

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

bgfx::ProgramHandle createWaterProgram() {
    bgfx::ShaderHandle vs = make(WG_SHADER(vs_water), sizeof(WG_SHADER(vs_water)), "vs_water");
    bgfx::ShaderHandle fs = make(WG_SHADER(fs_water), sizeof(WG_SHADER(fs_water)), "fs_water");
    return bgfx::createProgram(vs, fs, true);
}

bgfx::ProgramHandle createRockProgram() {
    bgfx::ShaderHandle vs = make(WG_SHADER(vs_rock), sizeof(WG_SHADER(vs_rock)), "vs_rock");
    bgfx::ShaderHandle fs = make(WG_SHADER(fs_rock), sizeof(WG_SHADER(fs_rock)), "fs_rock");
    return bgfx::createProgram(vs, fs, true);
}

bgfx::ProgramHandle createCloudProgram() {
    bgfx::ShaderHandle vs = make(WG_SHADER(vs_cloud), sizeof(WG_SHADER(vs_cloud)), "vs_cloud");
    bgfx::ShaderHandle fs = make(WG_SHADER(fs_cloud), sizeof(WG_SHADER(fs_cloud)), "fs_cloud");
    return bgfx::createProgram(vs, fs, true);
}

bgfx::ProgramHandle createMapProgram() {
    bgfx::ShaderHandle vs = make(WG_SHADER(vs_ui), sizeof(WG_SHADER(vs_ui)), "vs_ui");
    bgfx::ShaderHandle fs = make(WG_SHADER(fs_map), sizeof(WG_SHADER(fs_map)), "fs_map");
    return bgfx::createProgram(vs, fs, true);
}

bgfx::ProgramHandle createSkinProgram() {
    bgfx::ShaderHandle vs = make(WG_SHADER(vs_skin), sizeof(WG_SHADER(vs_skin)), "vs_skin");
    bgfx::ShaderHandle fs = make(WG_SHADER(fs_skin), sizeof(WG_SHADER(fs_skin)), "fs_skin");
    return bgfx::createProgram(vs, fs, true);
}

bgfx::ProgramHandle createTextProgram() {
    bgfx::ShaderHandle vs = make(WG_SHADER(vs_ui), sizeof(WG_SHADER(vs_ui)), "vs_ui");
    bgfx::ShaderHandle fs = make(WG_SHADER(fs_text), sizeof(WG_SHADER(fs_text)), "fs_text");
    return bgfx::createProgram(vs, fs, true);
}

bgfx::ProgramHandle createSkyProgram() {
    bgfx::ShaderHandle vs = make(WG_SHADER(vs_sky), sizeof(WG_SHADER(vs_sky)), "vs_sky");
    bgfx::ShaderHandle fs = make(WG_SHADER(fs_sky), sizeof(WG_SHADER(fs_sky)), "fs_sky");
    return bgfx::createProgram(vs, fs, true);
}

// Schattenkarte: gleiche Vertex-Shader wie beim normalen Zeichnen, nur Tiefe
bgfx::ProgramHandle createShadowSkinProgram() {
    bgfx::ShaderHandle vs = make(WG_SHADER(vs_skin), sizeof(WG_SHADER(vs_skin)), "vs_skin");
    bgfx::ShaderHandle fs = make(WG_SHADER(fs_shadow_skin), sizeof(WG_SHADER(fs_shadow_skin)), "fs_shadow_skin");
    return bgfx::createProgram(vs, fs, true);
}

bgfx::ProgramHandle createTreeProgram() {
    bgfx::ShaderHandle vs = make(WG_SHADER(vs_tree), sizeof(WG_SHADER(vs_tree)), "vs_tree");
    bgfx::ShaderHandle fs = make(WG_SHADER(fs_tree), sizeof(WG_SHADER(fs_tree)), "fs_tree");
    return bgfx::createProgram(vs, fs, true);
}
bgfx::ProgramHandle createPlantProgram() {
    bgfx::ShaderHandle vs = make(WG_SHADER(vs_plant), sizeof(WG_SHADER(vs_plant)), "vs_plant");
    bgfx::ShaderHandle fs = make(WG_SHADER(fs_plant), sizeof(WG_SHADER(fs_plant)), "fs_plant");
    return bgfx::createProgram(vs, fs, true);
}
bgfx::ProgramHandle createPostProgram() {
    bgfx::ShaderHandle vs = make(WG_SHADER(vs_post), sizeof(WG_SHADER(vs_post)), "vs_post");
    bgfx::ShaderHandle fs = make(WG_SHADER(fs_post), sizeof(WG_SHADER(fs_post)), "fs_post");
    return bgfx::createProgram(vs, fs, true);
}
bgfx::ProgramHandle createDownProgram() {
    bgfx::ShaderHandle vs = make(WG_SHADER(vs_post), sizeof(WG_SHADER(vs_post)), "vs_post");
    bgfx::ShaderHandle fs = make(WG_SHADER(fs_down), sizeof(WG_SHADER(fs_down)), "fs_down");
    return bgfx::createProgram(vs, fs, true);
}
bgfx::ProgramHandle createBlurProgram() {
    bgfx::ShaderHandle vs = make(WG_SHADER(vs_post), sizeof(WG_SHADER(vs_post)), "vs_post");
    bgfx::ShaderHandle fs = make(WG_SHADER(fs_blur), sizeof(WG_SHADER(fs_blur)), "fs_blur");
    return bgfx::createProgram(vs, fs, true);
}
bgfx::ProgramHandle createShadowTreeProgram() {
    bgfx::ShaderHandle vs = make(WG_SHADER(vs_tree), sizeof(WG_SHADER(vs_tree)), "vs_tree");
    bgfx::ShaderHandle fs = make(WG_SHADER(fs_shadow_tree), sizeof(WG_SHADER(fs_shadow_tree)), "fs_shadow_tree");
    return bgfx::createProgram(vs, fs, true);
}

bgfx::ProgramHandle createShadowRockProgram() {
    bgfx::ShaderHandle vs = make(WG_SHADER(vs_rock), sizeof(WG_SHADER(vs_rock)), "vs_rock");
    bgfx::ShaderHandle fs = make(WG_SHADER(fs_shadow_rock), sizeof(WG_SHADER(fs_shadow_rock)), "fs_shadow_rock");
    return bgfx::createProgram(vs, fs, true);
}

// ── Blockwelt ──
bgfx::ProgramHandle createBlockProgram() {
    return bgfx::createProgram(make(WG_SHADER(vs_block), sizeof(WG_SHADER(vs_block)), "vs_block"),
                               make(WG_SHADER(fs_block), sizeof(WG_SHADER(fs_block)), "fs_block"), true);
}
bgfx::ProgramHandle createBlockWaterProgram() {
    return bgfx::createProgram(make(WG_SHADER(vs_block), sizeof(WG_SHADER(vs_block)), "vs_block"),
                               make(WG_SHADER(fs_bwater), sizeof(WG_SHADER(fs_bwater)), "fs_bwater"), true);
}
bgfx::ProgramHandle createShadowBlockProgram() {
    return bgfx::createProgram(make(WG_SHADER(vs_block), sizeof(WG_SHADER(vs_block)), "vs_block"),
                               make(WG_SHADER(fs_shadow_block), sizeof(WG_SHADER(fs_shadow_block)), "fs_shadow_block"), true);
}
bgfx::ProgramHandle createFigureProgram() {
    return bgfx::createProgram(make(WG_SHADER(vs_figure), sizeof(WG_SHADER(vs_figure)), "vs_figure"),
                               make(WG_SHADER(fs_figure), sizeof(WG_SHADER(fs_figure)), "fs_figure"), true);
}
bgfx::ProgramHandle createShadowFigureProgram() {
    return bgfx::createProgram(make(WG_SHADER(vs_figure), sizeof(WG_SHADER(vs_figure)), "vs_figure"),
                               make(WG_SHADER(fs_shadow_figure), sizeof(WG_SHADER(fs_shadow_figure)), "fs_shadow_figure"), true);
}
void bindShadowTexture() {
    if (g_shadowOn && bgfx::isValid(g_shadowSampler) && bgfx::isValid(g_shadowTex))
        bgfx::setTexture(4, g_shadowSampler, g_shadowTex);
}

} // namespace wg
