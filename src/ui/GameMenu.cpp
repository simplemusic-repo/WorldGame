#include "GameMenu.h"
#include "core/Theme.h"
#include "UiRenderer.h"
#include "core/Window.h"
#include "core/GraphicsSettings.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>

namespace wg {

namespace {

constexpr f32 kPi = 3.14159265358979f;

// ── kleine Helfer zum Malen der Menü-Grafiken ───────────────────
struct Img {
    int w, h; std::vector<u8> px;
    Img(int W, int H) : w(W), h(H), px((size_t)W * H * 4, 0) {}
    void set(int x, int y, glm::vec3 c, f32 a) {
        u8* p = &px[((size_t)y * w + x) * 4];
        p[0] = (u8)std::clamp(c.r * 255.f, 0.f, 255.f);
        p[1] = (u8)std::clamp(c.g * 255.f, 0.f, 255.f);
        p[2] = (u8)std::clamp(c.b * 255.f, 0.f, 255.f);
        p[3] = (u8)std::clamp(a * 255.f, 0.f, 255.f);
    }
    // Blockstil: das Bild in Pixel-Blöcke (4 × 4) zerlegen – gestufte Ecken, klare Kanten,
    // abgestufte Farben (passend zur Blockwelt); scharf gezeichnet (keine Weichzeichnung)
    bgfx::TextureHandle upload(bool pixel = true) const {
        if (!pixel)   // weiche Verläufe (Schein, Abdunklung) bleiben weich
            return bgfx::createTexture2D((u16)w, (u16)h, false, 1, bgfx::TextureFormat::RGBA8,
                                         BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP, bgfx::copy(px.data(), (u32)px.size()));
        constexpr int B = 4;
        std::vector<u8> out(px.size());
        for (int by = 0; by < h; by += B)
            for (int bx = 0; bx < w; bx += B) {
                f32 sum[4] = { 0, 0, 0, 0 }; int n = 0;
                for (int y = by; y < std::min(by + B, h); ++y)
                    for (int x = bx; x < std::min(bx + B, w); ++x, ++n) {
                        const u8* q = &px[((size_t)y * w + x) * 4];
                        const f32 a = q[3] / 255.f;
                        for (int c = 0; c < 3; ++c) sum[c] += q[c] * a;
                        sum[3] += a;
                    }
                const f32 a = sum[3] / (f32)n;
                u8 col[4] = { 0, 0, 0, 0 };
                if (a > 0.5f)
                    for (int c = 0; c < 3; ++c)
                        col[c] = (u8)std::clamp(std::round(sum[c] / std::max(sum[3], 1e-3f) / 12.f) * 12.f, 0.f, 255.f);
                col[3] = a > 0.5f ? (u8)std::clamp(a * 1.4f * 255.f, 0.f, 255.f) : 0;
                for (int y = by; y < std::min(by + B, h); ++y)
                    for (int x = bx; x < std::min(bx + B, w); ++x)
                        std::memcpy(&out[((size_t)y * w + x) * 4], col, 4);
            }
        return bgfx::createTexture2D((u16)w, (u16)h, false, 1, bgfx::TextureFormat::RGBA8,
                                     BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP | BGFX_SAMPLER_POINT,
                                     bgfx::copy(out.data(), (u32)out.size()));
    }
};

f32 sdRoundRect(glm::vec2 p, glm::vec2 halfSize, f32 r) {
    const glm::vec2 q = glm::abs(p) - halfSize + glm::vec2(r);
    return glm::length(glm::max(q, glm::vec2(0.f))) + std::min(std::max(q.x, q.y), 0.f) - r;
}
f32 hash2(f32 x, f32 y) { const f32 h = std::sin(x * 127.1f + y * 311.7f) * 43758.5453f; return h - std::floor(h); }
f32 vnoise(f32 x, f32 y) {
    const f32 ix = std::floor(x), iy = std::floor(y), fx = x - ix, fy = y - iy;
    const f32 ux = fx * fx * (3 - 2 * fx), uy = fy * fy * (3 - 2 * fy);
    const f32 a = hash2(ix, iy), b = hash2(ix + 1, iy), c = hash2(ix, iy + 1), d = hash2(ix + 1, iy + 1);
    return a + (b - a) * ux + (c - a) * uy + (a - b - c + d) * ux * uy;
}
f32 sat(f32 v) { return std::clamp(v, 0.f, 1.f); }
f32 smooth(f32 a, f32 b, f32 x) { const f32 t = sat((x - a) / (b - a)); return t * t * (3 - 2 * t); }

// Metall der Rahmen: kühles Silber/Stahl (kein Gold)
const glm::vec3 kBrassDark(0.17f, 0.21f, 0.27f), kBrass(0.52f, 0.59f, 0.67f), kBrassLight(0.88f, 0.93f, 0.98f);

// Messing mit Wölbung: t = 0 … 1 quer über das Band, top = Lichteinfall von oben
glm::vec3 brass(f32 t, f32 top) {
    const f32 bevel = std::sin(t * kPi);
    glm::vec3 c = glm::mix(kBrassDark, kBrass, smooth(0.f, 0.6f, bevel));
    c = glm::mix(c, kBrassLight, smooth(0.65f, 1.f, bevel) * (0.5f + 0.5f * top));
    return c * (0.85f + 0.25f * top);
}

// Niete: gewölbter Messingknopf mit Glanzpunkt
bool rivet(glm::vec2 p, glm::vec2 c, f32 r, glm::vec3& out, f32& a) {
    const f32 d = glm::length(p - c);
    if (d > r + 1.f) return false;
    const glm::vec2 l = (p - c) / r;
    const f32 h = std::sqrt(std::max(0.f, 1.f - glm::dot(l, l)));
    const f32 light = sat(0.55f + 0.6f * (-l.x * 0.4f - l.y * 0.7f + h * 0.5f));
    out = glm::mix(kBrassDark, kBrassLight, light);
    out = glm::mix(out, glm::vec3(0.95f, 0.98f, 1.f), smooth(0.25f, 0.0f, glm::length(l - glm::vec2(-0.35f, -0.4f))) * 0.8f);
    out = glm::mix(out, kBrassDark * 0.6f, smooth(r - 1.5f, r, d));
    a = sat(r + 0.5f - d);
    return true;
}

// Kupfer (Winkel, Nieten): warmes Orange-Braun mit Glanz
glm::vec3 copper(f32 t, f32 top) {
    const glm::vec3 dark(0.45f, 0.20f, 0.10f), mid(0.80f, 0.42f, 0.22f), light(1.0f, 0.70f, 0.48f);
    const f32 bevel = std::sin(t * kPi);
    glm::vec3 c = glm::mix(dark, mid, smooth(0.f, 0.6f, bevel));
    return glm::mix(c, light, smooth(0.7f, 1.f, bevel) * (0.4f + 0.6f * top));
}

bool copperRivet(glm::vec2 p, glm::vec2 c, f32 r, glm::vec3& out, f32& a) {
    const f32 d = glm::length(p - c);
    if (d > r + 1.f) return false;
    const glm::vec2 l = (p - c) / r;
    const f32 light = sat(0.55f + 0.6f * (-l.x * 0.4f - l.y * 0.7f));
    out = glm::mix(glm::vec3(0.40f, 0.17f, 0.08f), glm::vec3(1.0f, 0.72f, 0.50f), light);
    out = glm::mix(out, glm::vec3(0.25f, 0.10f, 0.05f), smooth(r - 1.5f, r, d));
    a = sat(r + 0.5f - d);
    return true;
}

// Panel: Rahmen aus Steinblöcken mit Moos, Kupferwinkel mit Nieten in den Ecken,
// Fläche dunkles Schieferblau mit angedeuteten Steinfugen (wie die Vorlage des Spielers)
bgfx::TextureHandle makePanel() {
    constexpr int N = 256;
    constexpr f32 kFrame = 22.f;
    Img img(N, N);
    for (int y = 0; y < N; ++y)
        for (int x = 0; x < N; ++x) {
            const glm::vec2 p(x + 0.5f - N * 0.5f, y + 0.5f - N * 0.5f);
            const f32 sd = sdRoundRect(p, glm::vec2(N * 0.5f - 3.f), 4.f);
            const f32 alpha = sat(0.5f - sd);
            if (alpha <= 0.f) continue;
            const f32 top = 1.f - (f32)y / N;
            glm::vec3 c;
            if (sd > -kFrame) {
                // Steinblöcke entlang des Rahmens: Fugen alle ~26 px, je Block etwas andere Helligkeit
                const bool horiz = std::abs(p.y) > std::abs(p.x);
                const f32 along = horiz ? (f32)x : (f32)y;
                const f32 blk = std::floor(along / 26.f);
                const f32 joint = std::min(std::fmod(along, 26.f), 26.f - std::fmod(along, 26.f));
                const f32 depth = -sd / kFrame;
                c = glm::vec3(0.56f, 0.58f, 0.60f) * (0.86f + 0.16f * hash2(blk, horiz ? 1.f : 2.f) + 0.10f * vnoise(x * 0.25f, y * 0.25f));
                c *= 0.80f + 0.30f * std::sin(depth * kPi);                          // gewölbt
                if (joint < 1.6f || depth < 0.08f || depth > 0.92f) c *= 0.45f;      // Fugen und Kanten
                const f32 moss = smooth(0.62f, 0.78f, vnoise(x * 0.11f + 3.f, y * 0.11f));   // Moosflecken
                c = glm::mix(c, glm::vec3(0.40f, 0.56f, 0.22f), moss * 0.75f);
            } else if (sd > -kFrame - 3.f) {
                c = glm::vec3(0.30f, 0.18f, 0.10f);                                  // Holzleiste innen
            } else {
                // Schieferblau mit Steinfugen (sehr dezent)
                const f32 gx = std::fmod((f32)x + (std::fmod(std::floor(y / 30.f), 2.f) * 22.f), 44.f), gy = std::fmod((f32)y, 30.f);
                const bool j = gx < 1.5f || gy < 1.5f;
                c = glm::vec3(0.15f, 0.20f, 0.28f) * (0.90f + 0.12f * vnoise(x * 0.18f, y * 0.18f));
                if (j) c *= 0.78f;
                c *= 0.78f + 0.22f * smooth(-kFrame - 3.f, -kFrame - 30.f, sd);   // Schatten unter dem Rahmen
            }
            // Kupferwinkel in den Ecken (L-Form) mit Nieten
            for (int q = 0; q < 4; ++q) {
                const glm::vec2 cs((q & 1) ? 1.f : -1.f, (q & 2) ? 1.f : -1.f);
                const glm::vec2 lp = (p * cs) - glm::vec2(N * 0.5f - 3.f);      // lokal: Ecke bei (0,0), innen negativ
                const bool armA = lp.x > -46.f && lp.y > -16.f, armB = lp.y > -46.f && lp.x > -16.f;
                if (lp.x <= 0.f && lp.y <= 0.f && (armA || armB)) {
                    const f32 e = std::min(-lp.x, -lp.y);
                    c = copper(sat(std::min({ -lp.x, -lp.y, armA && !armB ? lp.y + 16.f : 99.f, armB && !armA ? lp.x + 16.f : 99.f }) / 16.f), top);
                    if (e < 1.2f) c *= 0.6f;
                }
                glm::vec3 rc; f32 ra;
                for (glm::vec2 rp : { glm::vec2(-8.f, -8.f), glm::vec2(-36.f, -8.f), glm::vec2(-8.f, -36.f) })
                    if (copperRivet(lp, rp, 3.8f, rc, ra)) c = glm::mix(c, rc, ra);
            }
            img.set(x, y, c, alpha);
        }
    return img.upload();
}

// Knopf: kräftiges Ziegelrot, dunkler Rand, Kupfernieten in den vier Ecken
bgfx::TextureHandle makeButton() {
    constexpr int W = 256, H = 96;
    Img img(W, H);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const glm::vec2 p(x + 0.5f - W * 0.5f, y + 0.5f - H * 0.5f);
            const f32 sd = sdRoundRect(p, glm::vec2(W * 0.5f - 3.f, H * 0.5f - 3.f), 4.f);
            const f32 alpha = sat(0.5f - sd);
            if (alpha <= 0.f) continue;
            const f32 v = (f32)y / H;
            glm::vec3 c;
            if (sd > -5.f) c = glm::vec3(0.22f, 0.07f, 0.05f);                       // dunkler Rand
            else {
                c = glm::mix(glm::vec3(0.80f, 0.29f, 0.20f), glm::vec3(0.55f, 0.16f, 0.11f), smooth(0.05f, 0.95f, v));
                c *= 0.92f + 0.10f * vnoise(x * 0.08f, y * 0.9f);                     // gemalte Längsstruktur
                c = glm::mix(c, glm::vec3(0.95f, 0.55f, 0.42f), smooth(-5.f, -9.f, sd) * (1.f - smooth(0.f, 0.2f, v)) * 0.35f);   // Lichtkante oben
                c *= 0.82f + 0.18f * smooth(-5.f, -14.f, sd);
            }
            glm::vec3 rc; f32 ra;
            for (glm::vec2 rp : { glm::vec2(-W * 0.5f + 14, -H * 0.5f + 14), glm::vec2(W * 0.5f - 14, -H * 0.5f + 14),
                                  glm::vec2(-W * 0.5f + 14, H * 0.5f - 14), glm::vec2(W * 0.5f - 14, H * 0.5f - 14) })
                if (copperRivet(p, rp, 6.f, rc, ra)) c = glm::mix(c, rc, ra);
            img.set(x, y, c, alpha);
        }
    return img.upload();
}

bgfx::TextureHandle makePlaque() {
    constexpr int W = 320, H = 96;
    Img img(W, H);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const glm::vec2 p(x + 0.5f - W * 0.5f, y + 0.5f - H * 0.5f);
            const f32 sd = sdRoundRect(p, glm::vec2(W * 0.5f - 3.f, H * 0.5f - 3.f), 4.f);
            const f32 alpha = sat(0.5f - sd);
            if (alpha <= 0.f) continue;
            const f32 top = 1.f - (f32)y / H;
            glm::vec3 c;
            if (sd > -7.f) c = glm::vec3(0.50f, 0.52f, 0.55f) * (0.75f + 0.3f * std::sin(-sd / 7.f * kPi));   // Steinrand
            else {
                // Holzbrett mit Maserung
                const f32 grain = std::sin(y * 0.55f + vnoise(x * 0.02f, y * 0.2f) * 6.f) * 0.5f + 0.5f;
                c = glm::mix(glm::vec3(0.36f, 0.22f, 0.12f), glm::vec3(0.50f, 0.32f, 0.18f), grain) * (0.85f + 0.2f * top);
            }
            glm::vec3 rc; f32 ra;
            for (glm::vec2 rp : { glm::vec2(-W * 0.5f + 18, -H * 0.5f + 18), glm::vec2(W * 0.5f - 18, -H * 0.5f + 18),
                                  glm::vec2(-W * 0.5f + 18, H * 0.5f - 18), glm::vec2(W * 0.5f - 18, H * 0.5f - 18) })
                if (copperRivet(p, rp, 7.f, rc, ra)) c = glm::mix(c, rc, ra);
            img.set(x, y, c, alpha);
        }
    return img.upload();
}

