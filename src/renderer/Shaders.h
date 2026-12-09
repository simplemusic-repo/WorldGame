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
// Felstextur für Gelände und Steine (Stufe 1), wird mit bindShadowMap() gebunden
void setRockTexture(bgfx::UniformHandle sampler, bgfx::TextureHandle tex);
// Bodentexturen: Bergboden (Stufe 2) und Grasboden (Stufe 3)
void setGroundTextures(bgfx::UniformHandle mountainSampler, bgfx::TextureHandle mountain,
                       bgfx::UniformHandle grassSampler, bgfx::TextureHandle grass);
void bindShadowMap();
// gemalte Wassertextur (Stufe 5 im Wasser-Shader), wird mit bindShadowMap() gebunden
// Farbkarte für Berge (Stufe 7), wird mit bindShadowMap() gebunden
void setMacroTexture(bgfx::UniformHandle sampler, bgfx::TextureHandle tex);
// Geröll-Textur (Stufe 8), wird mit bindShadowMap() gebunden
void setScreeTexture(bgfx::UniformHandle sampler, bgfx::TextureHandle tex);
// weitere Textur auf einer festen Stufe (Berge: 9 = Felsplatten, 10 = Kies), mit bindShadowMap() gebunden
// Waldboden (Nadelstreu) auf Stufe 12 – nur für das feine Bodennetz (dort keine Rinde)
// Sandstein der Tafelberge auf Stufe 6 – nur für Bäume/Tafelberge
void setCanyonTexture(bgfx::UniformHandle sampler, bgfx::TextureHandle tex);
void bindCanyon();
void setForestFloorTexture(bgfx::UniformHandle sampler, bgfx::TextureHandle tex);
void bindForestFloor();   // auch Schnee (Stufe 13)
void setSnowTexture(bgfx::UniformHandle sampler, bgfx::TextureHandle tex);
void setDesertTextures(bgfx::UniformHandle sandS, bgfx::TextureHandle sand, bgfx::UniformHandle crackS, bgfx::TextureHandle crack);
void setStageTexture(uint8_t stage, bgfx::UniformHandle sampler, bgfx::TextureHandle tex);
void setWaterTexture(bgfx::UniformHandle sampler, bgfx::TextureHandle tex);
void bindWaterTexture();
// Meerestiefe als Textur (Stufe 6): Wasserfarbe je Bildpunkt statt je Ecke → keine Linien
void setOceanDepthTexture(bgfx::UniformHandle sampler, bgfx::TextureHandle tex);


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
bgfx::ProgramHandle createTreeProgram();        // Bäume, Sträucher, Tafelberge
void setWearTexture(bgfx::UniformHandle sampler, bgfx::TextureHandle tex);   // Trampelpfade
void bindWear();
bgfx::ProgramHandle createPostProgram();
bgfx::ProgramHandle createDownProgram();    // Bild verkleinern (Glanz)
bgfx::ProgramHandle createBlurProgram();    // weichzeichnen    // Bild-Nachbearbeitung (Kantenglättung)
bgfx::ProgramHandle createPlantProgram();   // gemalte Blumen/Kräuter (Tileset)
bgfx::ProgramHandle createShadowTreeProgram();  // Schattenkarte: Bäume
bgfx::ProgramHandle createShadowRockProgram();  // Schattenkarte: Steine    // Schrift (Abstandsfeld)    // Figur mit Skelett und Textur

// Blockwelt und Blockfigur
bgfx::ProgramHandle createBlockProgram();
bgfx::ProgramHandle createBlockWaterProgram();
bgfx::ProgramHandle createShadowBlockProgram();
bgfx::ProgramHandle createFigureProgram();
bgfx::ProgramHandle createShadowFigureProgram();
void bindShadowTexture();   // nur die Schattenkarte (Stufe 4)

} // namespace wg
