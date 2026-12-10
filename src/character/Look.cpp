#include "character/Look.h"
#include "game/Gear.h"

#include <algorithm>
#include <cmath>

namespace wg::looks {

namespace {

const char* kHairGnom[kCount + 1] = {
    "Klassisch", "Haarkranz", "Zopf", "Dutt", "Irokese",
    "Lange Haare", "Stachelkopf", "Wikingerzöpfe", "Wuschelkopf", "Tolle", "Glatze" };
const char* kHairGnomin[kCount] = {
    "Zwei Zöpfe", "Pferdeschwanz", "Lang und offen", "Dutt", "Zwei Dutts",
    "Bob", "Seitenzopf", "Hoher Zopf", "Lange Zöpfe", "Lockenmähne" };
const char* kHairZwerg[kCount + 1] = {
    "Klassisch", "Haarkranz", "Kriegerzopf", "Kriegerknoten", "Irokese",
    "Lange Mähne", "Wilde Mähne", "Wikingerzöpfe", "Geflochtene Mähne", "Schmiedeknoten", "Glatze" };
const char* kHairZwergin[kCount] = {
    "Seitenzöpfe", "Pferdeschwanz", "Lang und offen", "Dutt", "Zwei Dutts",
    "Zopfkranz", "Seitenzopf", "Hoher Zopf", "Lange Zöpfe", "Lockenmähne" };
const char* kBeard[kCount] = {
    "Vollbart", "Ohne Bart", "Schnurrbart", "Spitzbart", "Langer Bart",
    "Zwirbelbart", "Geflochten", "Stoppeln", "Backenbart", "Zauberbart" };
const char* kBeardZwerg[kCount] = {   // Zwerge: immer reichlich Bart
    "Vollbart", "Langer Bart", "Geflochten", "Zwei Zöpfe", "Gabelbart",
    "Fächerbart", "Gürtelbart", "Kurz gestutzt", "Backenbart", "Ringbart" };
const char* kColor[kCount] = {
    "Eisblau", "Rosa", "Schwarz", "Dunkelbraun", "Kastanie",
    "Kupferrot", "Blond", "Silber", "Waldgrün", "Violett" };
const glm::vec3 kRGB[kCount] = {
    { 70, 178, 222 }, { 234, 96, 150 }, { 52, 48, 58 }, { 98, 62, 40 }, { 152, 78, 42 },
    { 214, 92, 44 }, { 238, 198, 98 }, { 210, 214, 222 }, { 76, 164, 86 }, { 146, 88, 206 } };

const char* kToneName[kTones] = { "Wie gemalt", "Rosig", "Gebräunt", "Oliv", "Braun", "Dunkelbraun" };
// Zielhaut (Stirn) – Eintrag 0 ist die gemalte Haut des Tilesets
const glm::vec3 kToneRGB[kTones] = {
    { 0, 0, 0 }, { 246, 186, 170 }, { 214, 160, 112 }, { 196, 160, 108 }, { 150, 98, 64 }, { 98, 62, 42 } };
const glm::vec3 kNativeSkin[2] = { { 247, 214, 170 }, { 232, 180, 140 } };   // Gnome, Zwerge (Anzeige)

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
const char* raceName(int skin) {
    static const char* n[kRaces] = { "Gnom", "Gnomin", "Zwerg", "Zwergin" };
    return n[skin < 0 ? 0 : skin >= kRaces ? kRaces - 1 : skin];
}
const char* skinFile(int skin) { return skin >= 2 ? "skins/dwarf_skins.jpg" : "skins/gnome_skins.jpg"; }
int hairCount(int skin) { return skin == 0 || skin == 2 ? kCount + 1 : kCount; }   // Männer: dazu die Glatze
const char* hairName(int skin, int i) {
    const int k = std::clamp(i, 0, hairCount(skin) - 1);
    switch (skin) {
    case 1: return kHairGnomin[k];
    case 2: return kHairZwerg[k];
    case 3: return kHairZwergin[k];
    default: return kHairGnom[k];
    }
}
const char* beardName(int skin, int i) { return skin >= 2 ? kBeardZwerg[idx(i)] : kBeard[idx(i)]; }
const char* colorName(int i) { return kColor[idx(i)]; }
glm::vec3 color(int i) { return kRGB[idx(i)] / 255.f; }
namespace { inline int tidx(int i) { return i < 0 ? 0 : i >= kTones ? kTones - 1 : i; } }
glm::vec3 toneColor(int skin, int i) { return (tidx(i) == 0 ? kNativeSkin[skin >= 2 ? 1 : 0] : kToneRGB[tidx(i)]) / 255.f; }
const char* toneName(int i) { return kToneName[tidx(i)]; }

void paint(std::vector<u8>& img, int w, int h, const Look& lk) {
    if (w <= 0 || h <= 0 || img.size() < (size_t)w * h * 4) return;
    const f32 sc = (f32)w / 1024.f;   // Koordinaten unten gelten für 1024 × 1024
    const int ox = lk.female() ? 512 : 0;
    const bool man = lk.hasBeard();
    auto at = [&](int x, int y) -> u8* {
        const int px = std::clamp((int)std::lround(x * sc), 0, w - 1), py = std::clamp((int)std::lround(y * sc), 0, h - 1);
        return &img[((size_t)py * w + px) * 4];
    };

    // Haarfarbe im Bild erkennen: Gnom blau, Gnomin pink, Zwerge kupfer-/kastanienbraun
    auto isHairRaw = [&](const u8* p) {
        const int r = p[0], g = p[1], b = p[2];
        if (lk.dwarf()) {
            const bool gold = r > 190 && g > 150 && b < 100;   // Bartperlen und Ringe bleiben
            return !gold && g < 0.66f * r && b < 0.42f * r && lum(p) < 175.f;
        }
        return lk.skin == 1 ? (r > 140 && b > g + 15) : (b > r + 40 && b > 60);
    };
    // Vorderseite des Kopfes (Gesicht) im Bild
    const int fx0 = 190 + ox, fx1 = 322 + ox, fy0 = 183, fyBeard = 270, fy1 = 400;
    auto inFace = [&](int x, int y) { return x >= fx0 && x <= fx1 && y >= fy0 && y <= fy1; };
    auto isEye = [&](int x, int y) { return lk.skin == 0 && inFace(x, y) && y >= 244 && y < 268; };   // blaue Iris
    const int beardY = lk.dwarf() ? 282 : fyBeard;
    auto isBeard = [&](int x, int y) { return man && inFace(x, y) && y >= beardY; };

    const int hx0 = 55 + ox, hx1 = 466 + ox, hy0 = 45, hy1 = 460;   // ganzer Kopf (ausgeklappt)
    // Haarmaske einmal bestimmen und kleine Lücken (Glanzlichter) schließen
    const int mw = hx1 - hx0 + 1, mh = hy1 - hy0 + 1;
    std::vector<u8> mask((size_t)mw * mh, 0);
    for (int y = hy0; y <= hy1; ++y)
        for (int x = hx0; x <= hx1; ++x) mask[(size_t)(y - hy0) * mw + (x - hx0)] = isHairRaw(at(x, y)) ? 1 : 0;
    if (lk.dwarf()) {
        std::vector<u8> m2 = mask;
        for (int y = 1; y < mh - 1; ++y)
            for (int x = 1; x < mw - 1; ++x) {
                if (mask[(size_t)y * mw + x]) continue;
                int n = 0;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) n += mask[(size_t)(y + dy) * mw + (x + dx)];
                const u8* p = at(x + hx0, y + hy0);
                const bool gold = p[0] > 190 && p[1] > 150 && p[2] < 100;
                if (n >= 6 && !gold && lum(p) < 215.f) m2[(size_t)y * mw + x] = 1;
            }
        mask.swap(m2);
    }
    auto isHairAt = [&](int x, int y) {
        if (x < hx0 || x > hx1 || y < hy0 || y > hy1) return false;
        return mask[(size_t)(y - hy0) * mw + (x - hx0)] != 0;
    };

