#include "FrontEnd.h"
#include "GameMenu.h"
#include "UiRenderer.h"
#include "core/Window.h"
#include "game/Characters.h"

#include <SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace wg {

namespace {
// Knopf-Kennungen
enum : int { BLogin = 1, BQuit, BBack, BEnter, BCreate, BDelete, BLeft, BRight, BYes, BNo,
             BGnom, BGnomin, BZwerg, BZwergin, BMake, BCancel, BHairL, BHairR, BBeardL, BBeardR, BRandom, BFinish, BLookBack,
             BSlot0 = 100, BHairSw0 = 200, BBeardSw0 = 220, BToneSw0 = 240 };

const glm::vec4 kTextLight(0.94f, 0.98f, 1.f, 1.f);
const glm::vec4 kTeal(0.48f, 0.70f, 1.f, 1.f);   // Akzent: leuchtendes Himmelblau
const glm::vec4 kMuted(0.66f, 0.76f, 0.86f, 1.f);

bool inside(const glm::vec4& r, f32 x, f32 y) { return x >= r.x && x <= r.x + r.z && y >= r.y && y <= r.y + r.w; }

void popUtf8(std::string& s) {
    while (!s.empty()) {
        const unsigned char c = (unsigned char)s.back();
        s.pop_back();
        if ((c & 0xC0) != 0x80) break;
    }
}
size_t utf8Len(const std::string& s) {
    size_t n = 0;
    for (unsigned char c : s) if ((c & 0xC0) != 0x80) ++n;
    return n;
}
} // namespace

void FrontEnd::init(GameMenu* menu, Characters* chars) {
    m_menu = menu;
    m_chars = chars;
}

void FrontEnd::backToSelect() {
    screen = Screen::Select;
    m_screenFade = 0.f;
    m_confirmDelete = false;
    turn = 0.f;
}

Look FrontEnd::previewLook() const {
    if (screen == Screen::Create || screen == Screen::Appearance) return m_newLook;
    if (screen == Screen::Select && m_chars && !m_chars->list.empty())
        return m_chars->list[(size_t)std::clamp(m_chars->selected, 0, (int)m_chars->list.size() - 1)].look();
    Look none;
    none.skin = -1;
    return none;
}

glm::vec4 FrontEnd::raceRect(int r, u32 sw, u32 sh) const {
    (void)sw;
    const f32 s = (f32)sh / 1080.f;
    const f32 px = 80.f * s, py = (f32)sh * 0.24f, pw = 480.f * s;
    const f32 w = (pw - 108.f * s) * 0.5f;
    return { px + 44.f * s + (f32)(r % 2) * (w + 20.f * s), py + 110.f * s + (f32)(r / 2) * 70.f * s, w, 58.f * s };
}

FrontEnd::LookLayout FrontEnd::lookLayout(u32 sw, u32 sh) const {
    const f32 s = (f32)sh / 1080.f;
    const f32 H = (f32)sh;
    (void)sw;
    LookLayout L{};
    const bool gnom = m_newLook.hasBeard();
    const f32 pw = 520.f * s, px = 80.f * s;
    const f32 ph = (gnom ? 660.f : 560.f) * s;
    const f32 py = std::max(70.f * s, H * 0.5f - ph * 0.5f - 30.f * s);
    L.panel = { px, py, pw, ph };
    const f32 x0 = px + 44.f * s, iw = pw - 88.f * s;
    auto selector = [&](f32 y, glm::vec4& l, glm::vec4& r, glm::vec4& name) {
        l = { x0, y, 58.f * s, 54.f * s };
        r = { x0 + iw - 58.f * s, y, 58.f * s, 54.f * s };
        name = { x0 + 66.f * s, y, iw - 132.f * s, 54.f * s };
    };
    auto swatches = [&](f32 y, glm::vec4* out, int n = looks::kCount) {
        const f32 gap = 8.f * s, sz = (iw - gap * (looks::kCount - 1)) / looks::kCount;   // gleiche Feldgröße für alle Reihen
        for (int i = 0; i < n; ++i) out[i] = { x0 + (f32)i * (sz + gap), y, sz, sz };
    };
    f32 y = py + 62.f * s;
    L.toneLabelY = y;            swatches(y + 34.f * s, L.toneSw, looks::kTones);
    y += 100.f * s;
    L.hairLabelY = y;            selector(y + 34.f * s, L.hairL, L.hairR, L.hairName);
    y += 108.f * s;
    L.hairColLabelY = y;         swatches(y + 34.f * s, L.hairSw);
    y += 100.f * s;
    if (gnom) {
        L.beardLabelY = y;       selector(y + 34.f * s, L.beardL, L.beardR, L.beardName);
        y += 108.f * s;
    }
    L.random = { x0, y + 14.f * s, iw * 0.42f, 58.f * s };
    L.finish = { x0 + iw * 0.46f, y + 12.f * s, iw * 0.54f, 62.f * s };
    return L;
}

