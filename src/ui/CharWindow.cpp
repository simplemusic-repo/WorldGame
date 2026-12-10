#include "ui/CharWindow.h"
#include "ui/GameMenu.h"
#include "ui/UiRenderer.h"
#include "ui/Font.h"
#include "game/Gear.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace wg {

CharWindow::Layout CharWindow::layout(u32 sw, u32 sh) const {
    Layout L;
    const f32 S = std::round(std::clamp((f32)sh * 0.062f, 44.f, 84.f));
    const f32 gap = std::round(S * 0.18f), margin = std::round(S * 0.55f);
    const f32 figW = std::round(S * 3.6f);
    const f32 colH = 4.f * S + 3.f * gap;
    const f32 titleH = std::round(S * 1.25f);
    const f32 pw = 2.f * S + figW + 2.f * gap + 2.f * margin;
    const f32 ph = titleH + colH + gap * 2.f + S + margin;
    const f32 px = std::round((f32)sw * 0.04f), py = std::round(((f32)sh - ph) * 0.5f);
    L.slotSz = S;
    L.panel = { px, py, pw, ph };
    const f32 x0 = px + margin, y0 = py + titleH;
    L.figure = { x0 + S + gap, y0, figW, colH };
    const int left[4] = { GHead, GShoulders, GBack, GChest }, right[4] = { GHands, GWaist, GLegs, GFeet };
    for (int i = 0; i < 4; ++i) {
        L.slot[left[i]] = { x0, y0 + (f32)i * (S + gap), S, S };
        L.slot[right[i]] = { x0 + S + figW + 2.f * gap, y0 + (f32)i * (S + gap), S, S };
    }
    const f32 by = y0 + colH + gap * 2.f, cx = L.figure.x + figW * 0.5f;
    L.slot[GMainHand] = { cx - S - gap * 0.5f, by, S, S };
    L.slot[GOffHand] = { cx + gap * 0.5f, by, S, S };
    return L;
}

int CharWindow::slotAt(f32 mx, f32 my, u32 sw, u32 sh) const {
    if (!open) return -1;
    const Layout L = layout(sw, sh);
    for (int g = 0; g < GearSlots; ++g) {
        const glm::vec4& r = L.slot[g];
        if (mx >= r.x && mx < r.x + r.z && my >= r.y && my < r.y + r.w) return g;
    }
    return -1;
}