    // mittlere Helligkeit des gemalten Haars und Hautfarbe (Stirn)
    f32 lsum = 0.f; int lcnt = 0;
    glm::vec3 skin(0.f); int scnt = 0;
    for (int y = hy0; y <= hy1; y += 2)
        for (int x = hx0; x <= hx1; x += 2) {
            const u8* p = at(x, y);
            if (isHairAt(x, y) && !isEye(x, y)) { lsum += lum(p); ++lcnt; }
            else if (inFace(x, y) && y > 236 && y < 290 && p[0] > 170 && p[0] > p[1] && p[1] > p[2]) {
                skin += glm::vec3(p[0], p[1], p[2]); ++scnt;
            }
        }
    const f32 Lb = lcnt ? lsum / (f32)lcnt : 128.f;
    skin = scnt ? skin / (f32)scnt : glm::vec3(240, 196, 160);

    // Hautfarbe: alle hautfarbenen Pixel (Kopf, Körper, Arme, Beine) mit Schattierung umfärben
    if (tidx(lk.tone) != 0) {
        const glm::vec3 target = kToneRGB[tidx(lk.tone)];
        const glm::vec3 k = target / glm::max(skin, glm::vec3(1.f));
        const f32 ss = skin.r + skin.g + skin.b, Ls = 0.30f * skin.r + 0.59f * skin.g + 0.11f * skin.b;
        const glm::vec2 sch(skin.r / ss, skin.g / ss);
        for (int py = 0; py < h; ++py)
            for (int px = 0; px < w; ++px) {
                const int x = (int)((f32)px / sc), y = (int)((f32)py / sc);
                if (isHairAt(x, y) || isEye(x, y)) continue;
                u8* p = &img[((size_t)py * w + px) * 4];
                const f32 sum = (f32)p[0] + p[1] + p[2], L = lum(p);
                if (sum < 30.f || L < 0.30f * Ls || L > 1.25f * Ls) continue;
                const glm::vec2 ch((f32)p[0] / sum, (f32)p[1] / sum);
                const f32 d = glm::length(ch - sch);
                if (d > 0.06f) continue;
                const f32 wgt = std::clamp((0.06f - d) / 0.025f, 0.f, 1.f);   // weicher Übergang am Rand
                const glm::vec3 c(p[0], p[1], p[2]);
                put(p, glm::mix(c, c * k, wgt));
            }
        skin = target;
    }

