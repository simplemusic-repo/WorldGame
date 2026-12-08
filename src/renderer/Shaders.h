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
bgfx::ProgramHandle createWaterProgram();
bgfx::ProgramHandle createRockProgram();    // Steine (vs_rock + fs_rock)
bgfx::ProgramHandle createCloudProgram();   // Wolkenschicht
bgfx::ProgramHandle createMapProgram();     // Weltkarte als Kugel
bgfx::ProgramHandle createSkinProgram();
bgfx::ProgramHandle createTextProgram();    // Schrift (Abstandsfeld)    // Figur mit Skelett und Textur

} // namespace wg
