#include "game/Characters.h"

#include <SDL.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cstdlib>

namespace wg {

namespace {
std::string charFile() {
    char* base = SDL_GetPrefPath("WorldGame", "WorldGame");
    std::string p = base ? std::string(base) + "charaktere.txt" : std::string("charaktere.txt");
    if (base) SDL_free(base);
    return p;
}
size_t utf8Len(const std::string& s) {
    size_t n = 0;
    for (unsigned char c : s) if ((c & 0xC0) != 0x80) ++n;
    return n;
}
} // namespace

void Characters::load() {
    list.clear();
    selected = 0;
    FILE* f = std::fopen(charFile().c_str(), "rb");
    if (!f) return;
    char line[512];
    while (std::fgets(line, sizeof line, f)) {
        std::string l(line);
        while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
        if (l.rfind("selected ", 0) == 0) { selected = std::atoi(l.c_str() + 9); continue; }
        std::vector<std::string> p;
        size_t a = 0;
        for (size_t b; (b = l.find('|', a)) != std::string::npos; a = b + 1) p.push_back(l.substr(a, b - a));
        p.push_back(l.substr(a));
        if (p.size() < 7 || p[0].empty()) continue;
        CharInfo c;
        c.name = p[0];
        c.skin = std::clamp(std::atoi(p[1].c_str()), 0, looks::kRaces - 1);
        c.level = std::max(1, std::atoi(p[2].c_str()));
        c.lat = std::atof(p[3].c_str());
        c.lon = std::atof(p[4].c_str());
        c.heading = (f32)std::atof(p[5].c_str());
        c.hasPos = std::atoi(p[6].c_str()) != 0;
        if (p.size() >= 11) {   // Aussehen (ältere Dateien: wie gemalt)
            c.hair = std::clamp(std::atoi(p[7].c_str()), 0, looks::hairCount(c.skin) - 1);
            c.hairCol = std::clamp(std::atoi(p[8].c_str()), 0, looks::kCount - 1);
            c.beard = std::clamp(std::atoi(p[9].c_str()), 0, looks::kCount - 1);
            c.beardCol = std::clamp(std::atoi(p[10].c_str()), 0, looks::kCount - 1);
            if (p.size() >= 12)   // Ausrüstung: je Platz zwei Hex-Ziffern
                for (int g = 0; g < GearSlots && (size_t)(g * 2 + 1) < p[11].size(); ++g)
                    c.gear[(size_t)g] = (u8)std::strtoul(p[11].substr((size_t)g * 2, 2).c_str(), nullptr, 16);
            if (p.size() >= 13) c.tone = std::clamp(std::atoi(p[12].c_str()), 0, looks::kTones - 1);   // Hautfarbe
            if (p.size() >= 14) c.money = (u32)std::strtoul(p[13].c_str(), nullptr, 10);             // Geld (Kupfer)
        } else {
            const Look d = Look::defaults(c.skin);
            c.hairCol = d.hairCol; c.beardCol = d.beardCol;
        }
        if ((int)list.size() < kMax) list.push_back(c);
    }
    std::fclose(f);
    selected = std::clamp(selected, 0, std::max(0, (int)list.size() - 1));
}

void Characters::save() const {
    const std::string p = charFile(), part = p + ".part";
    FILE* f = std::fopen(part.c_str(), "wb");
    if (!f) return;
    std::fprintf(f, "selected %d\n", selected);
    for (const CharInfo& c : list) {
        char gear[GearSlots * 2 + 1] = {};
        for (int g = 0; g < GearSlots; ++g) std::snprintf(gear + g * 2, 3, "%02x", c.gear[(size_t)g]);
        std::fprintf(f, "%s|%d|%d|%.7f|%.7f|%.4f|%d|%d|%d|%d|%d|%s|%d|%u\n", c.name.c_str(), c.skin, c.level, c.lat, c.lon, c.heading,
                     c.hasPos ? 1 : 0, c.hair, c.hairCol, c.beard, c.beardCol, gear, c.tone, c.money);
    }
    std::fclose(f);
    std::remove(p.c_str());
    std::rename(part.c_str(), p.c_str());
}

bool Characters::nameOk(const std::string& name) const {
    const size_t n = utf8Len(name);
    if (n < 2 || n > 16 || name.find('|') != std::string::npos) return false;
    for (const CharInfo& c : list)
        if (SDL_strcasecmp(c.name.c_str(), name.c_str()) == 0) return false;
    return true;
}

bool Characters::add(const std::string& name, const Look& look) {
    if (full() || !nameOk(name)) return false;
    CharInfo c;
    c.name = name;
    c.setLook(look);
    list.push_back(c);
    selected = (int)list.size() - 1;
    save();
    return true;
}

void Characters::remove(int i) {
    if (i < 0 || i >= (int)list.size()) return;
    list.erase(list.begin() + i);
    selected = std::clamp(selected, 0, std::max(0, (int)list.size() - 1));
    save();
}

} // namespace wg