void FrontEnd::turnInput(Window& win, u32 sw, u32 sh) {
    const f32 s = (f32)sh / 1080.f;
    const f32 W = (f32)sw, H = (f32)sh;
    const glm::vec4 rL(W * 0.5f - 64.f * s, H - 66.f * s, 56.f * s, 46.f * s), rR(W * 0.5f + 8.f * s, H - 66.f * s, 56.f * s, 46.f * s);
    const bool holdL = win.mouseButtonDown(SDL_BUTTON_LEFT) && inside(rL, m_mx, m_my);
    const bool holdR = win.mouseButtonDown(SDL_BUTTON_LEFT) && inside(rR, m_mx, m_my);
    if (inside(rL, m_mx, m_my)) m_hot = BLeft;
    if (inside(rR, m_mx, m_my)) m_hot = BRight;
    m_turnVel = holdL ? -2.2f : holdR ? 2.2f : 0.f;
    // Figur mit gedrückter linker Maustaste nach links/rechts drehen (Ziehen beginnt auf der Figur)
    const bool down = win.mouseButtonDown(SDL_BUTTON_LEFT);
    const bool onFigure = m_mx > W * 0.34f && m_mx < W * 0.66f && m_my > H * 0.12f && m_my < H - 170.f * s;
    if (down && !m_dragTurn && m_click && onFigure) { m_dragTurn = true; m_dragX = m_mx; }
    if (!down) m_dragTurn = false;
    if (m_dragTurn) { turn += (m_mx - m_dragX) * 0.012f; m_dragX = m_mx; }
}

bool FrontEnd::button(int id, const glm::vec4& r, bool enabled) {
    const bool over = enabled && inside(r, m_mx, m_my);
    if (over) m_hot = id;
    return over && m_click;
}

glm::vec4 FrontEnd::slotRect(int i, u32 sw, u32 sh) const {
    const f32 s = (f32)sh / 1080.f;
    const f32 pw = 440.f * s, px = (f32)sw - pw - 28.f * s, py = 70.f * s;
    return { px + 30.f * s, py + 64.f * s + (f32)i * 98.f * s, pw - 60.f * s, 88.f * s };
}

