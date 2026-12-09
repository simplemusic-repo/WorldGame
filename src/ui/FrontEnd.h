#pragma once
#include "core/Types.h"

#include <glm/glm.hpp>
#include <string>
#include <unordered_map>

// ─────────────────────────────────────────────────────────────
//  FrontEnd.h  –  Vorbau wie in WoW: Einloggen → Charakterauswahl
//  (bis zu 7 Charaktere) → Welt betreten; dazu „Charakter erstellen“.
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
    enum class Screen { Login, Select, Create, InGame };
    enum class Action { None, EnterWorld, Quit };

    void init(GameMenu* menu, Characters* chars);

    [[nodiscard]] bool active() const { return screen != Screen::InGame; }
    void backToSelect();

    Action handleInput(Window& win, u32 sw, u32 sh, bool worldReady);
    void update(f32 dt);
    void draw(UiRenderer& ui, u32 sw, u32 sh, bool worldReady, f32 loadProgress);

    // Haut der Figur, die gerade zu sehen ist (−1 = keine Figur zeigen)
    [[nodiscard]] int previewSkin() const;
    [[nodiscard]] bool showFigure() const { return screen == Screen::Select || screen == Screen::Create; }

    Screen screen = Screen::Login;
    f32 turn = 0.f;          // Drehung der Figur in der Auswahl (Knöpfe ◀ ▶ bzw. Ziehen)

private:
    bool button(int id, const glm::vec4& r, bool enabled = true);
    void drawButton(UiRenderer& ui, int id, const glm::vec4& r, const std::string& label, f32 px, bool enabled = true, bool primary = false);
    glm::vec4 slotRect(int i, u32 sw, u32 sh) const;

    GameMenu*   m_menu = nullptr;
    Characters* m_chars = nullptr;
    f32 m_time = 0.f, m_fade = 0.f, m_screenFade = 1.f;
    f32 m_mx = 0.f, m_my = 0.f;
    bool m_click = false, m_dbl = false;
    std::unordered_map<int, f32> m_hover;
    int  m_hot = -1;
    // Erstellen
    std::string m_name;
    int  m_newSkin = 0;
    std::string m_error;
    // Löschen bestätigen
    bool m_confirmDelete = false;
    f32  m_turnVel = 0.f;
};

} // namespace wg