bgfx::TextureHandle makeGear() {
    constexpr int N = 256;
    constexpr int teeth = 12;
    Img img(N, N);
    for (int y = 0; y < N; ++y)
        for (int x = 0; x < N; ++x) {
            const glm::vec2 p(x + 0.5f - N * 0.5f, y + 0.5f - N * 0.5f);
            const f32 r = glm::length(p), a = std::atan2(p.y, p.x);
            // Zähne: abgerundete Rechteckwelle
            const f32 tw = std::cos(a * teeth);
            const f32 outer = 104.f + 18.f * smooth(-0.25f, 0.25f, tw);
            f32 d = r - outer;                                 // < 0 = innen
            d = std::max(d, 34.f - r);                         // Nabenloch
            // fünf runde Fenster
            for (int k = 0; k < 5; ++k) {
                const f32 wa = k * 2.f * kPi / 5.f;
                const glm::vec2 wc(std::cos(wa) * 70.f, std::sin(wa) * 70.f);
                d = std::max(d, 20.f - glm::length(p - wc));
            }
            const f32 alpha = sat(0.5f - d);
            if (alpha <= 0.f) continue;
            const f32 light = sat(0.6f - (p.y / N) * 0.9f - (p.x / N) * 0.3f);
            glm::vec3 c = glm::mix(glm::vec3(0.42f, 0.18f, 0.09f), glm::vec3(0.86f, 0.48f, 0.26f), light);   // Kupfer
            c = glm::mix(c, glm::vec3(1.0f, 0.74f, 0.52f), smooth(-6.f, -1.5f, d) * 0.6f * light);   // helle Kante
            c = glm::mix(c, glm::vec3(0.22f, 0.09f, 0.04f), smooth(-1.5f, 0.f, d));            // Umriss
            const f32 ring = 1.f - smooth(1.f, 2.5f, std::abs(r - 52.f));           // Zierrille
            c *= 1.f - ring * 0.25f;
            img.set(x, y, c, alpha);
        }
    return img.upload();
}

