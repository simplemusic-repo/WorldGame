#pragma once
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────
//  Theme.h  –  eigene Themes der Spieler (wie Ressourcenpakete)
//
//  Ein Theme ist ein Ordner mit denselben Unterordnern und Datei-
//  namen wie „assets“ (textures/, skins/, fonts/ …). Es muss nur die
//  Dateien enthalten, die es ersetzen will – alles andere kommt aus
//  dem Standard. Gesucht wird in
//     <Benutzerordner>/WorldGame/themes/<Name>/   und
//     <Ordner des Spiels>/themes/<Name>/
//  Vorlage und Beschreibung: assets/themes/LIESMICH.txt
// ─────────────────────────────────────────────────────────────

namespace wg {

struct Theme {
    static void init(const std::string& assetsDir);       // Standard-Ordner merken, Themes suchen
    static const std::vector<std::string>& names();       // „Standard“ + gefundene Themes
    static void select(const std::string& name);          // unbekannt → Standard
    static const std::string& current();
    static int currentIndex();
    // Datei für einen Pfad relativ zu assets (z. B. "textures/grass.jpg"):
    // aus dem gewählten Theme, sonst aus dem Standard
    static std::string file(const std::string& rel);
    static std::string userDir();                          // dort legen Spieler ihre Themes ab
};

} // namespace wg
