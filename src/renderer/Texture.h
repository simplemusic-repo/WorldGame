#pragma once
#include "core/Types.h"

#include <bgfx/bgfx.h>
#include <string>

namespace wg {

// Bild (JPEG/PNG) laden und mit allen Mipmap-Stufen auf die GPU legen.
// Ungültiges Handle, wenn die Datei fehlt.
bgfx::TextureHandle loadTextureMipmapped(const std::string& path, u64 samplerFlags = 0);

#include <vector>
// mehrere gleich große Bilder als Texturliste (2D-Array) mit Mipmaps;
// kleinere Bilder werden auf die Größe des ersten gestreckt
bgfx::TextureHandle loadTextureArray(const std::vector<std::string>& paths, u64 samplerFlags = 0);

} // namespace wg
