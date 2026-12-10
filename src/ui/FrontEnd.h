#pragma once
#include "core/Types.h"
#include "character/Look.h"

#include <glm/glm.hpp>
#include <bgfx/bgfx.h>
#include <string>
#include <unordered_map>

// ─────────────────────────────────────────────────────────────
//  FrontEnd.h  –  Vorbau wie in WoW: Einloggen → Charakterauswahl
//  (bis zu 7 Charaktere) → Welt betreten; dazu „Charakter erstellen“
//  (Volk und Name, danach Aussehen: Frisur, Haarfarbe, Bart, Bartfarbe).
//
//  Die Welt läuft dahinter weiter: beim Einloggen fährt die Kamera
//  langsam um den Startort, in der Auswahl steht die gewählte Figur
//  vor der Kamera und lässt sich drehen. Gezeichnet im Stil des
//  Spielmenüs (gleiche Panels, Knöpfe und Zahnräder).
//  Konto und Passwort folgen später – jetzt genügt ein Klick.
// ─────────────────────────────────────────────────────────────

namespace wg {

class UiRenderer;
class Window;
class GameMenu;
class Characters;

class FrontEnd {
public:
    enum class Screen { Login, Select, Create, Appearance, InGame };
    enum class Action { None, EnterWorld, Quit };

    void init(GameMenu* menu, Characters* chars);

    [[nodiscard]] bool active() const { return screen != Screen::InGame; }
    void backToSelect();
    void setNewLook(const Look& l, const std::string& name) { m_newLook = l; m_name = name; }   // Tests
    // eigene Kulissen für Auswahl und Erstellung (je Volk), statt der Spielwelt
    void setBackdrops(bgfx::TextureHandle gnome, bgfx::TextureHandle dwarf) { m_bdGnome = gnome; m_bdDwarf = dwarf; }

    Action handleInput(Window& win, u32 sw, u32 sh, bool worldReady);
    void update(f32 dt);
    void draw(UiRenderer& ui, u32 sw, u32 sh, bool worldReady, f32 loadProgress);

    // Aussehen der Figur, die gerade zu sehen ist (skin −1 = keine Figur zeigen)
    [[nodiscard]] Look previewLook() const;
    [[nodiscard]] bool showFigure() const { return screen == Screen::Select || screen == Screen::Create || screen == Screen::Appearance; }

    Screen screen = Screen::Login;
    f32 turn = 0.f;          // Drehung der Figur in der Auswahl (Knöpfe ◀ ▶ bzw. Ziehen)

private:
    bool button(int id, const glm::vec4& r, bool enabled = true);
    void drawButton(UiRenderer& ui, int id, const glm::vec4& r, const std::string& label, f32 px, bool enabled = true, bool primary = false);
    glm::vec4 slotRect(int i, u32 sw, u32 sh) const;
    glm::vec4 raceRect(int r, u32 sw, u32 sh) const;   // Volk wählen (Gnom, Gnomin, Zwerg, Zwergin)
    // Seite „Aussehen“: Felder (Auswahl mit Pfeilen, Farbfelder, Knöpfe)
    struct LookLayout {
        glm::vec4 panel, hairL, hairR, hairName, beardL, beardR, beardName, random, finish;
        glm::vec4 hairSw[looks::kCount], beardSw[looks::kCount], toneSw[looks::kTones];
        f32 toneLabelY, hairLabelY, hairColLabelY, beardLabelY, beardColLabelY;
    };
    LookLayout lookLayout(u32 sw, u32 sh) const;
    void turnInput(Window& win, u32 sw, u32 sh);   // Figur drehen (Knöpfe halten oder in der Mitte ziehen)
    void drawSwatches(UiRenderer& ui, const glm::vec4* r, int sel, int idBase, int count = looks::kCount, int toneSkin = -1);

    GameMenu*   m_menu = nullptr;
    Characters* m_chars = nullptr;
    f32 m_time = 0.f, m_fade = 0.f, m_screenFade = 1.f;
    f32 m_mx = 0.f, m_my = 0.f;
    bool m_click = false, m_dbl = false;
    std::unordered_map<int, f32> m_hover;
    int  m_hot = -1;
    // Erstellen
    std::string m_name;
    Look m_newLook = Look::defaults(0);
    std::string m_error;
    // Löschen bestätigen
    bool m_confirmDelete = false;
    f32  m_turnVel = 0.f;
    bool m_dragTurn = false;   // Figur wird mit der Maus gedreht
    f32  m_dragX = 0.f;
    bgfx::TextureHandle m_bdGnome = BGFX_INVALID_HANDLE, m_bdDwarf = BGFX_INVALID_HANDLE;
    f32  m_bdMix = 0.f;   // 0 = Gnomen-Werkstatt, 1 = Zwergen-Bergfeste (weich überblendet)
};

} // namespace wg
