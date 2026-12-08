#include "Texture.h"
#include "core/Log.h"

#include <algorithm>
#include <cstdio>
#include <vector>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#include <stb_image.h>

namespace wg {

bgfx::TextureHandle loadTextureMipmapped(const std::string& path, u64 samplerFlags) {
    std::vector<u8> file;
    if (FILE* f = std::fopen(path.c_str(), "rb")) {
        std::fseek(f, 0, SEEK_END);
        file.resize((size_t)std::max(std::ftell(f), 0L));
        std::fseek(f, 0, SEEK_SET);
        if (std::fread(file.data(), 1, file.size(), f) != file.size()) file.clear();
        std::fclose(f);
    }
    int w = 0, h = 0, n = 0;
    stbi_uc* px = file.empty() ? nullptr : stbi_load_from_memory(file.data(), (int)file.size(), &w, &h, &n, 4);
    if (!px) { WG_LOG_WARN("Textur fehlt: %s", path.c_str()); return BGFX_INVALID_HANDLE; }
    std::vector<u8> all(px, px + (size_t)w * h * 4);
    std::vector<u8> level(all);
    stbi_image_free(px);
    int lw = w, lh = h;
    while (lw > 1 || lh > 1) {   // Mipmaps: jeweils 2×2 mitteln
        const int nw = std::max(lw / 2, 1), nh = std::max(lh / 2, 1);
        std::vector<u8> next((size_t)nw * nh * 4);
        for (int y = 0; y < nh; ++y)
            for (int x = 0; x < nw; ++x)
                for (int c = 0; c < 4; ++c) {
                    const int x0 = std::min(x * 2, lw - 1), x1 = std::min(x * 2 + 1, lw - 1);
                    const int y0 = std::min(y * 2, lh - 1), y1 = std::min(y * 2 + 1, lh - 1);
                    const int sum = level[((size_t)y0 * lw + x0) * 4 + c] + level[((size_t)y0 * lw + x1) * 4 + c]
                                  + level[((size_t)y1 * lw + x0) * 4 + c] + level[((size_t)y1 * lw + x1) * 4 + c];
                    next[((size_t)y * nw + x) * 4 + c] = (u8)((sum + 2) / 4);
                }
        all.insert(all.end(), next.begin(), next.end());
        level.swap(next);
        lw = nw; lh = nh;
    }
    return bgfx::createTexture2D((u16)w, (u16)h, true, 1, bgfx::TextureFormat::RGBA8, samplerFlags,
                                 bgfx::copy(all.data(), (u32)all.size()));
}

} // namespace wg
