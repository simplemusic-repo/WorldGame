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

namespace {
bgfx::TextureHandle uploadMipmapped(std::vector<u8> all, int w, int h, u64 samplerFlags);
}

glm::vec3 averageColor(const std::string& path) {
    int w = 0, h = 0, n = 0;
    stbi_uc* px = stbi_load(path.c_str(), &w, &h, &n, 4);
    if (!px) return glm::vec3(0.5f);
    f64 r = 0, g = 0, b = 0, wsum = 0;
    for (int i = 0; i < w * h; ++i) {
        const f64 a = px[i * 4 + 3] / 255.0;
        r += px[i * 4] * a; g += px[i * 4 + 1] * a; b += px[i * 4 + 2] * a; wsum += a;
    }
    stbi_image_free(px);
    if (wsum <= 0) return glm::vec3(0.5f);
    return glm::vec3((f32)(r / wsum / 255.0), (f32)(g / wsum / 255.0), (f32)(b / wsum / 255.0));
}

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

namespace {
std::vector<u8> readFile(const std::string& path) {
    std::vector<u8> file;
    if (FILE* f = std::fopen(path.c_str(), "rb")) {
        std::fseek(f, 0, SEEK_END);
        file.resize((size_t)std::max(std::ftell(f), 0L));
        std::fseek(f, 0, SEEK_SET);
        if (std::fread(file.data(), 1, file.size(), f) != file.size()) file.clear();
        std::fclose(f);
    }
    return file;
}
} // namespace

bgfx::TextureHandle loadTextureArray(const std::vector<std::string>& paths, u64 samplerFlags, int size) {
    if (paths.empty()) return BGFX_INVALID_HANDLE;

    int W = size, H = size;
    std::vector<u8> all;
    for (const std::string& path : paths) {
        const std::vector<u8> file = readFile(path);
        int w = 0, h = 0, n = 0;
        stbi_uc* px = file.empty() ? nullptr : stbi_load_from_memory(file.data(), (int)file.size(), &w, &h, &n, 4);
        std::vector<u8> img;
        if (!px) {
            WG_LOG_WARN("Textur fehlt: %s", path.c_str());
            if (W == 0) { W = H = 4; }
            img.assign((size_t)W * H * 4, 200);
        } else {
            if (W == 0) { W = w; H = h; }
            img.resize((size_t)W * H * 4);
            for (int y = 0; y < H; ++y)   // auf die gemeinsame Größe strecken (bilinear)
                for (int x = 0; x < W; ++x) {
                    const f32 fx = ((f32)x + 0.5f) * (f32)w / (f32)W - 0.5f, fy = ((f32)y + 0.5f) * (f32)h / (f32)H - 0.5f;
                    const int x0 = std::clamp((int)std::floor(fx), 0, w - 1), y0 = std::clamp((int)std::floor(fy), 0, h - 1);
                    const int x1 = std::min(x0 + 1, w - 1), y1 = std::min(y0 + 1, h - 1);
                    const f32 tx = std::clamp(fx - (f32)x0, 0.f, 1.f), ty = std::clamp(fy - (f32)y0, 0.f, 1.f);
                    for (int c = 0; c < 4; ++c) {
                        auto P = [&](int xx, int yy) { return (f32)px[((size_t)yy * w + xx) * 4 + c]; };
                        const f32 v = (P(x0, y0) * (1 - tx) + P(x1, y0) * tx) * (1 - ty) + (P(x0, y1) * (1 - tx) + P(x1, y1) * tx) * ty;
                        img[((size_t)y * W + x) * 4 + c] = (u8)std::clamp((int)(v + 0.5f), 0, 255);
                    }
                }
            stbi_image_free(px);
        }
        // Ebene mit allen Mipmaps anhängen
        std::vector<u8> level(img);
        all.insert(all.end(), img.begin(), img.end());
        int lw = W, lh = H;
        while (lw > 1 || lh > 1) {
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
    }
    return bgfx::createTexture2D((u16)W, (u16)H, true, (u16)paths.size(), bgfx::TextureFormat::RGBA8, samplerFlags,
                                 bgfx::copy(all.data(), (u32)all.size()));
}

namespace {
bgfx::TextureHandle uploadMipmapped(std::vector<u8> all, int w, int h, u64 samplerFlags) {
    std::vector<u8> level(all);
    int lw = w, lh = h;
    while (lw > 1 || lh > 1) {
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
} // namespace

bool loadImageFilled(const std::string& path, u8 kr, u8 kg, u8 kb, int tol, std::vector<u8>& img, int& w, int& h) {
    const std::vector<u8> file = readFile(path);
    int n = 0;
    w = h = 0;
    stbi_uc* px = file.empty() ? nullptr : stbi_load_from_memory(file.data(), (int)file.size(), &w, &h, &n, 4);
    if (!px) { WG_LOG_WARN("Textur fehlt: %s", path.c_str()); return false; }
    img.assign(px, px + (size_t)w * h * 4);
    stbi_image_free(px);
    std::vector<u8> hole((size_t)w * h, 0);
    for (size_t i = 0; i < hole.size(); ++i) {
        const int d = std::abs(img[i * 4] - kr) + std::abs(img[i * 4 + 1] - kg) + std::abs(img[i * 4 + 2] - kb);
        hole[i] = d < tol;
    }
    // Löcher von außen nach innen mit dem Mittel der fertigen Nachbarn füllen (Haut wächst in die Lücken)
    for (int pass = 0; pass < 64; ++pass) {
        std::vector<size_t> done;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const size_t i = (size_t)y * w + x;
                if (!hole[i]) continue;
                int sum[3] = { 0, 0, 0 }, cnt = 0;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int nx = x + dx, ny = y + dy;
                        if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                        const size_t j = (size_t)ny * w + nx;
                        if (hole[j]) continue;
                        for (int c = 0; c < 3; ++c) sum[c] += img[j * 4 + c];
                        ++cnt;
                    }
                if (cnt == 0) continue;
                for (int c = 0; c < 3; ++c) img[i * 4 + c] = (u8)(sum[c] / cnt);
                done.push_back(i);
            }
        if (done.empty()) break;
        for (size_t i : done) hole[i] = 0;
    }
    return true;
}

bgfx::TextureHandle loadTextureFilled(const std::string& path, u8 kr, u8 kg, u8 kb, int tol, u64 samplerFlags) {
    std::vector<u8> img;
    int w = 0, h = 0;
    if (!loadImageFilled(path, kr, kg, kb, tol, img, w, h)) return BGFX_INVALID_HANDLE;
    return uploadMipmapped(std::move(img), w, h, samplerFlags);
}

bgfx::TextureHandle createTextureRGBA(std::vector<u8> rgba, int w, int h, u64 samplerFlags) {
    return uploadMipmapped(std::move(rgba), w, h, samplerFlags);
}

} // namespace wg