void CharWindow::drawGearIcon(UiRenderer& ui, f32 x, f32 y, f32 sz, u8 id) {
    const GearDef* d = gearDef(id);
    if (!d) return;
    const glm::vec4 c(d->color, 1.f), dk(d->color * 0.6f, 1.f), lt(glm::min(d->color * 1.35f, glm::vec3(1.f)), 1.f);
    const glm::vec4 t(d->trim, 1.f), a(d->accent, 1.f);
    const f32 u = sz / 16.f;   // Kunstpixel
    auto px = [&](f32 xa, f32 ya, f32 w, f32 h, const glm::vec4& col) { ui.rect(x + xa * u, y + ya * u, w * u, h * u, col); };
    px(1, 1, 14, 14, glm::vec4(0.10f, 0.08f, 0.07f, 0.55f));   // dunkler Grund
    // Rahmen in der Farbe der Seltenheit
    const glm::vec4 q(qualityColor(d->quality), 0.85f);
    if (d->quality >= 2) { px(1, 1, 14, 0.6f, q); px(1, 14.4f, 14, 0.6f, q); px(1, 1, 0.6f, 14, q); px(14.4f, 1, 0.6f, 14, q); }
    switch (d->style) {
    case HCap:      px(4, 5, 8, 2, lt); px(3, 7, 10, 3, c); px(3, 10, 12, 2, dk); px(7, 3, 2, 2, a); break;
    case HBeanie:   px(4, 5, 8, 3, c); px(3, 8, 10, 3, c); px(3, 10, 10, 2, t); px(7, 2, 2, 3, a); break;
    case HHood:     px(4, 3, 8, 2, c); px(3, 5, 10, 8, c); px(5, 6, 6, 6, glm::vec4(0.05f, 0.04f, 0.04f, 1)); px(3, 12, 10, 1, t); break;
    case HWizard:   px(7, 2, 2, 2, c); px(6, 4, 4, 2, c); px(5, 6, 6, 3, c); px(5, 8, 6, 1, t); px(2, 9, 12, 2, dk); px(7, 5, 1, 1, a); break;
    case HHelmet:   px(4, 4, 8, 6, c); px(3, 9, 10, 2, t); px(7, 6, 2, 5, dk); px(7, 2, 2, 2, a); px(3, 10, 2, 3, c); px(11, 10, 2, 3, c); break;
    case HCirclet:  px(2, 8, 12, 2, c); px(6, 6, 4, 4, t); px(7, 7, 2, 2, a); break;
    case HBandana:  px(3, 5, 10, 5, c); px(3, 9, 10, 1, t); px(12, 7, 2, 4, c); px(13, 10, 1, 3, c); break;
    case HGoggles:  px(3, 4, 10, 3, c); px(2, 7, 12, 2, t); px(3, 6, 4, 4, t); px(9, 6, 4, 4, t); px(4, 7, 2, 2, a); px(10, 7, 2, 2, a); break;
    case HStraw:    px(1, 9, 14, 2, c); px(4, 4, 8, 5, c); px(4, 7, 8, 2, t); break;
    case SPlate: case SLeather: case SFur: case SCrystal:
        for (const f32 o : { 1.f, 9.f }) { px(o, 5, 6, 2, lt); px(o, 7, 6, 3, c); px(o, 10, 6, 1, t); }
        if (d->style == SCrystal) { px(3, 2, 1, 3, a); px(12, 2, 1, 3, a); }
        break;
    case BCloak: case BLongCloak:
        px(5, 2, 6, 2, dk); px(4, 4, 8, 3, c); px(3, 7, 10, 4, c); px(2, 11, 12, 2, d->style == BLongCloak ? t : dk);
        px(4, 3, 1, 1, a); px(11, 3, 1, 1, a);
        break;
    case BPack:     px(4, 3, 8, 10, c); px(4, 3, 8, 4, t); px(7, 6, 2, 2, a); px(2, 5, 2, 2, a); break;
    case CShirt:    px(5, 3, 6, 1, dk); px(2, 4, 12, 3, c); px(4, 7, 8, 6, c); px(2, 6, 2, 1, dk); px(12, 6, 2, 1, dk); px(7, 4, 2, 2, t); break;
    case CVest:     px(4, 3, 3, 10, c); px(9, 3, 3, 10, c); px(7, 3, 2, 10, glm::vec4(0.05f, 0.04f, 0.04f, 0.6f)); px(6, 3, 1, 10, t); px(9, 3, 1, 10, t); px(10, 6, 1, 1, a); px(10, 9, 1, 1, a); break;
    case CTunic: case CCoat:
        px(5, 3, 6, 1, dk); px(1, 4, 14, 3, c); px(4, 7, 8, 7, c); px(1, 7, 2, 1, t); px(13, 7, 2, 1, t); px(4, 12, 8, 1, t); px(7, 4, 2, 3, a); break;
    case CRobe:     px(5, 2, 6, 1, t); px(1, 3, 14, 3, c); px(4, 6, 8, 8, c); px(0, 6, 3, 2, c); px(13, 6, 3, 2, c); px(7, 3, 2, 11, t); px(6, 5, 4, 2, a); break;
    case CPlate:    px(3, 3, 10, 10, c); px(3, 3, 10, 1, t); px(3, 12, 10, 1, t); px(6, 6, 4, 4, a); px(4, 4, 2, 2, lt); break;
    case GGloves: case GGauntlets:
        for (const f32 o : { 2.f, 9.f }) { px(o, 4, 4, 6, c); px(o, 9, 5, 3, c); px(o - 0.5f, 3, 5, 2, t); }
        if (d->style == GGauntlets) { px(3, 10, 2, 1, a); px(10, 10, 2, 1, a); }
        break;
    case WBelt: case WToolBelt: px(1, 6, 14, 3, c); px(6, 5, 4, 5, a); px(7, 6, 2, 3, glm::vec4(0.1f, 0.08f, 0.06f, 1)); if (d->style == WToolBelt) { px(2, 9, 3, 3, t); px(11, 9, 3, 3, t); } break;
    case WSash:     px(1, 6, 14, 3, c); px(10, 8, 2, 5, c); px(9, 12, 4, 2, t); px(10, 5, 3, 4, a); break;
    case LPants: case LGreaves:
        px(4, 3, 8, 2, t); px(4, 5, 8, 3, c); px(4, 8, 3, 5, c); px(9, 8, 3, 5, c);
        if (d->mat == MStriped) { px(5, 5, 1, 8, t); px(10, 5, 1, 8, t); }
        if (d->style == LGreaves) { px(4, 9, 3, 1, a); px(9, 9, 3, 1, a); }
        break;
    case FShoes: case FBoots: case FSabatons: case FCurly:
        for (const f32 o : { 2.f, 9.f }) {
            const f32 top = d->style == FShoes || d->style == FCurly ? 6.f : 3.f;
            px(o, top, 3, 10 - top, c); px(o, 10, 5, 2, c); px(o, 12, 5, 1, t);
            if (d->style == FBoots) px(o - 0.3f, 3, 3.6f, 1.2f, t);
            if (d->style == FCurly) px(o + 4, 9, 1, 2, a);
        }
        break;
    default: px(4, 4, 8, 8, c); break;
    }
}