FrontEnd::Action FrontEnd::handleInput(Window& win, u32 sw, u32 sh, bool worldReady) {
    if (!active()) return Action::None;
    win.mousePosPixels(m_mx, m_my);
    m_click = win.leftClicked();
    m_dbl = win.doubleClicked();
    m_hot = -1;
    const f32 s = (f32)sh / 1080.f;
    const f32 W = (f32)sw, H = (f32)sh;
    const bool enter = win.keyPressed(SDL_SCANCODE_RETURN) || win.keyPressed(SDL_SCANCODE_KP_ENTER);
    const bool esc = win.keyPressed(SDL_SCANCODE_ESCAPE);
    Characters& ch = *m_chars;

    // gemeinsame Knöpfe unten links/rechts
    const glm::vec4 rBack(28.f * s, H - 84.f * s, 230.f * s, 58.f * s);
    const glm::vec4 rQuit(W - 258.f * s, H - 84.f * s, 230.f * s, 58.f * s);

    switch (screen) {
    case Screen::Login: {
        const glm::vec4 rLogin(W * 0.5f - 160.f * s, H * 0.5f + 104.f * s, 320.f * s, 66.f * s);
        if (button(BLogin, rLogin) || enter) { screen = ch.list.empty() ? Screen::Create : Screen::Select; m_screenFade = 0.f; m_name.clear(); m_error.clear(); }
        if (button(BQuit, rQuit)) return Action::Quit;
        break;
    }
    case Screen::Select: {
        if (m_confirmDelete) {
            const glm::vec4 rYes(W * 0.5f - 200.f * s, H * 0.5f + 20.f * s, 180.f * s, 58.f * s);
            const glm::vec4 rNo(W * 0.5f + 20.f * s, H * 0.5f + 20.f * s, 180.f * s, 58.f * s);
            if (button(BYes, rYes)) { ch.remove(ch.selected); m_confirmDelete = false; }
            if (button(BNo, rNo) || esc) m_confirmDelete = false;
            break;
        }
        const int n = (int)ch.list.size();
        for (int i = 0; i < n; ++i)
            if (button(BSlot0 + i, slotRect(i, sw, sh))) {
                if (ch.selected == i && m_dbl && worldReady) return Action::EnterWorld;
                if (ch.selected != i) { ch.selected = i; turn = 0.f; ch.save(); }
            }
        if (n > 0 && (win.keyPressed(SDL_SCANCODE_DOWN))) { ch.selected = (ch.selected + 1) % n; turn = 0.f; }
        if (n > 0 && (win.keyPressed(SDL_SCANCODE_UP)))   { ch.selected = (ch.selected + n - 1) % n; turn = 0.f; }
        const glm::vec4 slotLast = slotRect(Characters::kMax, sw, sh);
        const glm::vec4 rCreate(slotLast.x, slotLast.y + 6.f * s, slotLast.z - 76.f * s, 58.f * s);
        const glm::vec4 rDelete(slotLast.x + slotLast.z - 64.f * s, slotLast.y + 6.f * s, 64.f * s, 58.f * s);
        if (button(BCreate, rCreate, !ch.full())) { screen = Screen::Create; m_screenFade = 0.f; m_name.clear(); m_error.clear(); }
        if (button(BDelete, rDelete, n > 0)) m_confirmDelete = true;
        const glm::vec4 rEnter(W * 0.5f - 180.f * s, H - 150.f * s, 360.f * s, 70.f * s);
        if ((button(BEnter, rEnter, n > 0 && worldReady) || (enter && n > 0 && worldReady))) return Action::EnterWorld;
        turnInput(win, sw, sh);   // drehen: Knöpfe gedrückt halten oder mit der Maus in der Bildmitte ziehen
        if (button(BBack, rBack) || esc) { screen = Screen::Login; m_screenFade = 0.f; }
        break;
    }
    case Screen::Create: {
        // Name tippen
        for (char c : win.typedText()) {
            if ((unsigned char)c < 32 || c == '|') continue;
            if (utf8Len(m_name) >= 16 && (c & 0xC0) != 0x80) continue;
            m_name.push_back(c);
            m_error.clear();
        }
        if (win.keyPressed(SDL_SCANCODE_BACKSPACE)) { popUtf8(m_name); m_error.clear(); }
        const f32 px = 80.f * s, py = H * 0.24f, pw = 480.f * s;
        for (int r = 0; r < looks::kRaces; ++r)
            if (button(BGnom + r, raceRect(r, sw, sh)) && m_newLook.skin != r) m_newLook = Look::defaults(r);
        const glm::vec4 rMake(px + 44.f * s, py + 400.f * s, pw - 88.f * s, 62.f * s);
        if (button(BMake, rMake) || enter) {
            std::string nm = m_name;
            while (!nm.empty() && nm.back() == ' ') nm.pop_back();
            while (!nm.empty() && nm.front() == ' ') nm.erase(nm.begin());
            if (ch.full()) m_error = "Alle sieben Plätze sind belegt";
            else if (!ch.nameOk(nm)) m_error = utf8Len(nm) < 2 || utf8Len(nm) > 16 ? "Name: 2 bis 16 Zeichen" : "Diesen Namen gibt es schon";
            else { m_name = nm; screen = Screen::Appearance; m_screenFade = 0.f; turn = 0.f; }   // weiter: Aussehen
        }
        turnInput(win, sw, sh);
        if (button(BCancel, rBack) || esc) { screen = ch.list.empty() ? Screen::Login : Screen::Select; m_screenFade = 0.f; }
        break;
    }
    case Screen::Appearance: {
        const LookLayout L = lookLayout(sw, sh);
        Look& lk = m_newLook;
        const int K = looks::kCount;
        const int KH = looks::hairCount(lk.skin);
        if (button(BHairL, L.hairL)) lk.hair = (lk.hair + KH - 1) % KH;
        if (button(BHairR, L.hairR) || button(BHairL + 1000, L.hairName)) lk.hair = (lk.hair + 1) % KH;
        for (int i = 0; i < K; ++i) if (button(BHairSw0 + i, L.hairSw[i])) lk.hairCol = i;
        for (int i = 0; i < looks::kTones; ++i) if (button(BToneSw0 + i, L.toneSw[i])) lk.tone = i;
        if (lk.hasBeard()) {
            if (button(BBeardL, L.beardL)) lk.beard = (lk.beard + K - 1) % K;
            if (button(BBeardR, L.beardR) || button(BBeardL + 1000, L.beardName)) lk.beard = (lk.beard + 1) % K;
        }
        if (button(BRandom, L.random)) {
            lk.hair = std::rand() % KH; lk.hairCol = std::rand() % K;
            lk.beard = std::rand() % K;
            lk.tone = std::rand() % looks::kTones;
        }
        lk.beardCol = lk.hairCol;   // eine Farbe für Haar und Bart
        if (button(BFinish, L.finish) || enter) {
            if (ch.full()) m_error = "Alle sieben Plätze sind belegt";
            else if (!ch.nameOk(m_name)) m_error = "Diesen Namen gibt es schon";
            else { ch.add(m_name, lk); screen = Screen::Select; m_screenFade = 0.f; turn = 0.f; break; }
            screen = Screen::Create; m_screenFade = 0.f;   // Fehler beim Namen: zurück zum Namen
            break;
        }
        turnInput(win, sw, sh);
        if (button(BLookBack, rBack) || esc) { screen = Screen::Create; m_screenFade = 0.f; }
        break;
    }
    default: break;
    }
    return Action::None;
}

