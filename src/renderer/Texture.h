#pragma once
#include <glm/glm.hpp>
#include "core/Types.h"

#include <bgfx/bgfx.h>
#include <string>

namespace wg {

// Bild (JPEG/PNG) laden und mit allen Mipmap-Stufen auf die GPU legen.
// Ungültiges Handle, wenn die Datei fehlt.
bgfx::TextureHandle loadTextureMipmapped(const std::string& path, u64 samplerFlags = 0);
// mittlere Farbe eines Bildes (Karte: Farbe eines Blocks von oben)
glm::vec3 averageColor(const std::string& path);

#include <vector>
// mehrere gleich große Bilder als Texturliste (2D-Array) mit Mipmaps;
// kleinere Bilder werden auf die Größe des ersten gestreckt
// wie loadTextureMipmapped, aber Pixel in der Schlüsselfarbe (z. B. heller Hintergrund eines
// Haut-Tilesets) werden mit der Farbe der Nachbarpixel aufgefüllt (keine Löcher, keine hellen Ränder)
bgfx::TextureHandle loadTextureFilled(const std::string& path, u8 keyR, u8 keyG, u8 keyB, int tol, u64 samplerFlags = 0);
// dasselbe, aber nur ins RAM (RGBA8), z. B. um es vor dem Hochladen zu bemalen
bool loadImageFilled(const std::string& path, u8 keyR, u8 keyG, u8 keyB, int tol, std::vector<u8>& rgba, int& w, int& h);
// fertiges RGBA8-Bild mit Mipmaps auf die GPU legen
bgfx::TextureHandle createTextureRGBA(std::vector<u8> rgba, int w, int h, u64 samplerFlags = 0);
// size > 0: alle Ebenen auf diese Kantenlänge bringen (sonst Größe der ersten Datei)
bgfx::TextureHandle loadTextureArray(const std::vector<std::string>& paths, u64 samplerFlags = 0, int size = 0);

} // namespace wg