    const int native = Look::nativeColor(lk.skin);
    const glm::vec3 hairC = kRGB[idx(lk.hairCol)];
    const glm::vec3 beardC = kRGB[idx(lk.beardCol)];
    auto recolor = [&](u8* p, const glm::vec3& c) { put(p, c * (lum(p) / Lb)); };
    auto skinAt = [&](u8* p, int x, int y, f32 shade) {
        const f32 n = 0.97f + 0.05f * hash(x / 16, y / 16);   // ganz leichte Kunstpixel-Unruhe
        put(p, skin * shade * n);
    };

    // Vorlagen für die 3D-Haare und -Bärte aus dem gemalten Haar bzw. Bart (vor dem Kahlmachen), umgefärbt
    constexpr int PS = 60;   // Feldgröße
    std::vector<glm::vec3> hairTpl((size_t)PS * PS), beardTpl((size_t)PS * PS);
    {
        auto grab = [&](std::vector<glm::vec3>& dst, int x0, int y0, int x1, int y1, const glm::vec3& col, bool recol) {
            glm::vec3 avg(0.f); int na = 0;
            for (int y = y0; y < y1; y += 2) for (int x = x0; x < x1; x += 2) if (isHairAt(x, y)) { const u8* q = at(x, y); avg += glm::vec3(q[0], q[1], q[2]); ++na; }
            avg = na ? avg / (f32)na : col;
            for (int j = 0; j < PS; ++j)
                for (int i = 0; i < PS; ++i) {
                    const int x = x0 + (x1 - x0) * i / PS, y = y0 + (y1 - y0) * j / PS;
                    const u8* q = at(x, y);
                    glm::vec3 c = isHairAt(x, y) ? glm::vec3(q[0], q[1], q[2]) : avg;
                    if (recol) c = col * (0.30f * c.r + 0.59f * c.g + 0.11f * c.b) / Lb;
                    dst[(size_t)j * PS + i] = c;
                }
        };
        grab(hairTpl, 196 + ox, 56, 316 + ox, 176, hairC, lk.hairCol != native);
        if (man) grab(beardTpl, 210 + ox, lk.dwarf() ? 326 : 330, 302 + ox, 370, beardC, lk.beardCol != native);
        else beardTpl = hairTpl;
    }
    // Augenbrauen bleiben gemalt (in Haarfarbe); Gnomin hat dunkle Wimpern statt farbiger Brauen
    auto isBrow = [&](int x, int y) {
        if (lk.skin == 1 || !inFace(x, y) || y < 214 || y >= 252 || isBeard(x, y)) return false;
        const int xr = x - ox;
        return xr >= 198 && xr <= 314 && !(xr >= 244 && xr <= 268);
    };

