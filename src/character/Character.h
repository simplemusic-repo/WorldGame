#pragma once
#include "MeshBuilder.h"
#include "core/Types.h"

#include <array>
#include <bgfx/bgfx.h>
#include <glm/glm.hpp>
#include <string>
#include <vector>

// ─────────────────────────────────────────────────────────────
//  Character.h  –  Spielfigur aus austauschbaren Teilen
//
//  Eine Figur = Grundkörper + Ausrüstung in Slots (wie WoW/Zelda).
//  Jedes Teil hängt an einem Knochen und bewegt sich mit ihm.
//  equip() ersetzt ein Teil im jeweiligen Slot.
// ─────────────────────────────────────────────────────────────

namespace wg {

enum class Bone : u8 { Root, Head, ArmL, ArmR, FootL, FootR, Count };
enum class Slot : u8 { Body, Hair, Robe, Feet, Hat, Count };

struct ItemPart {
    Bone bone = Bone::Root;
    bgfx::VertexBufferHandle vb = BGFX_INVALID_HANDLE;
    bgfx::IndexBufferHandle  ib = BGFX_INVALID_HANDLE;
};

struct Item {
    std::string name;
    Slot slot = Slot::Body;
    std::vector<ItemPart> parts;

    void destroy();
};

// Baut aus Mesh-Daten je Knochen ein GPU-fähiges Item
Item makeItem(const std::string& name, Slot slot,
              const std::array<MeshData, (size_t)Bone::Count>& meshes);

class Character {
public:
    ~Character();
    // Grafikdaten freigeben – muss VOR dem Abschalten der Grafik passieren
    void release();

    void equip(Item item);        // ersetzt das Teil im Slot
    void unequip(Slot slot);
    [[nodiscard]] const Item* equipped(Slot s) const { return &m_items[(size_t)s]; }

    // speed: aktuelle Laufgeschwindigkeit (m/s), airborne: springt gerade
    void update(f32 dt, f32 speed, bool airborne);

    // world: Position + Blickrichtung der Figur
    // groundY: Bodenhöhe unter der Figur – der Schatten bleibt dort liegen
    void draw(bgfx::ViewId view, bgfx::ProgramHandle program, const glm::mat4& world, f32 groundY);

private:
    std::array<Item, (size_t)Slot::Count> m_items;
    std::array<glm::mat4, (size_t)Bone::Count> m_bones{};
    ItemPart m_shadow;
    f32 m_phase = 0.f, m_time = 0.f, m_swing = 0.f;
};

// ── Gnom ─────────────────────────────────────────────────────
// Gelenkpunkte (Modellraum, Meter, Gesicht zeigt nach +z)
namespace joints {
inline const glm::vec3 kNeck     { 0.00f, 0.58f, 0.f };
inline const glm::vec3 kShoulderL{ 0.13f, 0.53f, 0.f };
inline const glm::vec3 kShoulderR{-0.13f, 0.53f, 0.f };
inline const glm::vec3 kHipL     { 0.08f, 0.25f, 0.f };
inline const glm::vec3 kHipR     {-0.08f, 0.25f, 0.f };
} // namespace joints

namespace gnome {
using Meshes = std::array<MeshData, (size_t)Bone::Count>;

// reine Geometrie (GnomeParts.cpp) – ohne Grafikkarte nutzbar, z. B. für Vorschaubilder
Meshes bodyMeshes();
Meshes hairMeshes(const glm::vec3& color);       // Gnomin: Zöpfe
Meshes maleHairMeshes(const glm::vec3& color);   // Gnom: Stachelhaar + Bart
Meshes robeMeshes(const glm::vec3& main, const glm::vec3& trim);
Meshes bootsMeshes(const glm::vec3& color);

// fertige, austauschbare Items (lädt auf die GPU)
Item body();                                            // Haut, Gesicht, Hände
Item hair(const glm::vec3& color);
Item maleHair(const glm::vec3& color);
Item robe(const glm::vec3& main, const glm::vec3& trim);
Item boots(const glm::vec3& color);
} // namespace gnome

} // namespace wg