bgfx::TextureHandle makeGlow() {
    constexpr int W = 128, H = 64;
    Img img(W, H);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const glm::vec2 p(x + 0.5f - W * 0.5f, y + 0.5f - H * 0.5f);
            const f32 sd = sdRoundRect(p, glm::vec2(W * 0.5f - 22.f, H * 0.5f - 22.f), 8.f);
            const f32 a = std::exp(-std::max(sd, 0.f) / 7.f) * sat(1.f - sd / 22.f);
            img.set(x, y, glm::vec3(1.f), a);
        }
    return img.upload(false);
}

bgfx::TextureHandle makeVignette() {
    constexpr int N = 128;
    Img img(N, N);
    for (int y = 0; y < N; ++y)
        for (int x = 0; x < N; ++x) {
            const glm::vec2 p((x + 0.5f) / N * 2.f - 1.f, (y + 0.5f) / N * 2.f - 1.f);
            img.set(x, y, glm::vec3(0.02f, 0.04f, 0.06f), 0.25f + 0.5f * smooth(0.3f, 1.4f, glm::length(p)));
        }
    return img.upload(false);
}

} // namespace

GameMenu::~GameMenu() { shutdown(); }

void GameMenu::init(const std::string& assets) {
    (void)assets;   // Schriften aus dem gewählten Theme (sonst Standard)
    m_title.load(Theme::file("fonts/CinzelDecorative-Bold.ttf"), 56.f);
    m_text.load(Theme::file("fonts/Sniglet-ExtraBold.ttf"), 56.f);
    m_panel = makePanel();
    m_button = makeButton();
    m_plaque = makePlaque();
    m_gear = makeGear();
    m_glow = makeGlow();
    m_vignette = makeVignette();

    m_main = {
        { "Zurück ins Spiel", Action::Resume,  Page::Main,     false },
        { "Weltkarte",        Action::OpenMap, Page::Main,     false },
        { "Charakterauswahl", Action::Logout,  Page::Main,     true },
        { "Einstellungen",    Action::None,    Page::Settings, false },
        { "Tastenbelegung",   Action::None,    Page::Keys,     false },
        { "Spiel beenden",    Action::Quit,    Page::Main,     true  },
    };
    m_settings = {
        { "",       Action::ToggleDisplayMode, Page::Settings, false },
        { "Grafik", Action::None,              Page::Graphics, false },
        { "Zurück", Action::None,              Page::Main,     true  },
    };
    m_graphicsBtns = {
        { "Zurück", Action::None, Page::Settings, false },
    };
    m_keys = {
        { "Zurück", Action::None, Page::Main, false },
    };
}