void FrontEnd::update(f32 dt) {
    m_time += dt;
    m_fade += ((active() ? 1.f : 0.f) - m_fade) * (1.f - std::exp(-dt * 6.f));
    m_screenFade = std::min(1.f, m_screenFade + dt * 3.5f);
    turn += m_turnVel * dt;
    for (auto& [id, h] : m_hover) h += ((id == m_hot ? 1.f : 0.f) - h) * (1.f - std::exp(-dt * 14.f));
    {   // Kulisse folgt dem Volk der gezeigten Figur
        const Look pl = previewLook();
        const f32 want = pl.skin >= 2 ? 1.f : pl.skin >= 0 ? 0.f : m_bdMix;
        m_bdMix += (want - m_bdMix) * (1.f - std::exp(-dt * 5.f));
    }
    if (m_hot >= 0 && !m_hover.count(m_hot)) m_hover[m_hot] = 0.f;
}

void FrontEnd::drawButton(UiRenderer& ui, int id, const glm::vec4& r, const std::string& label, f32 px, bool enabled, bool primary) {
    const f32 a = m_fade * m_screenFade;
    const f32 h = m_hover.count(id) ? m_hover[id] : 0.f;
    const f32 s = r.w / 58.f;
    const f32 grow = 1.f + 0.035f * h;
    const glm::vec4 g(r.x - r.z * (grow - 1.f) * 0.5f, r.y - r.w * (grow - 1.f) * 0.5f, r.z * grow, r.w * grow);
    if (h > 0.01f || primary)
        ui.nineSlice(g.x - 16 * s, g.y - 16 * s, g.z + 32 * s, g.w + 32 * s, m_menu->glowTex(), { 128, 64 }, 30.f, 30.f * s,
                     { 0.95f, 0.22f, 0.26f, (0.25f * (primary ? 1.f : 0.f) + 0.5f * h) * a });
    const f32 lit = enabled ? 1.f + 0.16f * h : 0.45f;
    ui.nineSlice(g.x, g.y, g.z, g.w, m_menu->buttonTex(), { 256, 96 }, 40.f, 26.f * s, { lit, lit, lit, a });
    TextStyle t;
    t.color = enabled ? glm::vec4(0.94f, 0.98f, 1.f, a) : glm::vec4(0.60f, 0.66f, 0.72f, a);
    t.outline = { 0.18f, 0.02f, 0.05f, 0.95f * a };
    t.outlineWidth = 0.16f;
    t.shadowOffset = { 0.f, 2.f * s };
    m_menu->textFont().drawCentered(ui, g.x + g.z * 0.5f, g.y + g.w * 0.5f, px * grow, label, t);
}

