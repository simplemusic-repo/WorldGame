#pragma once
#include <bgfx/bgfx.h>

// ─────────────────────────────────────────────────────────────
//  Shaders.h  –  beim Build übersetzte, ins Spiel eingebettete Shader
//  (Metal auf macOS, DirectX auf Windows, SPIR-V/Vulkan auf Linux)
// ─────────────────────────────────────────────────────────────

namespace wg {

bgfx::ProgramHandle createTerrainProgram();
bgfx::ProgramHandle createCharacterProgram();
bgfx::ProgramHandle createGrassProgram();
bgfx::ProgramHandle createUiProgram();

} // namespace wg