void GameMenu::setCharacters(const std::vector<std::string>& names, int selected) {
    m_charNames = names;
    m_cardSel = selected;
    m_chars.clear();
    m_chars.push_back({ "OK",     Action::SelectCharacter, Page::Characters, false });
    m_chars.push_back({ "Zurück", Action::None,            Page::Main,       false });
    selectedCharacter = selected;
}

void GameMenu::shutdown() {
    m_title.release();
    m_text.release();
    for (auto* t : { &m_panel, &m_button, &m_plaque, &m_gear, &m_glow, &m_vignette })
        if (bgfx::isValid(*t)) { bgfx::destroy(*t); *t = BGFX_INVALID_HANDLE; }
}

void GameMenu::open()  { m_open = true; m_page = m_nextPage = Page::Main; m_pageFade = 1.f; m_focus = -1; m_lastMx = m_lastMy = -1.f; }
void GameMenu::close() { m_open = false; }
void GameMenu::openGraphics() { open(); m_page = m_nextPage = Page::Graphics; }
void GameMenu::openCharacters() { open(); m_page = m_nextPage = Page::Characters; m_cardSel = selectedCharacter; }

std::vector<GameMenu::Button>& GameMenu::buttons() {
    switch (m_page) {
    case Page::Settings:   return m_settings;
    case Page::Keys:       return m_keys;
    case Page::Characters: return m_chars;
    case Page::Graphics:   return m_graphicsBtns;
    default:               return m_main;
    }
}

namespace {
const char* kKeys[][2] = {
    { "W / S",            "vor / zurück" },
    { "A / D",            "drehen" },
    { "Q / E",            "seitwärts" },
    { "beide Maustasten", "laufen" },
    { "Daumentaste / Num", "von allein laufen" },
    { "Shift",            "rennen" },
    { "/ (Num /)",        "gehen ein/aus" },
    { "Leertaste",        "springen" },
    { "linke Maus",       "Kamera drehen" },
    { "rechte Maus",      "lenken" },
    { "Mausrad",          "Zoom" },
    { "M",                "Weltkarte" },
    { "Doppelklick",      "hinspringen" },
    { "F",                "fliegen" },
    { "ESC",              "Menü" },
};
constexpr int kKeyRows = (int)(sizeof(kKeys) / sizeof(kKeys[0]));
constexpr f32 kBtnH = 58.f, kBtnGap = 12.f, kGroupGap = 20.f, kTopPad = 78.f, kBottomPad = 42.f, kRowH = 33.f;

// Seite „Grafik“: Einzelwerte (Name, Auswahl, Zeiger auf den Wert)
struct GRow { const char* name; std::vector<const char*> opts; int GraphicsSettings::* val; };
std::vector<std::string> g_themeNames = { "Standard" };
const std::vector<GRow>& gRows() {
    static std::vector<GRow> rows;
    static size_t builtFor = 0;
    if (!rows.empty() && builtFor == g_themeNames.size()) return rows;
    std::vector<const char*> themes;
    for (const std::string& n : g_themeNames) themes.push_back(n.c_str());
    builtFor = g_themeNames.size();
    rows = {
        { "Thema",         themes,                                              &GraphicsSettings::theme },
        { "Ansicht (F3)",  { "Hinter der Figur", "Ich-Sicht" },                 &GraphicsSettings::firstPerson },
        { "Schatten",      { "Aus", "Niedrig", "Mittel", "Hoch", "Sehr hoch" }, &GraphicsSettings::shadows },
        { "Nebel",         { "Aus", "Leicht", "Mittel", "Dicht" },             &GraphicsSettings::fog },
        { "Dunst (Ferne)", { "Nah", "Mittel", "Weit", "Sehr weit", "Ganz weg" }, &GraphicsSettings::haze },
        { "Sichtweite",    { "Nah", "Mittel", "Weit", "Sehr weit" },            &GraphicsSettings::view },
        { "Wolken",        { "Aus", "An" },                                     &GraphicsSettings::clouds },
        { "Kantenglättung", { "Aus", "Weich", "Weich + 2x", "Weich + 4x" },     &GraphicsSettings::aa },
        { "Farbstimmung",  { "Aus", "An" },                                     &GraphicsSettings::look },
        { "Auflösung",     { "Auto", "50 %", "67 %", "75 %", "85 %", "100 %" }, &GraphicsSettings::scale },
        { "VSync",         { "Aus", "An" },                                     &GraphicsSettings::vsync },
    };
    return rows;
}
constexpr f32 kGRowH = 46.f, kGSliderH = 86.f;
constexpr f32 kCardW = 230.f, kCardH = 330.f, kCardGap = 26.f;   // Figurenauswahl
} // namespace