    // Kopf kahl und Gesicht glatt: alles gemalte Haar wird Haut (Haare und Bärte sind jetzt 3D-Teile)
    for (int py = (int)(hy0 * sc); py <= std::min(h - 1, (int)(hy1 * sc)); ++py)
        for (int px = (int)(hx0 * sc); px <= std::min(w - 1, (int)(hx1 * sc)); ++px) {
            const int x = (int)((f32)px / sc), y = (int)((f32)py / sc);
            u8* p = &img[((size_t)py * w + px) * 4];
            if (!isHairAt(x, y) || isEye(x, y)) continue;
            if (isBrow(x, y)) { if (lk.hairCol != native) recolor(p, hairC); continue; }
            f32 shade = y < 183 ? 1.0f : 0.97f;                                   // Schädeldecke etwas heller
            if (isBeard(x, y)) shade = 1.f - 0.10f * std::clamp((f32)(y - beardY) / 100.f, 0.f, 1.f);
            skinAt(p, x, y, shade);
            if (isBeard(x, y) && !lk.dwarf() && lk.beard == 7 && hash(x / 8, y / 8) > 0.45f) {   // Stoppeln: gemalt
                const glm::vec3 sc0(p[0], p[1], p[2]);
                put(p, glm::mix(sc0, beardC * 0.8f, 0.35f));
            }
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
    auto tpl = [&](const std::vector<glm::vec3>& t, const Patch& r, int x, int y) {
        const int i = std::clamp((int)((f32)(x - r.x0) / (r.x1 - r.x0) * PS), 0, PS - 1);
        const int j = std::clamp((int)((f32)(y - r.y0) / (r.y1 - r.y0) * PS), 0, PS - 1);
        return t[(size_t)j * PS + i];
    };
    fill(kHairPatch, [&](int x, int y) { return tpl(hairTpl, kHairPatch, x, y); });     // gemaltes Haar des Spielers
    fill(kBeardPatch, [&](int x, int y) { return tpl(beardTpl, kBeardPatch, x, y); });  // gemalter Bart
    fill(kTiePatch, [&](int x, int y) {
        const glm::vec3 c = lk.skin == 0 ? glm::vec3(96, 62, 36) : glm::vec3(236, 186, 64);   // Leder bzw. Gold
        return c * (0.92f + 0.14f * hash(x / 8, y / 8 + 90));
    });
    fill(kSkinPatch, [&](int x, int y) { return skin * (0.97f + 0.05f * hash(x / 16, y / 16 + 7)); });
    fill(kLeatherPatch, [&](int x, int y) {   // Leder mit Naht am Rand
        const bool seam = (x / 4) % 4 == 0 && ((int)(y - kLeatherPatch.y0) < 8 || (int)(kLeatherPatch.y1 - y) < 8);
        return glm::vec3(118, 74, 42) * (seam ? 0.7f : 0.9f + 0.16f * hash(x / 8, y / 8 + 130));
    });
    fill(kClothPatch, [&](int x, int y) {     // grober Stoff, waldgrün
        return glm::vec3(58, 104, 66) * (0.88f + 0.10f * (((x / 4) + (y / 4)) % 2) + 0.08f * hash(x / 8, y / 8 + 170));
    });
    fill(kLinenPatch, [&](int x, int y) {     // Leinen: feines Gewebe, Saum oben und unten
        const bool hem = (int)(y - kLinenPatch.y0) < 5 || (int)(kLinenPatch.y1 - y) < 5;
        return glm::vec3(214, 200, 170) * ((hem ? 0.86f : 0.95f) + 0.05f * (((x / 3) + (y / 3)) % 2) + 0.05f * hash(x / 8, y / 8 + 240));
    });
    fill(kPantsPatch, [&](int x, int y) {     // Wanderhose: olivgrüner fester Stoff mit Längsnaht
        const bool seam = ((x - (int)kPantsPatch.x0) / 4) % 8 == 0;
        return glm::vec3(96, 110, 72) * ((seam ? 0.8f : 0.92f) + 0.08f * hash(x / 8, y / 8 + 260));
    });
    fill(kSolePatch, [&](int x, int y) { return glm::vec3(58, 38, 24) * (0.9f + 0.12f * hash(x / 8, y / 8 + 280)); });
    // Ausrüstung: Farbfelder je angelegtem Stück im Muster seines Materials
    auto matColor = [&](u8 mat, const glm::vec3& c01, const Patch& r, int x, int y, int salt) -> glm::vec3 {
        const glm::vec3 c = c01 * 255.f;
        const f32 u = ((f32)x - r.x0) / (r.x1 - r.x0), v = ((f32)y - r.y0) / (r.y1 - r.y0);
        const f32 n = hash(x / 3, y / 3 + salt);
        const bool edge = u < 0.08f || u > 0.92f || v < 0.08f || v > 0.92f;
        switch (mat) {
        case MLinen:   return c * (0.93f + 0.05f * (f32)(((x / 2) + (y / 2)) % 2) + 0.04f * n) * (edge ? 0.88f : 1.f);
        case MCloth:   return c * (0.88f + 0.08f * (f32)(((x / 3) + (y / 3)) % 2) + 0.08f * n) * (edge ? 0.86f : 1.f);
        case MLeather: return c * ((edge && ((x + y) / 3) % 3 == 0) ? 0.70f : 0.88f + 0.16f * n);   // Naht am Rand
        case MMetal: case MBrass: {
            const f32 shine = 0.80f + 0.40f * std::max(0.f, 1.f - std::abs(u - v - 0.1f) * 3.5f);   // Glanzstreifen
            const bool rivet = (u < 0.18f || u > 0.82f) && (v < 0.18f || v > 0.82f);
            return c * (rivet ? 1.25f : shine * (edge ? 0.72f : 1.f) * (0.95f + 0.08f * n));
        }
        case MFur:     return c * (0.70f + 0.50f * hash(x / 2, y / 5 + salt)) * (1.f - 0.15f * v);   // Strähnen
        case MSilk:    return c * (0.86f + 0.30f * std::max(0.f, 1.f - std::abs(u + v - 0.9f) * 2.2f)) * (edge ? 0.9f : 1.f);
        case MCrystal: case MGem: {
            const f32 f = std::abs(std::fmod(u * 3.f + v * 2.f, 1.f) - 0.5f);   // Facetten
            return c * (0.80f + 0.55f * f + 0.1f * n);
        }
        case MStriped: {
            const bool st = ((int)(v * 8.f)) % 2 == 0;   // Längsstreifen bzw. Strohbänder
            return (st ? c : c * 0.62f) * (0.92f + 0.1f * n);
        }
        default: return c;
        }
    };
    for (int s = 0; s < GearSlots; ++s) {
        const GearDef* d = gearDef(lk.gear[(size_t)s]);
        if (!d) continue;
        const Patch p0 = gearPatch(s, 0), p1 = gearPatch(s, 1), p2 = gearPatch(s, 2);
        fill(p0, [&](int x, int y) { return matColor(d->mat, d->color, p0, x, y, 11 + s); });
        fill(p1, [&](int x, int y) { return matColor(d->trimMat, d->trim, p1, x, y, 31 + s); });
        // Schmuck: Edelsteine/Glas facettiert, sonst poliertes Metall
        const bool gem = d->accent.b > d->accent.r + 0.15f || d->accent.r > d->accent.g + 0.35f;
        fill(p2, [&](int x, int y) { return matColor(gem ? MGem : MBrass, d->accent, p2, x, y, 51 + s); });
    }
    fill(kCopperPatch, [&](int x, int y) {    // gehämmertes Kupfer mit Glanz
        const f32 shine = 0.85f + 0.3f * std::max(0.f, 1.f - std::abs((f32)(x - y - 60) / 30.f));
        return glm::vec3(196, 112, 58) * (shine + 0.12f * (hash(x / 8, y / 8 + 210) - 0.5f));
    });
}

} // namespace wg::looks
