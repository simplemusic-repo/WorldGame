#pragma once
#include "core/Types.h"
#include "ui/Font.h"

#include <bgfx/bgfx.h>
#include <glm/glm.hpp>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────
//  GameMenu.h  –  Spielmenü (ESC) im Stil der Gnom-Tüftler:
//  Schieferblaues Panel mit Ziernaht, Silberrahmen und Nieten, drehende
//  Zahnräder, türkise Knöpfe wie das Haar des Gnoms.
//  Alle Grafiken werden beim Start erzeugt (keine Bilddateien).
//  Öffnen/Schließen und Hervorheben blenden immer weich.
// ─────────────────────────────────────────────────────────────

namespace wg {

class UiRenderer;
class Window;
struct GraphicsSettings;

class GameMenu {
public:
    enum class Action { None, Resume, OpenMap, Quit, ToggleDisplayMode, SelectCharacter, GraphicsChanged, Logout };

    ~GameMenu();
    void init(const std::string& assetsDir);
    void shutdown();

    void open();
    void close();
    void setThemes(const std::vector<std::string>& names);   // Auswahl „Thema“ im Grafikmenü
    void openGraphics();   // direkt die Grafik-Seite (Test: WG_MENUTEST)
    void openCharacters(); // direkt die Figurenauswahl (Test: WG_MENUTEST=chars)
    [[nodiscard]] bool isOpen() const { return m_open; }
    [[nodiscard]] bool visible() const { return m_anim > 0.001f; }

    // Eingaben (nur wenn offen); liefert die gewählte Aktion
    Action handleInput(Window& win, u32 sw, u32 sh);
    void update(f32 dt);
    void draw(UiRenderer& ui, u32 sw, u32 sh);

    bool fullscreen = false;   // nur zur Anzeige im Einstellungs-Knopf

    // Figuren zur Auswahl (Anzeigenamen) und die gewählte
    void setCharacters(const std::vector<std::string>& names, int selected);
    int  selectedCharacter = 0;
    // Figurenauswahl: Bildflächen für die stehenden Figuren (leer, wenn die
    // Seite nicht zu sehen ist); alpha = Einblendung
    std::vector<glm::vec4> characterCards(u32 sw, u32 sh, f32& alpha) const;
    [[nodiscard]] int cardSelection() const { return m_cardSel; }

    Font& textFont() { return m_text; }
    Font& titleFont() { return m_title; }
    // Grafiken des Menüs (für Login und Charakterauswahl im selben Stil)
    bgfx::TextureHandle panelTex() const { return m_panel; }
    bgfx::TextureHandle buttonTex() const { return m_button; }
    bgfx::TextureHandle plaqueTex() const { return m_plaque; }
    bgfx::TextureHandle gearTex() const { return m_gear; }
    bgfx::TextureHandle glowTex() const { return m_glow; }
    bgfx::TextureHandle vignetteTex() const { return m_vignette; }

    // Grafikeinstellungen (Seite „Grafik“); Änderungen melden GraphicsChanged
    GraphicsSettings* graphics = nullptr;

private:
    enum class Page { Main, Settings, Keys, Characters, Graphics };
    struct Button { std::string label; Action action; Page target; bool gapBefore; f32 hover = 0.f; int value = 0; };
    std::vector<Button>& buttons();
    void layout(u32 sw, u32 sh, f32& px, f32& py, f32& pw, f32& ph, f32& s) const;
    [[nodiscard]] f32 targetHeight(Page p, f32 s) const;
    glm::vec4 buttonRect(size_t i, f32 px, f32 py, f32 pw, f32 s) const;

    Font m_title, m_text;
    bgfx::TextureHandle m_panel = BGFX_INVALID_HANDLE, m_button = BGFX_INVALID_HANDLE,
                        m_plaque = BGFX_INVALID_HANDLE, m_gear = BGFX_INVALID_HANDLE,
                        m_glow = BGFX_INVALID_HANDLE, m_vignette = BGFX_INVALID_HANDLE;
    bool m_open = false;
    f32  m_anim = 0.f;        // 0 = zu … 1 = offen (weich)
    f32  m_time = 0.f;
    Page m_page = Page::Main, m_nextPage = Page::Main;
    f32  m_pageFade = 1.f;    // Seitenwechsel weich überblenden
    f32  m_panelH = 0.f;      // Panelhöhe gleitet weich zur Zielhöhe
    int  m_focus = 0;         // per Tastatur gewählter Knopf
    std::vector<Button> m_main, m_settings, m_keys, m_chars, m_graphicsBtns;
    // Seite „Grafik“: Zeilen (0 = Qualitätsregler, danach Einzelwerte)
    int  m_gFocus = 0;
    std::vector<std::string> m_charNames;
    int  m_cardSel = 0;       // in der Figurenauswahl markierte Figur
    f32  m_cardHover[8] = {};
    glm::vec4 cardRect(size_t i, f32 px, f32 py, f32 pw, f32 s) const;
    f32  m_gHover[16] = {};
    bool m_dragSlider = false;
    int  graphicsRows() const;
    glm::vec4 graphicsRowRect(int i, f32 px, f32 py, f32 pw, f32 s) const;
    Action graphicsInput(Window& win, f32 mx, f32 my, f32 px, f32 py, f32 pw, f32 s, bool moved);
    void drawGraphics(UiRenderer& ui, f32 px, f32 py, f32 pw, f32 s, f32 ca);
    f32  m_lastMx = -1.f, m_lastMy = -1.f;
};

} // namespace wg