f32 GameMenu::targetHeight(Page p, f32 s) const {
    const auto& b = p == Page::Main ? m_main : p == Page::Settings ? m_settings : p == Page::Keys ? m_keys
                  : p == Page::Graphics ? m_graphicsBtns : m_chars;
    f32 h = kTopPad + kBottomPad;
    if (p == Page::Keys) h += kKeyRows * kRowH + 18.f;
    if (p == Page::Graphics) h += kGSliderH + (f32)gRows().size() * kGRowH + 18.f;
    if (p == Page::Characters) h += kCardH + 64.f;
    for (size_t i = 0; i < b.size(); ++i) h += kBtnH + (i ? kBtnGap : 0.f) + (b[i].gapBefore ? kGroupGap : 0.f);
    return h * s;
}

void GameMenu::layout(u32 sw, u32 sh, f32& px, f32& py, f32& pw, f32& ph, f32& s) const {
    s = (f32)sh / 1080.f;
    const f32 cardsW = (f32)m_charNames.size() * kCardW + (f32)std::max<int>((int)m_charNames.size() - 1, 0) * kCardGap + 100.f;
    pw = (m_page == Page::Keys ? 540.f : m_page == Page::Graphics ? 640.f
          : m_page == Page::Characters ? std::max(400.f, cardsW) : 400.f) * s;
    ph = m_panelH > 0.f ? m_panelH : targetHeight(m_page, s);
    px = ((f32)sw - pw) * 0.5f;
    py = ((f32)sh - ph) * 0.5f + (1.f - m_anim) * 24.f * s;   // gleitet beim Öffnen leicht nach oben
}

glm::vec4 GameMenu::buttonRect(size_t i, f32 px, f32 py, f32 pw, f32 s) const {
    auto& self = const_cast<GameMenu&>(*this);
    const auto& b = self.buttons();
    f32 y = py + kTopPad * s + (m_page == Page::Keys ? (kKeyRows * kRowH + 18.f) * s : 0.f)
          + (m_page == Page::Graphics ? (kGSliderH + (f32)gRows().size() * kGRowH + 18.f) * s : 0.f)
          + (m_page == Page::Characters ? (kCardH + 64.f) * s : 0.f);
    for (size_t k = 0; k <= i; ++k) {
        if (b[k].gapBefore) y += kGroupGap * s;
        if (k < i) y += (kBtnH + kBtnGap) * s;
    }
    const f32 bw = 320.f * s;
    return { px + (pw - bw) * 0.5f, y, bw, kBtnH * s };
}

GameMenu::Action GameMenu::handleInput(Window& win, u32 sw, u32 sh) {
    if (!m_open || m_page != m_nextPage) return Action::None;
    f32 px, py, pw, ph, s;
    layout(sw, sh, px, py, pw, ph, s);
    f32 mx, my;
    win.mousePosPixels(mx, my);
    auto& b = buttons();
    int over = -1;
    for (size_t i = 0; i < b.size(); ++i) {
        const glm::vec4 r = buttonRect(i, px, py, pw, s);
        if (mx >= r.x && mx <= r.x + r.z && my >= r.y && my <= r.y + r.w) over = (int)i;
    }
    // Maus wählt nur, wenn sie bewegt wird (sonst stört sie die Tastatur)
    const bool moved = m_lastMx >= 0.f && (mx != m_lastMx || my != m_lastMy);   // erstes Bild nach dem Öffnen zählt nicht
    m_lastMx = mx; m_lastMy = my;
    if (m_page == Page::Characters) {
        // Figur anklicken = markieren, Doppelklick = übernehmen und zurück ins Spiel
        for (size_t i = 0; i < m_charNames.size(); ++i) {
            const glm::vec4 r = cardRect(i, px, py, pw, s);
            if (mx >= r.x && mx <= r.x + r.z && my >= r.y && my <= r.y + r.w) {
                if (win.leftClicked()) m_cardSel = (int)i;
                if (win.doubleClicked()) { m_cardSel = (int)i; selectedCharacter = m_cardSel; return Action::SelectCharacter; }
            }
        }
        const int nc = (int)m_charNames.size();
        if (nc > 0 && (win.keyPressed(SDL_SCANCODE_RIGHT) || win.keyPressed(SDL_SCANCODE_D))) m_cardSel = (m_cardSel + 1) % nc;
        if (nc > 0 && (win.keyPressed(SDL_SCANCODE_LEFT)  || win.keyPressed(SDL_SCANCODE_A))) m_cardSel = (m_cardSel - 1 + nc) % nc;
    }
    if (m_page == Page::Graphics && graphics) {
        const Action ga = graphicsInput(win, mx, my, px, py, pw, s, moved);
        if (ga != Action::None) return ga;
        if (m_gFocus < graphicsRows()) {   // Zeile gewählt: Knöpfe nur per Maus
            if (win.leftClicked() && over >= 0 && b[(size_t)over].target != m_page) { m_nextPage = b[(size_t)over].target; m_focus = -1; }
            return Action::None;
        }
        m_focus = 0;
    }
    if (over >= 0 && moved) m_focus = over;
    const int n = (int)b.size();
    if (win.keyPressed(SDL_SCANCODE_DOWN) || win.keyPressed(SDL_SCANCODE_S)) m_focus = (m_focus + 1 + n) % n;
    if (win.keyPressed(SDL_SCANCODE_UP)   || win.keyPressed(SDL_SCANCODE_W)) m_focus = (m_focus - 1 + n) % n;
    if (m_focus >= n) m_focus = n - 1;

    int chosen = -1;
    if (win.leftClicked() && over >= 0) chosen = over;
    if ((win.keyPressed(SDL_SCANCODE_RETURN) || win.keyPressed(SDL_SCANCODE_KP_ENTER) || win.keyPressed(SDL_SCANCODE_SPACE))
        && m_focus >= 0) chosen = m_focus;
    if (chosen < 0) return Action::None;

    const Button& c = b[(size_t)chosen];
    if (c.target != m_page) {
        if (c.target == Page::Characters) m_cardSel = selectedCharacter;
        m_nextPage = c.target; m_focus = -1; return Action::None;
    }
    if (c.action == Action::SelectCharacter) selectedCharacter = m_cardSel;
    return c.action;
}

