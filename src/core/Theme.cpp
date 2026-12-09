#include "core/Theme.h"
#include "core/Log.h"

#include <SDL.h>
#include <algorithm>
#include <filesystem>

namespace fs = std::filesystem;

namespace wg {

namespace {
std::string g_assets = "assets";
std::vector<std::string> g_names = { "Standard" };
std::vector<std::string> g_dirs  = { "" };   // Ordner je Theme ("" = Standard)
int g_current = 0;

std::string gameDir() {
    std::string d;
    if (char* base = SDL_GetBasePath()) {
        fs::path p(base);
        SDL_free(base);
        for (fs::path q = p; !q.empty() && q != q.parent_path(); q = q.parent_path())
            if (q.extension() == ".app") { p = q.parent_path(); break; }
        d = p.string();
    }
    return d;
}
} // namespace

std::string Theme::userDir() {
    char* base = SDL_GetPrefPath("WorldGame", "WorldGame");
    std::string p = base ? std::string(base) + "themes" : std::string("themes");
    if (base) SDL_free(base);
    return p;
}

void Theme::init(const std::string& assetsDir) {
    g_assets = assetsDir;
    g_names = { "Standard" };
    g_dirs  = { "" };
    std::error_code ec;
    fs::create_directories(userDir(), ec);   // damit Spieler den Ordner gleich finden
    for (const std::string& root : { userDir(), (fs::path(gameDir()) / "themes").string() }) {
        if (!fs::is_directory(root, ec)) continue;
        std::vector<fs::path> found;
        for (const auto& e : fs::directory_iterator(root, ec))
            if (e.is_directory(ec)) found.push_back(e.path());
        std::sort(found.begin(), found.end());
        for (const fs::path& d : found) {
            const std::string n = d.filename().string();
            if (n.empty() || n[0] == '.' || std::find(g_names.begin(), g_names.end(), n) != g_names.end()) continue;
            g_names.push_back(n);
            g_dirs.push_back(d.string());
        }
    }
    WG_LOG_INFO("Themes: %zu gefunden (Ordner: %s)", g_names.size() - 1, userDir().c_str());
}

const std::vector<std::string>& Theme::names() { return g_names; }

void Theme::select(const std::string& name) {
    g_current = 0;
    for (size_t i = 0; i < g_names.size(); ++i) if (g_names[i] == name) g_current = (int)i;
}

const std::string& Theme::current() { return g_names[(size_t)g_current]; }
int Theme::currentIndex() { return g_current; }

std::string Theme::file(const std::string& rel) {
    if (g_current > 0) {
        std::error_code ec;
        const fs::path p = fs::path(g_dirs[(size_t)g_current]) / rel;
        if (fs::exists(p, ec)) return p.string();
    }
    return (fs::path(g_assets) / rel).string();
}

} // namespace wg
