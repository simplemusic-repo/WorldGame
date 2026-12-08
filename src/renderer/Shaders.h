#pragma once
#include <bgfx/bgfx.h>

// ─────────────────────────────────────────────────────────────
//  Shaders.h  –  beim Build übersetzte, ins Spiel eingebettete Shader
//  (Metal auf macOS, DirectX auf Windows, SPIR-V/Vulkan auf Linux)
// ─────────────────────────────────────────────────────────────

namespace wg {

// Schattenkarte: wird vor jedem Zeichnen eines Empfängers (Gelände, Gras,
// Steine, Figur) an Stufe 4 gebunden. Während die Schattenkarte selbst
// entsteht, ist das Binden ausgeschaltet.
void setShadowMap(bgfx::UniformHandle sampler, bgfx::TextureHandle tex);
void enableShadowBinding(bool on);
void bindShadowMap();


bgfx::ProgramHandle createTerrainProgram();
bgfx::ProgramHandle createCharacterProgram();
bgfx::ProgramHandle createGrassProgram();
bgfx::ProgramHandle createUiProgram();
bgfx::ProgramHandle createWaterProgram();
bgfx::ProgramHandle createRockProgram();    // Steine (vs_rock + fs_rock)
bgfx::ProgramHandle createCloudProgram();   // Wolkenschicht
bgfx::ProgramHandle createMapProgram();     // Weltkarte als Kugel
bgfx::ProgramHandle createSkinProgram();
bgfx::ProgramHandle createTextProgram();
bgfx::ProgramHandle createSkyProgram();         // Himmel, Sonne, Mond, Sterne
bgfx::ProgramHandle createShadowSkinProgram();  // Schattenkarte: Figur
bgfx::ProgramHandle createShadowRockProgram();  // Schattenkarte: Steine    // Schrift (Abstandsfeld)    // Figur mit Skelett und Textur

} // namespace wg