void GameMenu::update(f32 dt) {
    m_time += dt;
    const f32 target = m_open ? 1.f : 0.f;
    m_anim += (target - m_anim) * (1.f - std::exp(-dt * 14.f));
    if (std::abs(target - m_anim) < 0.001f) m_anim = target;

    // Seitenwechsel: ausblenden, wechseln, einblenden
    if (m_page != m_nextPage) {
        m_pageFade = std::max(m_pageFade - dt / 0.12f, 0.f);
        if (m_pageFade <= 0.f) { m_page = m_nextPage; }
    } else m_pageFade = std::min(m_pageFade + dt / 0.15f, 1.f);

    const f32 s = 1.f;   // Höhe in 1080p-Einheiten nachführen, Umrechnung beim Zeichnen
    (void)s;
    for (int i = 0; i < 16; ++i) {
        const bool hot = m_page == Page::Graphics && i == m_gFocus;
        m_gHover[i] += ((hot ? 1.f : 0.f) - m_gHover[i]) * (1.f - std::exp(-dt * 16.f));
    }
    for (auto* list : { &m_main, &m_settings, &m_keys, &m_chars, &m_graphicsBtns })
        for (size_t i = 0; i < list->size(); ++i) {
            Button& b = (*list)[i];
            const bool hot = list == &buttons() && (int)i == m_focus;
            b.hover += ((hot ? 1.f : 0.f) - b.hover) * (1.f - std::exp(-dt * 16.f));
        }
}

void GameMenu::draw(UiRenderer& ui, u32 sw, u32 sh) {
    if (!visible()) return;
    const f32 s = (f32)sh / 1080.f;
    // Panelhöhe weich anpassen (pro Bild, mit fester Rate)
    const f32 want = targetHeight(m_page, s);
    m_panelH = m_panelH <= 0.f ? want : m_panelH + (want - m_panelH) * 0.25f;

    f32 px, py, pw, ph, sc;
    layout(sw, sh, px, py, pw, ph, sc);
    const f32 a = m_anim;

    // Welt dahinter abdunkeln (Vignette)
    ui.rect(0, 0, (f32)sw, (f32)sh, { 1, 1, 1, a }, m_vignette);

    // Zahnräder hinter dem Titel, drehen sich gemächlich gegeneinander
    const f32 gy = py + 4.f * s;
    ui.image({ px + pw * 0.5f - 170.f * s, gy }, glm::vec2(124.f * s), m_time * 0.35f, m_gear, { 1, 1, 1, a });
    ui.image({ px + pw * 0.5f + 170.f * s, gy }, glm::vec2(96.f * s), -m_time * 0.35f * 124.f / 96.f + 0.13f, m_gear, { 1, 1, 1, a });

    // Panel
    ui.rect(px + 8 * s, py + 12 * s, pw, ph, { 0, 0, 0, 0.28f * a }, m_glow);   // weicher Schatten
    ui.nineSlice(px, py, pw, ph, m_panel, { 256, 256 }, 72.f, 72.f * s, { 1, 1, 1, a });
    // kleine Kupferzahnräder in den Ecken, drehen sich (abwechselnd links/rechts herum)
    for (int q = 0; q < 4; ++q) {
        const f32 cx = (q & 1) ? px + pw - 30.f * s : px + 30.f * s, cy = (q & 2) ? py + ph - 30.f * s : py + 30.f * s;
        ui.image({ cx, cy }, glm::vec2(44.f * s), (q == 0 || q == 3 ? 1.f : -1.f) * m_time * 0.6f, m_gear, { 1, 1, 1, a });
    }

    // Titelschild
    const f32 tw = 290.f * s, th = 74.f * s;
    ui.nineSlice(px + (pw - tw) * 0.5f, py - th * 0.42f, tw, th, m_plaque, { 320, 96 }, 44.f, 40.f * s, { 1, 1, 1, a });
    TextStyle title;
    title.color = { 1.f, 0.93f, 0.80f, a };
    title.outline = { 0.18f, 0.08f, 0.03f, 0.95f };
    title.outlineWidth = 0.16f;
    const char* titles[] = { "Spielmenü", "Einstellungen", "Tasten", "Figur", "Grafik" };
    m_title.drawCentered(ui, px + pw * 0.5f, py - th * 0.42f + th * 0.5f, 34.f * s, titles[(int)m_page], title);

    const f32 ca = a * m_pageFade;   // Inhalt blendet beim Seitenwechsel
    TextStyle label;
    label.color = { 1.f, 0.93f, 0.82f, ca };
    label.outline = { 0.20f, 0.06f, 0.03f, 0.95f };
    label.outlineWidth = 0.16f;
    label.shadowOffset = { 0.f, 2.5f * s };
    label.shadow = { 0.f, 0.f, 0.f, 0.35f };

    if (m_page == Page::Graphics && graphics) drawGraphics(ui, px, py, pw, s, ca);
    if (m_page == Page::Characters) {
        // Karten: dunkler Rahmen, gewählte Figur golden; die Figuren selbst
        // zeichnet das Spiel in diese Flächen (stehend, lebendig)
        for (size_t i = 0; i < m_charNames.size(); ++i) {
            const glm::vec4 r = cardRect(i, px, py, pw, s);
            const bool sel = (int)i == m_cardSel;
            if (sel) ui.nineSlice(r.x - 12 * s, r.y - 12 * s, r.z + 24 * s, r.w + 24 * s, m_glow, { 128, 64 }, 30.f, 30.f * s,
                                  { 1.f, 0.55f, 0.30f, 0.85f * ca });
            if (sel) ui.rect(r.x - 4 * s, r.y - 4 * s, r.z + 8 * s, r.w + 8 * s, { 1.f, 0.60f, 0.35f, ca });   // kupferner Rahmen
            ui.rect(r.x, r.y, r.z, r.w, { 0.10f, 0.07f, 0.05f, 0.75f * ca });
            ui.rect(r.x + 4 * s, r.y + 4 * s, r.z - 8 * s, r.w - 8 * s, { 0.34f, 0.47f, 0.52f, 0.55f * ca });   // Himmel-Hintergrund
            ui.rect(r.x + 4 * s, r.y + r.w * 0.72f, r.z - 8 * s, r.w * 0.28f - 4 * s, { 0.30f, 0.42f, 0.20f, 0.55f * ca });   // Wiese
            TextStyle nm = label;
            nm.color = sel ? glm::vec4(1.f, 0.70f, 0.45f, ca) : glm::vec4(0.94f, 0.98f, 1.f, ca);
            m_text.drawCentered(ui, r.x + r.z * 0.5f, r.y + r.w + 26.f * s, 24.f * s, m_charNames[i], nm);
        }
    }

    if (m_page == Page::Keys) {
        TextStyle k = label;
        k.color = { 1.f, 0.70f, 0.45f, ca };
        k.outline = { 0.03f, 0.06f, 0.10f, 0.9f };
        k.shadowOffset = { 0, 0 };
        TextStyle d = k;
        d.color = { 0.92f, 0.95f, 1.f, ca };
        f32 y = py + kTopPad * s - 6.f * s;
        for (int i = 0; i < kKeyRows; ++i, y += kRowH * s) {
            const f32 kw = m_text.measure(kKeys[i][0], 23.f * s);
            m_text.draw(ui, px + pw * 0.5f - 14.f * s - kw, y, 23.f * s, kKeys[i][0], k);
            m_text.draw(ui, px + pw * 0.5f + 14.f * s, y, 23.f * s, kKeys[i][1], d);
        }
    }

    auto& b = buttons();
    for (size_t i = 0; i < b.size(); ++i) {
        const glm::vec4 r = buttonRect(i, px, py, pw, s);
        const f32 h = b[i].hover;
        const f32 grow = 1.f + 0.035f * h;
        const glm::vec4 g(r.x - r.z * (grow - 1.f) * 0.5f, r.y - r.w * (grow - 1.f) * 0.5f, r.z * grow, r.w * grow);
        if (h > 0.01f)   // goldener Schein beim Darüberfahren
            ui.nineSlice(g.x - 16 * s, g.y - 16 * s, g.z + 32 * s, g.w + 32 * s, m_glow, { 128, 64 }, 30.f, 30.f * s,
                         { 1.f, 0.55f, 0.30f, 0.55f * h * ca });
        const f32 lit = 1.f + 0.16f * h;
        ui.nineSlice(g.x, g.y, g.z, g.w, m_button, { 256, 96 }, 40.f, 26.f * s, { lit, lit, lit, ca });
        std::string text = b[i].label;
        if (b[i].action == Action::ToggleDisplayMode)
            text = fullscreen ? "Anzeige: Vollbild" : "Anzeige: Fenster-Vollbild";
        const bool chosenFig = false;
        if (chosenFig) {   // gewählte Figur: goldener Rahmen
            ui.nineSlice(g.x - 7 * s, g.y - 7 * s, g.z + 14 * s, g.w + 14 * s, m_glow, { 128, 64 }, 30.f, 22.f * s,
                         { 1.f, 0.55f, 0.30f, 0.9f * ca });
            text = "· " + text + " ·";
        }
        m_text.drawCentered(ui, g.x + g.z * 0.5f, g.y + g.w * 0.5f, 26.f * s * grow, text, label);
    }
}