void FrontEnd::draw(UiRenderer& ui, u32 sw, u32 sh, bool worldReady, f32 loadProgress) {
    if (m_fade < 0.002f) return;
    const f32 s = (f32)sh / 1080.f;
    const f32 W = (f32)sw, H = (f32)sh;
    const f32 a = m_fade, ca = a * m_screenFade;
    Font& tf = m_menu->titleFont();
    Font& xf = m_menu->textFont();
    Characters& ch = *m_chars;

    TextStyle label;
    label.color = kTextLight; label.color.a = ca;
    label.outline = { 0.03f, 0.08f, 0.12f, 0.95f * ca };
    label.outlineWidth = 0.16f;
    label.shadowOffset = { 0.f, 2.f * s };
    label.shadow = { 0.f, 0.f, 0.f, 0.4f * ca };
    TextStyle small = label;
    small.color = kMuted; small.color.a = ca;
    small.outlineWidth = 0.12f;

    // Auswahl und Erstellung: eigene, gut beleuchtete Kulisse je Volk (Werkstatt der Gnome, Bergfeste der Zwerge);
    // Einloggen: die Welt dahinter mit Vignette
    if (showFigure() && bgfx::isValid(m_bdGnome)) {
        ui.rect(0, 0, W, H, { 1, 1, 1, a }, m_bdGnome);
        if (bgfx::isValid(m_bdDwarf) && m_bdMix > 0.003f) ui.rect(0, 0, W, H, { 1, 1, 1, a * m_bdMix }, m_bdDwarf);
        ui.rect(0, 0, W, H, { 1, 1, 1, a * 0.30f }, m_menu->vignetteTex());
    } else if (screen == Screen::Login) {
        ui.rect(0, 0, W, H, { 1, 1, 1, a * 0.6f }, m_menu->vignetteTex());   // Sterne und Erde zeichnet main.cpp dahinter
    } else {
        if (!worldReady) ui.rect(0, 0, W, H, { 0.05f, 0.08f, 0.12f, a });
        ui.rect(0, 0, W, H, { 1, 1, 1, a * 0.55f }, m_menu->vignetteTex());
    }

    const glm::vec4 rBack(28.f * s, H - 84.f * s, 230.f * s, 58.f * s);
    const glm::vec4 rQuit(W - 258.f * s, H - 84.f * s, 230.f * s, 58.f * s);

    if (screen == Screen::Login) {
        // Titel mit Zahnrädern
        const f32 ty = H * 0.20f;
        ui.image({ W * 0.5f - 330.f * s, ty }, glm::vec2(150.f * s), m_time * 0.30f, m_menu->gearTex(), { 1, 1, 1, a });
        ui.image({ W * 0.5f + 330.f * s, ty }, glm::vec2(112.f * s), -m_time * 0.30f * 150.f / 112.f + 0.13f, m_menu->gearTex(), { 1, 1, 1, a });
        TextStyle title;
        title.color = { 0.90f, 0.96f, 1.f, a };
        title.outline = { 0.30f, 0.03f, 0.08f, 0.95f * a };
        title.outlineWidth = 0.20f;
        title.shadowOffset = { 0.f, 5.f * s };
        title.shadow = { 0.f, 0.f, 0.f, 0.5f * a };
        tf.drawCentered(ui, W * 0.5f, ty, 104.f * s, "WorldGame", title);
        TextStyle sub = small;
        sub.color = kTeal; sub.color.a = a;
        xf.drawCentered(ui, W * 0.5f, ty + 82.f * s, 28.f * s, "Die Erde aus Blöcken", sub);

        // Anmeldefeld
        const f32 pw = 520.f * s, ph = 330.f * s, px = W * 0.5f - pw * 0.5f, py = H * 0.5f - 150.f * s;
        ui.nineSlice(px, py, pw, ph, m_menu->panelTex(), { 256, 256 }, 72.f, 72.f * s, { 1, 1, 1, ca });
        auto field = [&](f32 y, const char* name, const char* value) {
            xf.draw(ui, px + 60.f * s, y, 24.f * s, name, label);
            ui.rect(px + 60.f * s, y + 34.f * s, pw - 120.f * s, 46.f * s, { 0.03f, 0.05f, 0.08f, 0.85f * ca });
            ui.rect(px + 60.f * s, y + 34.f * s, pw - 120.f * s, 2.f * s, { 0.40f, 0.52f, 0.62f, 0.8f * ca });
            xf.draw(ui, px + 74.f * s, y + 42.f * s, 22.f * s, value, small);
        };
        field(py + 46.f * s, "Konto", "Gast");
        field(py + 146.f * s, "Passwort", "folgt später");
        const glm::vec4 rLogin(W * 0.5f - 160.f * s, H * 0.5f + 104.f * s, 320.f * s, 66.f * s);
        drawButton(ui, BLogin, rLogin, "Einloggen", 30.f * s, true, true);
        if (!worldReady) {
            char b[64];
            std::snprintf(b, sizeof b, "Welt wird vorbereitet … %.0f %%", loadProgress * 100.f);
            xf.drawCentered(ui, W * 0.5f, rLogin.y + rLogin.w + 40.f * s, 22.f * s, b, small);
        }
        drawButton(ui, BQuit, rQuit, "Beenden", 26.f * s);
        xf.draw(ui, 28.f * s, H - 40.f * s, 18.f * s, "Version 0.1  ·  Karten: © OpenStreetMap-Mitwirkende", small);
        return;
    }

    if (screen == Screen::Select) {
        // Liste rechts
        const f32 pw = 440.f * s, px = W - pw - 28.f * s, py = 70.f * s;
        const glm::vec4 last = slotRect(Characters::kMax, sw, sh);
        const f32 ph = last.y + 64.f * s + 40.f * s - py;
        ui.nineSlice(px, py, pw, ph, m_menu->panelTex(), { 256, 256 }, 72.f, 72.f * s, { 1, 1, 1, ca });
        const f32 tw = 300.f * s, th = 70.f * s;
        ui.nineSlice(px + (pw - tw) * 0.5f, py - th * 0.42f, tw, th, m_menu->plaqueTex(), { 320, 96 }, 44.f, 40.f * s, { 1, 1, 1, ca });
        TextStyle plq;
        plq.color = { 0.08f, 0.13f, 0.20f, ca };
        plq.outline = { 0.92f, 0.97f, 1.f, 0.55f * ca };
        plq.outlineWidth = 0.06f;
        tf.drawCentered(ui, px + pw * 0.5f, py - th * 0.42f + th * 0.5f, 30.f * s, "Charaktere", plq);

        const int n = (int)ch.list.size();
        if (n == 0) xf.drawCentered(ui, px + pw * 0.5f, py + 140.f * s, 22.f * s, "Noch kein Charakter", small);
        for (int i = 0; i < n; ++i) {
            const glm::vec4 r = slotRect(i, sw, sh);
            const CharInfo& c = ch.list[(size_t)i];
            const bool sel = i == ch.selected;
            const f32 h = m_hover.count(BSlot0 + i) ? m_hover[BSlot0 + i] : 0.f;
            if (sel) ui.nineSlice(r.x - 12 * s, r.y - 12 * s, r.z + 24 * s, r.w + 24 * s, m_menu->glowTex(), { 128, 64 }, 30.f, 26.f * s,
                                  { 0.95f, 0.22f, 0.26f, 0.65f * ca });
            ui.rect(r.x, r.y, r.z, r.w, sel ? glm::vec4(0.95f, 0.25f, 0.30f, ca) : glm::vec4(0.30f, 0.38f, 0.46f, (0.55f + 0.3f * h) * ca));
            ui.rect(r.x + 2 * s, r.y + 2 * s, r.z - 4 * s, r.w - 4 * s,
                    sel ? glm::vec4(0.22f, 0.05f, 0.12f, 0.95f * ca) : glm::vec4(0.05f + 0.04f * h, 0.08f + 0.05f * h, 0.12f + 0.06f * h, 0.9f * ca));
            TextStyle nm = label;
            nm.color = sel ? kTeal : kTextLight; nm.color.a = ca;
            xf.draw(ui, r.x + 16.f * s, r.y + 8.f * s, 28.f * s, c.name, nm);
            char line[96];
            std::snprintf(line, sizeof line, "Stufe %d  %s", c.level, looks::raceName(c.skin));
            xf.draw(ui, r.x + 16.f * s, r.y + 40.f * s, 20.f * s, line, label);
            if (c.hasPos) std::snprintf(line, sizeof line, "%.2f° %s  %.2f° %s", std::abs(c.lat), c.lat >= 0 ? "N" : "S",
                                        std::abs(c.lon), c.lon >= 0 ? "O" : "W");
            else std::snprintf(line, sizeof line, "Startort: Bodensee");
            xf.draw(ui, r.x + 16.f * s, r.y + 63.f * s, 17.f * s, line, small);
        }
        const glm::vec4 rCreate(last.x, last.y + 6.f * s, last.z - 76.f * s, 58.f * s);
        const glm::vec4 rDelete(last.x + last.z - 64.f * s, last.y + 6.f * s, 64.f * s, 58.f * s);
        drawButton(ui, BCreate, rCreate, "Charakter erstellen", 22.f * s, !ch.full(), n == 0);
        drawButton(ui, BDelete, rDelete, "X", 26.f * s, n > 0);   // löschen (mit Rückfrage)

        // Mitte unten: Name, Welt betreten, drehen
        if (n > 0) {
            TextStyle big = label;
            big.color = kTextLight; big.color.a = ca;
            big.outlineWidth = 0.18f;
            tf.drawCentered(ui, W * 0.5f, H - 190.f * s, 46.f * s, ch.list[(size_t)ch.selected].name, big);
        }
        const glm::vec4 rEnter(W * 0.5f - 180.f * s, H - 150.f * s, 360.f * s, 70.f * s);
        drawButton(ui, BEnter, rEnter, worldReady ? "Welt betreten" : "Welt lädt …", 30.f * s, n > 0 && worldReady, n > 0 && worldReady);
        const glm::vec4 rL(W * 0.5f - 64.f * s, H - 66.f * s, 56.f * s, 46.f * s), rR(W * 0.5f + 8.f * s, H - 66.f * s, 56.f * s, 46.f * s);
        drawButton(ui, BLeft, rL, "<", 28.f * s);
        drawButton(ui, BRight, rR, ">", 28.f * s);
        drawButton(ui, BBack, rBack, "Zurück", 26.f * s);

        if (m_confirmDelete && n > 0) {
            ui.begin(16, sw, sh);   // eigene Ebene nach der Figur (View 15): Rückfrage immer im Vordergrund
            ui.rect(0, 0, W, H, { 0.f, 0.02f, 0.05f, 0.55f * ca });
            const f32 dw = 560.f * s, dh = 220.f * s, dx = W * 0.5f - dw * 0.5f, dy = H * 0.5f - 130.f * s;
            ui.nineSlice(dx, dy, dw, dh, m_menu->panelTex(), { 256, 256 }, 72.f, 72.f * s, { 1, 1, 1, ca });
            xf.drawCentered(ui, W * 0.5f, dy + 62.f * s, 26.f * s, "„" + ch.list[(size_t)ch.selected].name + "“ wirklich löschen?", label);
            drawButton(ui, BYes, { W * 0.5f - 200.f * s, H * 0.5f + 20.f * s, 180.f * s, 58.f * s }, "Löschen", 24.f * s);
            drawButton(ui, BNo, { W * 0.5f + 20.f * s, H * 0.5f + 20.f * s, 180.f * s, 58.f * s }, "Abbrechen", 24.f * s);
        }
        return;
    }

    if (screen == Screen::Create) {
        const f32 px = 80.f * s, py = H * 0.24f, pw = 480.f * s, ph = 500.f * s;
        ui.nineSlice(px, py, pw, ph, m_menu->panelTex(), { 256, 256 }, 72.f, 72.f * s, { 1, 1, 1, ca });
        const f32 tw = 340.f * s, th = 70.f * s;
        ui.nineSlice(px + (pw - tw) * 0.5f, py - th * 0.42f, tw, th, m_menu->plaqueTex(), { 320, 96 }, 44.f, 40.f * s, { 1, 1, 1, ca });
        TextStyle plq;
        plq.color = { 0.08f, 0.13f, 0.20f, ca };
        plq.outline = { 0.92f, 0.97f, 1.f, 0.55f * ca };
        plq.outlineWidth = 0.06f;
        tf.drawCentered(ui, px + pw * 0.5f, py - th * 0.42f + th * 0.5f, 28.f * s, "Neuer Charakter", plq);

        xf.draw(ui, px + 44.f * s, py + 66.f * s, 24.f * s, "Volk", label);
        for (int r = 0; r < looks::kRaces; ++r)
            drawButton(ui, BGnom + r, raceRect(r, sw, sh), looks::raceName(r), 24.f * s, true, m_newLook.skin == r);

        xf.draw(ui, px + 44.f * s, py + 266.f * s, 24.f * s, "Name", label);
        const glm::vec4 box(px + 44.f * s, py + 302.f * s, pw - 88.f * s, 52.f * s);
        ui.rect(box.x, box.y, box.z, box.w, { 0.03f, 0.05f, 0.08f, 0.9f * ca });
        ui.rect(box.x, box.y + box.w - 2.f * s, box.z, 2.f * s, { 0.95f, 0.25f, 0.30f, 0.9f * ca });
        std::string shown = m_name;
        if (std::fmod(m_time, 1.0f) < 0.55f) shown += "|";
        xf.draw(ui, box.x + 14.f * s, box.y + 10.f * s, 26.f * s, shown, label);
        if (!m_error.empty()) {
            TextStyle er = small;
            er.color = { 1.f, 0.55f, 0.50f, ca };
            xf.draw(ui, box.x, box.y + box.w + 10.f * s, 19.f * s, m_error, er);
        } else xf.draw(ui, box.x, box.y + box.w + 10.f * s, 19.f * s, "2 bis 16 Zeichen", small);

        const glm::vec4 rMake(px + 44.f * s, py + 400.f * s, pw - 88.f * s, 62.f * s);
        drawButton(ui, BMake, rMake, "Weiter", 28.f * s, true, true);
        drawButton(ui, BCancel, rBack, "Zurück", 26.f * s);
        return;
    }

    if (screen == Screen::Appearance) {
        const LookLayout L = lookLayout(sw, sh);
        const glm::vec4& P = L.panel;
        ui.nineSlice(P.x, P.y, P.z, P.w, m_menu->panelTex(), { 256, 256 }, 72.f, 72.f * s, { 1, 1, 1, ca });
        const f32 tw = 300.f * s, th = 70.f * s;
        ui.nineSlice(P.x + (P.z - tw) * 0.5f, P.y - th * 0.42f, tw, th, m_menu->plaqueTex(), { 320, 96 }, 44.f, 40.f * s, { 1, 1, 1, ca });
        TextStyle plq;
        plq.color = { 0.08f, 0.13f, 0.20f, ca };
        plq.outline = { 0.92f, 0.97f, 1.f, 0.55f * ca };
        plq.outlineWidth = 0.06f;
        tf.drawCentered(ui, P.x + P.z * 0.5f, P.y - th * 0.42f + th * 0.5f, 30.f * s, "Aussehen", plq);
        const Look& lk = m_newLook;
        const f32 lx = P.x + 44.f * s;
        auto selector = [&](int idL, int idR, const glm::vec4& l, const glm::vec4& r, const glm::vec4& nm, const char* text) {
            drawButton(ui, idL, l, "<", 28.f * s);
            drawButton(ui, idR, r, ">", 28.f * s);
            const f32 h = m_hover.count(idL + 1000) ? m_hover[idL + 1000] : 0.f;
            ui.rect(nm.x, nm.y, nm.z, nm.w, { 0.30f, 0.38f, 0.46f, (0.55f + 0.3f * h) * ca });
            ui.rect(nm.x + 2 * s, nm.y + 2 * s, nm.z - 4 * s, nm.w - 4 * s, { 0.05f + 0.04f * h, 0.08f + 0.05f * h, 0.12f + 0.06f * h, 0.92f * ca });
            TextStyle t = label;
            t.color = kTeal; t.color.a = ca;
            xf.drawCentered(ui, nm.x + nm.z * 0.5f, nm.y + nm.w * 0.5f, 25.f * s, text, t);
        };
        char b[96];
        std::snprintf(b, sizeof b, "Hautfarbe: %s", looks::toneName(lk.tone));
        xf.draw(ui, lx, L.toneLabelY, 24.f * s, b, label);
        drawSwatches(ui, L.toneSw, lk.tone, BToneSw0, looks::kTones, lk.skin);
        std::snprintf(b, sizeof b, "Frisur  (%d/%d)", lk.hair + 1, looks::hairCount(lk.skin));
        xf.draw(ui, lx, L.hairLabelY, 24.f * s, b, label);
        selector(BHairL, BHairR, L.hairL, L.hairR, L.hairName, looks::hairName(lk.skin, lk.hair));
        std::snprintf(b, sizeof b, lk.hasBeard() ? "Haar- und Bartfarbe: %s" : "Haarfarbe: %s", looks::colorName(lk.hairCol));
        xf.draw(ui, lx, L.hairColLabelY, 24.f * s, b, label);
        drawSwatches(ui, L.hairSw, lk.hairCol, BHairSw0);
        if (lk.hasBeard()) {
            std::snprintf(b, sizeof b, "Bart  (%d/%d)", lk.beard + 1, looks::kCount);
            xf.draw(ui, lx, L.beardLabelY, 24.f * s, b, label);
            selector(BBeardL, BBeardR, L.beardL, L.beardR, L.beardName, looks::beardName(lk.skin, lk.beard));
        }
        drawButton(ui, BRandom, L.random, "Zufällig", 24.f * s);
        drawButton(ui, BFinish, L.finish, "Erstellen", 28.f * s, true, true);
        xf.drawCentered(ui, P.x + P.z * 0.5f, P.y + P.w + 26.f * s, 19.f * s, m_name + "  ·  " + looks::raceName(lk.skin), small);
        // drehen wie in der Auswahl
        const glm::vec4 rL(W * 0.5f - 64.f * s, H - 66.f * s, 56.f * s, 46.f * s), rR(W * 0.5f + 8.f * s, H - 66.f * s, 56.f * s, 46.f * s);
        drawButton(ui, BLeft, rL, "<", 28.f * s);
        drawButton(ui, BRight, rR, ">", 28.f * s);
        drawButton(ui, BLookBack, rBack, "Zurück", 26.f * s);
    }
}

