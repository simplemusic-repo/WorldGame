#include "game/Inventory.h"
#include "game/Gear.h"

#include <SDL.h>
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace wg {

namespace {
std::string invFile() {
    char* base = SDL_GetPrefPath("WorldGame", "WorldGame");
    std::string p = base ? std::string(base) + "tasche.bin" : std::string("tasche.bin");
    if (base) SDL_free(base);
    return p;
}
int maxStack(u8 id) { return isGear(id) ? 1 : Inventory::kMaxStack; }   // Ausrüstung stapelt nicht
} // namespace

bool Inventory::add(u8 id, int n) {
    if (id == 0 || n <= 0) return false;
    for (int pass = 0; pass < 2 && n > 0; ++pass)   // erst Stapel auffüllen, dann freie Felder (nur Tasche)
        for (int i = kHotbar; i < kSlots && n > 0; ++i) {
            ItemStack& s = slot[i];
            if (pass == 0 && (s.empty() || s.id != id || s.count >= maxStack(id))) continue;
            if (pass == 1 && !s.empty()) continue;
            if (pass == 1) { s.id = id; s.count = 0; }
            const int put = std::min(n, maxStack(id) - (int)s.count);
            s.count = (u8)(s.count + put);
            n -= put;
        }
    dirty = true;
    return n == 0;
}

u8 Inventory::takeSelected() {
    ItemStack& s = slot[selected];
    if (s.empty()) return 0;
    const u8 id = s.id;
    if (--s.count == 0) s.id = 0;
    dirty = true;
    return id;
}

void Inventory::click(int i, bool quick) {
    if (i < 0 || i >= kSlots) return;
    ItemStack& s = slot[i];
    dirty = true;
    if (quick && held.empty()) {   // Umschalt-Klick: Leiste ↔ Tasche
        if (s.empty()) return;
        const int a = i < kHotbar ? kHotbar : 0, b = i < kHotbar ? kSlots : kHotbar;
        for (int pass = 0; pass < 2 && s.count > 0; ++pass)
            for (int k = a; k < b && s.count > 0; ++k) {
                ItemStack& t = slot[k];
                if (pass == 0 && (t.empty() || t.id != s.id || t.count >= maxStack(s.id))) continue;
                if (pass == 1 && !t.empty()) continue;
                if (pass == 1) { t.id = s.id; t.count = 0; }
                const int put = std::min((int)s.count, maxStack(s.id) - (int)t.count);
                t.count = (u8)(t.count + put);
                s.count = (u8)(s.count - put);
            }
        if (s.count == 0) s.id = 0;
        return;
    }
    if (held.empty()) { held = s; s = ItemStack{}; return; }            // aufnehmen
    if (s.empty()) { s = held; held = ItemStack{}; return; }            // ablegen
    if (s.id == held.id && maxStack(s.id) > 1) {                        // zusammenlegen
        const int put = std::min((int)held.count, maxStack(s.id) - (int)s.count);
        s.count = (u8)(s.count + put);
        held.count = (u8)(held.count - put);
        if (held.count == 0) held = ItemStack{};
        return;
    }
    std::swap(s, held);                                                 // tauschen
}

void Inventory::returnHeld() {
    if (held.empty()) return;
    add(held.id, held.count);
    held = ItemStack{};
}

void Inventory::load() {
    FILE* f = std::fopen(invFile().c_str(), "rb");
    if (!f) return;
    char magic[4] = {};
    if (std::fread(magic, 1, 4, f) == 4 && std::memcmp(magic, "WGI1", 4) == 0) {
        for (auto& s : slot) if (std::fread(&s, sizeof(ItemStack), 1, f) != 1) break;
        int sel = 0;
        if (std::fread(&sel, sizeof(int), 1, f) == 1) selected = std::clamp(sel, 0, kHotbar - 1);
    }
    std::fclose(f);
}

void Inventory::save() const {
    const std::string p = invFile(), tmp = p + ".neu";
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) return;
    std::fwrite("WGI1", 1, 4, f);
    for (const auto& s : slot) std::fwrite(&s, sizeof(ItemStack), 1, f);
    std::fwrite(&selected, sizeof(int), 1, f);
    std::fclose(f);
    std::remove(p.c_str());
    std::rename(tmp.c_str(), p.c_str());
    dirty = false;
}

} // namespace wg