// ── Seite „Grafik“ ───────────────────────────────────────────
int GameMenu::graphicsRows() const { return 1 + (int)gRows().size(); }

glm::vec4 GameMenu::graphicsRowRect(int i, f32 px, f32 py, f32 pw, f32 s) const {
    const f32 x = px + 46.f * s, w = pw - 92.f * s;
    if (i == 0) return { x, py + kTopPad * s, w, kGSliderH * s };
    return { x, py + (kTopPad + kGSliderH + (f32)(i - 1) * kGRowH) * s, w, kGRowH * s };
}

GameMenu::Action GameMenu::graphicsInput(Window& win, f32 mx, f32 my, f32 px, f32 py, f32 pw, f32 s, bool moved) {
    GraphicsSettings& g = *graphics;
    const int rows = graphicsRows();
    // Maus über einer Zeile → wählen
    int over = -1;
    for (int i = 0; i < rows; ++i) {
        const glm::vec4 r = graphicsRowRect(i, px, py, pw, s);
        if (mx >= r.x && mx <= r.x + r.z && my >= r.y && my <= r.y + r.w) over = i;
    }
    if (over >= 0 && moved) m_gFocus = over;
    if (win.keyPressed(SDL_SCANCODE_DOWN) || win.keyPressed(SDL_SCANCODE_S)) m_gFocus = std::min(m_gFocus + 1, rows);
    if (win.keyPressed(SDL_SCANCODE_UP)   || win.keyPressed(SDL_SCANCODE_W)) m_gFocus = std::max(m_gFocus - 1, 0);
    if (m_gFocus >= rows) return Action::None;   // „Zurück“-Knopf: normale Behandlung

    int step = 0;
    if (win.keyPressed(SDL_SCANCODE_RIGHT) || win.keyPressed(SDL_SCANCODE_D)) step = 1;
    if (win.keyPressed(SDL_SCANCODE_LEFT)  || win.keyPressed(SDL_SCANCODE_A)) step = -1;

    // Qualitätsregler: klicken oder ziehen
    const glm::vec4 sr = graphicsRowRect(0, px, py, pw, s);
    const f32 tx0 = sr.x + 30.f * s, tx1 = sr.x + sr.z - 30.f * s, ty = sr.y + sr.w * 0.62f;
    if (win.leftClicked() && over == 0) m_dragSlider = true;
    if (!win.mouseButtonDown(1)) m_dragSlider = false;
    if (m_dragSlider) {
        (void)ty;
        const int p = std::clamp((int)std::lround((mx - tx0) / (tx1 - tx0) * 9.f) + 1, 1, 10);
        if (p != g.preset) { g.applyPreset(p); m_gFocus = 0; return Action::GraphicsChanged; }
        return Action::None;
    }
    if (m_gFocus == 0) {
        if (step) {
            const int cur = g.preset > 0 ? g.preset : 7;
            g.applyPreset(std::clamp(cur + step, 1, 10));
            return Action::GraphicsChanged;
        }
        return Action::None;
    }
    // Einzelwert: Pfeile links/rechts im Wertefeld anklicken
    const GRow& row = gRows()[(size_t)(m_gFocus - 1)];
    if (win.leftClicked() && over == m_gFocus) {
        const glm::vec4 r = graphicsRowRect(m_gFocus, px, py, pw, s);
        const f32 mid = r.x + r.z * 0.70f;
        step = mx < mid ? -1 : 1;
    }
    if (step) {
        int& v = g.*(row.val);
        const int n = (int)row.opts.size();
        const int nv = std::clamp(v + step, 0, n - 1);
        if (nv != v) { v = nv; if (row.val != &GraphicsSettings::theme && row.val != &GraphicsSettings::firstPerson) g.preset = 0; return Action::GraphicsChanged; }
    }
    return Action::None;
}