void FrontEnd::drawSwatches(UiRenderer& ui, const glm::vec4* r, int sel, int idBase, int count, int toneSkin) {
    const f32 a = m_fade * m_screenFade;
    for (int i = 0; i < count; ++i) {
        const glm::vec4& q = r[i];
        const f32 h = m_hover.count(idBase + i) ? m_hover[idBase + i] : 0.f;
        const f32 g = (q.w * 0.06f) * h;   // beim Überfahren leicht größer
        const glm::vec4 b(q.x - g, q.y - g, q.z + 2 * g, q.w + 2 * g);
        const f32 e = q.w * 0.08f;
        if (i == sel)
            ui.nineSlice(b.x - 10 * e, b.y - 10 * e, b.z + 20 * e, b.w + 20 * e, m_menu->glowTex(), { 128, 64 }, 30.f, 8.f * e,
                         { 0.95f, 0.22f, 0.26f, 0.8f * a });
        ui.rect(b.x, b.y, b.z, b.w, i == sel ? glm::vec4(0.98f, 0.92f, 0.80f, a) : glm::vec4(0.04f, 0.05f, 0.07f, 0.95f * a));
        const glm::vec3 c = toneSkin >= 0 ? looks::toneColor(toneSkin, i) : looks::color(i);
        ui.rect(b.x + e, b.y + e, b.z - 2 * e, b.w - 2 * e, { c, a });
        ui.rect(b.x + e, b.y + e, b.z - 2 * e, (b.w - 2 * e) * 0.35f, { 1.f, 1.f, 1.f, 0.18f * a });   // Glanz oben
    }
}

} // namespace wg
