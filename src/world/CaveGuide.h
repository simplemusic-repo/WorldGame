#pragma once
// Orientierung unter der Erde: sucht den Weg zum nächsten Ausgang (Breitensuche über begehbare
// Blöcke), merkt sich die gesehenen Gänge für die Höhlenkarte und führt das Glühwürmchen.
#include "core/Types.h"
#include <glm/glm.hpp>
#include <unordered_set>
#include <vector>

namespace wg {

class VoxelWorld;

class CaveGuide {
public:
    void update(f32 dt, const glm::vec3& feet, bool underground, const VoxelWorld& vox);
    void reset();
    // Erreichbar? Breitensuche über geladene Blöcke: 1 = mit draußen verbunden (oder großes Netz),
    // 0 = abgeschlossener Hohlraum, -1 = noch nicht geladen
    static int connected(const glm::ivec3& feet, const VoxelWorld& vox);
    bool findExit(const glm::vec3& feet, const VoxelWorld& vox) { search(feet, vox); return !m_path.empty(); }   // Test

    [[nodiscard]] bool underground() const { return m_under; }
    [[nodiscard]] bool hasExit() const { return m_under && !m_path.empty(); }
    [[nodiscard]] glm::vec3 draft() const { return m_draft; }          // Luftzug: Richtung zum Ausgang (Einheitsvektor, waagerecht)
    [[nodiscard]] const std::vector<glm::ivec3>& path() const { return m_path; }   // vom Spieler zum Ausgang

    // Höhlenkarte: gesehene Bodenzellen (x, z)
    [[nodiscard]] const std::vector<glm::ivec2>& seen() const { return m_seenList; }

    // Glühwürmchen: fliegt den Weg zum Ausgang voraus und wartet auf einen
    bool toggleWisp(const glm::vec3& head);   // false: kein Ausgang gefunden
    [[nodiscard]] bool wispOn() const { return m_wispOn; }
    [[nodiscard]] glm::vec3 wispPos() const { return m_wisp; }

private:
    void search(const glm::vec3& feet, const VoxelWorld& vox);

    bool m_under = false;
    f32 m_timer = 0.f;
    std::vector<glm::ivec3> m_path;
    glm::vec3 m_draft{ 0.f };
    std::unordered_set<i64> m_seen;
    std::vector<glm::ivec2> m_seenList;

    bool m_wispOn = false;
    glm::vec3 m_wisp{ 0.f };
    f32 m_wispT = 0.f, m_wispBob = 0.f;
    size_t m_wispIdx = 0;
    glm::vec3 m_feet{ 0.f };
};

} // namespace wg