void GameMenu::drawGraphics(UiRenderer& ui, f32 px, f32 py, f32 pw, f32 s, f32 ca) {
    const GraphicsSettings& g = *graphics;
    TextStyle lab;
    lab.color = { 0.92f, 0.96f, 1.f, ca };
    lab.outline = { 0.03f, 0.06f, 0.10f, 0.9f };
    lab.outlineWidth = 0.14f;
    TextStyle val = lab;
    val.color = { 1.f, 0.70f, 0.45f, ca };

    // Qualitätsregler (10 Stufen)
    {
        const glm::vec4 r = graphicsRowRect(0, px, py, pw, s);
        const f32 h = m_gHover[0];
        if (h > 0.01f)
            ui.nineSlice(r.x - 10 * s, r.y - 4 * s, r.z + 20 * s, r.w + 8 * s, m_glow, { 128, 64 }, 30.f, 26.f * s,
                         { 1.f, 0.55f, 0.30f, 0.35f * h * ca });
        m_text.draw(ui, r.x + 6 * s, r.y + 6 * s, 25.f * s, "Grafikqualität", lab);
        const std::string q = g.preset > 0 ? "Stufe " + std::to_string(g.preset) : std::string("Eigene");
        m_text.draw(ui, r.x + r.z - 6 * s - m_text.measure(q, 25.f * s), r.y + 6 * s, 25.f * s, q, val);
        const f32 tx0 = r.x + 30.f * s, tx1 = r.x + r.z - 30.f * s, ty = r.y + r.w * 0.62f;
        // Schiene aus Messing, Kerben je Stufe
        ui.rect(tx0, ty - 4 * s, tx1 - tx0, 8 * s, { 0.05f, 0.08f, 0.12f, 0.9f * ca });
        ui.rect(tx0, ty - 2 * s, tx1 - tx0, 3 * s, { 0.86f, 0.30f, 0.20f, 0.9f * ca });
        for (int k = 0; k < 10; ++k) {
            const f32 x = tx0 + (tx1 - tx0) * (f32)k / 9.f;
            ui.rect(x - 1.5f * s, ty - 10 * s, 3 * s, 20 * s, { 0.62f, 0.70f, 0.78f, 0.8f * ca });
        }
        if (g.preset > 0) {
            const f32 x = tx0 + (tx1 - tx0) * (f32)(g.preset - 1) / 9.f;
            ui.image({ x, ty }, glm::vec2(34.f * s), m_time * 0.6f, m_gear, { 1, 1, 1, ca });   // Zahnrad als Knopf
        }
    }
    // Einzelwerte
    for (size_t i = 0; i < gRows().size(); ++i) {
        const GRow& row = gRows()[i];
        const glm::vec4 r = graphicsRowRect((int)i + 1, px, py, pw, s);
        const f32 h = m_gHover[i + 1];
        if (h > 0.01f)
            ui.nineSlice(r.x - 10 * s, r.y, r.z + 20 * s, r.w, m_glow, { 128, 64 }, 30.f, 22.f * s,
                         { 1.f, 0.55f, 0.30f, 0.35f * h * ca });
        const f32 cy = r.y + r.w * 0.5f - 12.f * s;
        m_text.draw(ui, r.x + 6 * s, cy, 23.f * s, row.name, lab);
        const int v = std::clamp(g.*(row.val), 0, (int)row.opts.size() - 1);
        const std::string t = std::string("<   ") + row.opts[(size_t)v] + "   >";
        const f32 vx = r.x + r.z * 0.70f;
        m_text.drawCentered(ui, vx, r.y + r.w * 0.5f, 23.f * s, t, val);
    }
}

// ── Figurenauswahl ───────────────────────────────────────────
glm::vec4 GameMenu::cardRect(size_t i, f32 px, f32 py, f32 pw, f32 s) const {
    const f32 n = (f32)m_charNames.size();
    const f32 total = (n * kCardW + std::max(n - 1.f, 0.f) * kCardGap) * s;
    const f32 x0 = px + (pw - total) * 0.5f;
    return { x0 + (f32)i * (kCardW + kCardGap) * s, py + kTopPad * s, kCardW * s, kCardH * s };
}

std::vector<glm::vec4> GameMenu::characterCards(u32 sw, u32 sh, f32& alpha) const {
    std::vector<glm::vec4> out;
    alpha = m_anim * m_pageFade;
    if (m_page != Page::Characters || alpha < 0.02f) return out;
    f32 px, py, pw, ph, s;
    layout(sw, sh, px, py, pw, ph, s);
    for (size_t i = 0; i < m_charNames.size(); ++i) {
        const glm::vec4 r = cardRect(i, px, py, pw, s);
        out.push_back({ r.x + 4 * s, r.y + 4 * s, r.z - 8 * s, r.w - 8 * s });
    }
    return out;
}

void GameMenu::setThemes(const std::vector<std::string>& names) { g_themeNames = names.empty() ? std::vector<std::string>{ "Standard" } : names; }

} // namespace wg
