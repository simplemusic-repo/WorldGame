#include "character/Look.h"

#include <algorithm>
#include <cmath>

namespace wg::looks {

namespace {

const char* kHairGnom[kCount] = {
    "Klassisch", "Haarkranz", "Zopf", "Dutt", "Irokese",
    "Lange Haare", "Stachelkopf", "Wikingerzöpfe", "Wuschelkopf", "Tolle" };
const char* kHairGnomin[kCount] = {
    "Zwei Zöpfe", "Pferdeschwanz", "Lang und offen", "Dutt", "Zwei Dutts",
    "Bob", "Seitenzopf", "Hoher Zopf", "Lange Zöpfe", "Lockenmähne" };
const char* kBeard[kCount] = {
    "Vollbart", "Ohne Bart", "Schnurrbart", "Spitzbart", "Langer Bart",
    "Zwirbelbart", "Geflochten", "Stoppeln", "Backenbart", "Zauberbart" };
const char* kColor[kCount] = {
    "Eisblau", "Rosa", "Schwarz", "Dunkelbraun", "Kastanie",
    "Kupferrot", "Blond", "Silber", "Waldgrün", "Violett" };
const glm::vec3 kRGB[kCount] = {
    { 70, 178, 222 }, { 234, 96, 150 }, { 52, 48, 58 }, { 98, 62, 40 }, { 152, 78, 42 },
    { 214, 92, 44 }, { 238, 198, 98 }, { 210, 214, 222 }, { 76, 164, 86 }, { 146, 88, 206 } };

inline f32 lum(const u8* p) { return 0.30f * p[0] + 0.59f * p[1] + 0.11f * p[2]; }

inline f32 hash(int x, int y) {
    u32 h = (u32)x * 374761393u + (u32)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (f32)((h ^ (h >> 16)) & 0xFFFF) / 65535.f;
}

inline void put(u8* p, glm::vec3 c) {
    // über 255: Richtung Weiß auslaufen statt hart abschneiden
    const f32 mx = std::max(c.r, std::max(c.g, c.b));
    if (mx > 255.f) c += (mx - 255.f) * 0.6f;
    p[0] = (u8)std::clamp(c.r, 0.f, 255.f);
    p[1] = (u8)std::clamp(c.g, 0.f, 255.f);
    p[2] = (u8)std::clamp(c.b, 0.f, 255.f);
}

} // namespace

namespace { inline int idx(int i) { return i < 0 ? 0 : i >= kCount ? kCount - 1 : i; } }
const char* hairName(int skin, int i) {
    const int k = idx(i);
    return skin == 1 ? kHairGnomin[k] : kHairGnom[k];
}
const char* beardName(int i) { return kBeard[idx(i)]; }
const char* colorName(int i) { return kColor[idx(i)]; }
glm::vec3 color(int i) { return kRGB[idx(i)] / 255.f; }

void paint(std::vector<u8>& img, int w, int h, const Look& lk) {
    if (w <= 0 || h <= 0 || img.size() < (size_t)w * h * 4) return;
    const f32 sc = (f32)w / 1024.f;   // Koordinaten unten gelten für 1024 × 1024
    const int ox = lk.skin == 1 ? 512 : 0;
    auto at = [&](int x, int y) -> u8* {
        const int px = std::clamp((int)std::lround(x * sc), 0, w - 1), py = std::clamp((int)std::lround(y * sc), 0, h - 1);
        return &img[((size_t)py * w + px) * 4];
    };

    // Haarfarbe im Bild erkennen: Gnom blau, Gnomin pink
    auto isHair = [&](const u8* p) {
        const int r = p[0], g = p[1], b = p[2];
        return lk.skin == 1 ? (r > 140 && b > g + 15) : (b > r + 40 && b > 60);
    };
    // Vorderseite des Kopfes (Gesicht) im Bild
    const int fx0 = 190 + ox, fx1 = 322 + ox, fy0 = 183, fyBeard = 270, fy1 = 400;
    auto inFace = [&](int x, int y) { return x >= fx0 && x <= fx1 && y >= fy0 && y <= fy1; };
    auto isEye = [&](int x, int y) { return lk.skin == 0 && inFace(x, y) && y >= 244 && y < 268; };   // blaue Iris
    auto isBeard = [&](int x, int y) { return lk.skin == 0 && inFace(x, y) && y >= fyBeard; };

    const int hx0 = 55 + ox, hx1 = 458 + ox, hy0 = 45, hy1 = 460;   // ganzer Kopf (ausgeklappt)

    // mittlere Helligkeit des gemalten Haars und Hautfarbe (Stirn)
    f32 lsum = 0.f; int lcnt = 0;
    glm::vec3 skin(0.f); int scnt = 0;
    for (int y = hy0; y <= hy1; y += 2)
        for (int x = hx0; x <= hx1; x += 2) {
            const u8* p = at(x, y);
            if (isHair(p) && !isEye(x, y)) { lsum += lum(p); ++lcnt; }
            else if (inFace(x, y) && y > 236 && y < 290 && p[0] > 170 && p[0] > p[1] && p[1] > p[2]) {
                skin += glm::vec3(p[0], p[1], p[2]); ++scnt;
            }
        }
    const f32 Lb = lcnt ? lsum / (f32)lcnt : 128.f;
    skin = scnt ? skin / (f32)scnt : glm::vec3(240, 196, 160);

    const int native = lk.skin == 1 ? 1 : 0;
    const glm::vec3 hairC = kRGB[idx(lk.hairCol)];
    const glm::vec3 beardC = kRGB[idx(lk.beardCol)];
    auto recolor = [&](u8* p, const glm::vec3& c) { put(p, c * (lum(p) / Lb)); };
    auto skinAt = [&](u8* p, int x, int y, f32 shade) {
        const f32 n = 0.97f + 0.05f * hash(x / 16, y / 16);   // ganz leichte Kunstpixel-Unruhe
        put(p, skin * shade * n);
    };

    // Bartform: welche Bart-Pixel bleiben (Gesichtskoordinaten in Einheiten, 0 = Mitte)
    auto keepBeard = [&](int x, int y) -> bool {
        const f32 u = ((f32)(x - fx0) / (f32)(fx1 - fx0) - 0.5f) * 8.5f;
        const bool stache = y >= 280 && y < 312 && std::abs(u) < 3.3f;
        switch (lk.beard) {
        case 1: case 7: return false;                          // ohne, Stoppeln
        case 2: case 5: return stache;                         // Schnurrbart, Zwirbelbart
        case 3: return stache || (std::abs(u) < 1.5f && y >= 312);   // Spitzbart
        case 8: return stache || std::abs(u) > 2.2f;           // Backenbart
        default: return true;                                  // Vollbart, lang, geflochten, Zauberbart
        }
    };
    const bool bald = lk.skin == 0 && lk.hair == 1;

    // jedes Pixel genau einmal (auch bei Tilesets, die nicht 1024 groß sind)
    for (int py = (int)(hy0 * sc); py <= std::min(h - 1, (int)(hy1 * sc)); ++py)
        for (int px = (int)(hx0 * sc); px <= std::min(w - 1, (int)(hx1 * sc)); ++px) {
            const int x = (int)((f32)px / sc), y = (int)((f32)py / sc);
            u8* p = &img[((size_t)py * w + px) * 4];
            // Glatze mit Haarkranz: Oberseite (auch Hinterkopf) und Stirn werden Haut
            if (bald) {
                const bool top = x >= 190 + ox && x <= 322 + ox && y >= 50 && y < 183;
                const bool brow = inFace(x, y) && isHair(p) &&
                                  ((y < 215 && x >= 206 + ox && x <= 306 + ox) || (y < 236 && x >= 242 + ox && x <= 270 + ox));
                if (top) { skinAt(p, x, y, 0.96f + 0.04f * (f32)(y - 50) / 133.f); continue; }
                if (brow) { skinAt(p, x, y, 1.f); continue; }
            }
            if (!isHair(p) || isEye(x, y)) continue;
            if (isBeard(x, y)) {
                if (keepBeard(x, y)) { if (lk.beardCol != native) recolor(p, beardC); continue; }
                const f32 shade = 1.f - 0.10f * std::clamp((f32)(y - fyBeard) / 100.f, 0.f, 1.f);
                skinAt(p, x, y, shade);
                if (lk.beard == 7 && hash(x / 8, y / 8) > 0.45f) {   // Stoppeln: Barthaar durchscheinen lassen
                    const glm::vec3 sc0(p[0], p[1], p[2]);
                    put(p, glm::mix(sc0, beardC * 0.8f, 0.35f));
                }
                continue;
            }
            if (lk.hairCol != native) recolor(p, hairC);
        }

    // Farbfelder für die Quader (Haarsträhnen, Bart, Band, Haut) im Kunstpixel-Stil
    auto fill = [&](const Patch& r, auto&& colorAt) {
        for (int py = (int)((r.y0 - 4.f) * sc); py < std::min(h, (int)((r.y1 + 4.f) * sc)); ++py)
            for (int px = (int)((r.x0 - 4.f) * sc); px < std::min(w, (int)((r.x1 + 4.f) * sc)); ++px) {
                u8* p = &img[((size_t)py * w + px) * 4];
                put(p, colorAt((int)((f32)px / sc), (int)((f32)py / sc)));
                p[3] = 255;
            }
    };
    fill(kHairPatch, [&](int x, int y) {
        const f32 streak = 0.9f + 0.12f * std::sin((f32)(x / 8) * 1.9f) + 0.10f * (hash(x / 8, y / 8) - 0.5f);
        return hairC * streak;
    });
    fill(kBeardPatch, [&](int x, int y) {
        const f32 v = 0.92f + 0.12f * std::sin((f32)(x / 8) * 2.3f + (f32)(y / 16)) + 0.08f * (hash(x / 8, y / 8 + 50) - 0.5f);
        return (lk.skin == 0 ? beardC : hairC) * v;
    });
    fill(kTiePatch, [&](int x, int y) {
        const glm::vec3 c = lk.skin == 1 ? glm::vec3(236, 186, 64) : glm::vec3(96, 62, 36);   // Gold bzw. Leder
        return c * (0.92f + 0.14f * hash(x / 8, y / 8 + 90));
    });
    fill(kSkinPatch, [&](int x, int y) { return skin * (0.97f + 0.05f * hash(x / 16, y / 16 + 7)); });
}

} // namespace wg::looks