void CharWindow::draw(UiRenderer& ui, GameMenu& menu, Font& font, u32 sw, u32 sh, const std::string& name,
                      const std::string& sub, const Look& look, int hoverSlot, int badSlot, f32 time) const {
    if (!open) return;
    const Layout L = layout(sw, sh);
    const glm::vec4& P = L.panel;
    const f32 S = L.slotSz;
    const f32 k = S / 64.f;
    ui.nineSlice(P.x, P.y, P.z, P.w, menu.panelTex(), { 256, 256 }, 72.f, std::round(72.f * k), { 1, 1, 1, 0.97f });
    // Namensschild mit Zahnrädern
    const f32 tw = P.z * 0.72f, th = std::round(S * 0.95f);
    const f32 tx = P.x + (P.z - tw) * 0.5f, ty = P.y - th * 0.45f;
    ui.image({ tx + th * 0.1f, ty + th * 0.5f }, glm::vec2(th * 1.2f), time * 0.3f, menu.gearTex(), { 1, 1, 1, 1 });
    ui.image({ tx + tw - th * 0.1f, ty + th * 0.5f }, glm::vec2(th * 1.2f), -time * 0.3f, menu.gearTex(), { 1, 1, 1, 1 });
    ui.nineSlice(tx, ty, tw, th, menu.plaqueTex(), { 320, 96 }, 44.f, std::round(40.f * k), { 1, 1, 1, 1 });
    TextStyle plq;
    plq.color = { 0.08f, 0.13f, 0.20f, 1.f };
    plq.outline = { 0.92f, 0.97f, 1.f, 0.55f };
    plq.outlineWidth = 0.06f;
    menu.titleFont().drawCentered(ui, tx + tw * 0.5f, ty + th * 0.5f, std::round(S * 0.42f), name, plq);
    TextStyle small;
    small.color = { 0.66f, 0.76f, 0.86f, 1.f };
    small.outline = { 0.03f, 0.08f, 0.12f, 0.9f };
    small.outlineWidth = 0.14f;
    font.drawCentered(ui, P.x + P.z * 0.5f, ty + th + S * 0.22f, std::round(S * 0.27f), sub, small);

    // Bühne der Figur
    const glm::vec4& F = L.figure;
    ui.rect(F.x, F.y, F.z, F.w, { 0.03f, 0.05f, 0.08f, 0.85f });
    ui.rect(F.x, F.y + F.w * 0.72f, F.z, F.w * 0.28f, { 0.10f, 0.16f, 0.12f, 0.55f });   // Boden
    ui.rect(F.x, F.y, F.z, std::max(1.f, 2.f * k), { 0.40f, 0.52f, 0.62f, 0.7f });

    TextStyle lbl = small;
    lbl.color = { 0.62f, 0.70f, 0.80f, 0.55f };
    for (int g = 0; g < GearSlots; ++g) {
        const glm::vec4& r = L.slot[g];
        const bool hov = g == hoverSlot, bad = g == badSlot;
        const f32 b = std::round(S * (hov ? 0.08f : 0.05f));
        const glm::vec4 frame = bad ? glm::vec4(0.95f, 0.25f, 0.30f, 1.f)
                              : hov ? glm::vec4(0.95f, 0.70f, 0.40f, 1.f) : glm::vec4(0.55f, 0.32f, 0.17f, 1.f);   // Kupferrahmen
        ui.rect(r.x - b, r.y - b, r.z + 2.f * b, r.w + 2.f * b, frame);
        ui.rect(r.x, r.y, r.z, r.w, glm::vec4(0.07f, 0.08f, 0.10f, 0.92f));
        ui.rect(r.x, r.y, r.z, r.w * 0.45f, glm::vec4(1.f, 1.f, 1.f, 0.04f));
        const u8 id = look.gear[(size_t)g];
        if (id) drawGearIcon(ui, r.x, r.y, r.z, id);
        else font.drawCentered(ui, r.x + r.z * 0.5f, r.y + r.w * 0.5f, std::round(S * (std::strlen(gearSlotName(g)) > 7 ? 0.17f : 0.21f)),
                               gearSlotName(g), lbl);
    }
}

} // namespace wg
