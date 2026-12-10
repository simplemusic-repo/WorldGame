#include "PlayerController.h"
#include <SDL.h>
#include "camera/Camera.h"
#include "core/Window.h"
#include "world/WorldData.h"
#include "terrain/DetailPatch.h"
#include "vegetation/Rocks.h"
#include "vegetation/Trees.h"
#include "voxel/VoxelWorld.h"
#include <cstdlib>
#include <cstring>

namespace { constexpr float kRockStand = 0.68f; }   // cos(~47°): steiler = nicht begehbar

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <glm/gtc/matrix_transform.hpp>

namespace wg {

namespace {
constexpr f32 kPi = 3.14159265358979f;

f32 wrapAngle(f32 a) {
    while (a >  kPi) a -= 2.f * kPi;
    while (a < -kPi) a += 2.f * kPi;
    return a;
}

f32 groundY(WorldData& world, const WorldOrigin& o, const glm::vec3& p, const DetailPatch* d) {
    if (d) return d->groundY(p.x, p.z, world, o);
    f64 lat, lon;
    o.toLatLon(p, lat, lon);
    return terrainHeightAt(world, lat, lon) * o.heightScale;
}
} // namespace

void PlayerController::update(Window& win, f32 dt, WorldData& world, const WorldOrigin& origin) {
    // ── Maus ──────────────────────────────────────────────────
    // Klicks auf Leisten und Fenster drehen nie die Kamera (der Zeiger bleibt sichtbar)
    const bool lmb = !mouseBlocked && win.mouseButtonDown(SDL_BUTTON_LEFT);
    const bool rmb = !mouseBlocked && win.mouseButtonDown(SDL_BUTTON_RIGHT);
    SDL_SetRelativeMouseMode((lmb || rmb) ? SDL_TRUE : SDL_FALSE);
    i32 mdx = 0, mdy = 0;
    win.mouseRelMotion(mdx, mdy);
    if (lmb || rmb) {
        m_camYaw   -= (f32)mdx * mouseSens;
        m_camPitch  = std::clamp(m_camPitch + (f32)mdy * mouseSens, -0.95f, firstPerson ? 1.9f : 1.45f);
    }
    if (rmb) m_heading = m_camYaw;   // Figur schaut dahin, wohin die Kamera schaut
    if (firstPerson) {   // Ich-Sicht: Blick und Körper sind eins (beide Maustasten drehen, A/D drehen den Blick)
        if (lmb || rmb) m_heading = m_camYaw;
        else            m_camYaw  = m_heading;
    }

    // Zoom (WoW: Mausrad) – weich zum Ziel gleiten statt springen
    // Zoom (wie in WoW): Mausrad oder +/−
    f32 zoom = win.mouseWheel();
    if (win.keyDown(SDL_SCANCODE_KP_PLUS) || win.keyDown(SDL_SCANCODE_EQUALS) || win.keyDown(SDL_SCANCODE_RIGHTBRACKET)) zoom += dt * 4.f;
    if (win.keyDown(SDL_SCANCODE_KP_MINUS) || win.keyDown(SDL_SCANCODE_MINUS)) zoom -= dt * 4.f;
    if (zoom != 0.f)
        m_camDistTarget = std::clamp(m_camDistTarget * std::pow(0.865f, zoom), 1.2f, maxCamDist);
    m_camDist += (m_camDistTarget - m_camDist) * (1.f - std::exp(-dt * 6.f));   // weicher

    // ── Tastatur ──────────────────────────────────────────────
    // Automatisch laufen (wie in WoW): Daumentaste der Maus oder Num-Taste
    // schaltet ein/aus; W, S oder beide Maustasten beenden es
    if (win.mouseButtonPressed(SDL_BUTTON_X1) || win.mouseButtonPressed(SDL_BUTTON_X2)
        || win.keyPressed(SDL_SCANCODE_NUMLOCKCLEAR))
        m_autoRun = !m_autoRun;
    if (win.keyPressed(SDL_SCANCODE_W) || win.keyPressed(SDL_SCANCODE_S) || win.keyPressed(SDL_SCANCODE_UP)
        || win.keyPressed(SDL_SCANCODE_DOWN) || (lmb && rmb))
        m_autoRun = false;
    if (m_waitRelease) {   // gerade angekommen: noch gehaltene Tasten zählen nicht
        const bool held = win.keyDown(SDL_SCANCODE_W) || win.keyDown(SDL_SCANCODE_UP) || win.keyDown(SDL_SCANCODE_S)
                       || win.keyDown(SDL_SCANCODE_DOWN) || win.keyDown(SDL_SCANCODE_A) || win.keyDown(SDL_SCANCODE_D)
                       || win.keyDown(SDL_SCANCODE_LEFT) || win.keyDown(SDL_SCANCODE_RIGHT) || (lmb && rmb);
        if (held) { m_autoRun = false; }
        else m_waitRelease = false;
    }
    const bool hold = !m_waitRelease;
    // beide Maustasten zusammen: vorwärts laufen (wie in WoW)
    const bool w = hold && (win.keyDown(SDL_SCANCODE_W) || win.keyDown(SDL_SCANCODE_UP) || (lmb && rmb) || m_autoRun);
    const bool s = hold && (win.keyDown(SDL_SCANCODE_S) || win.keyDown(SDL_SCANCODE_DOWN));
    const bool a = hold && (win.keyDown(SDL_SCANCODE_A) || win.keyDown(SDL_SCANCODE_LEFT));
    const bool d = hold && (win.keyDown(SDL_SCANCODE_D) || win.keyDown(SDL_SCANCODE_RIGHT));
    const bool q = false, e = false;   // E öffnet jetzt die Tasche (seitwärts: rechte Maustaste + A/D)

    f32 strafe = 0.f;   // + = links
    if (rmb) { strafe += a ? 1.f : 0.f; strafe -= d ? 1.f : 0.f; }
    else     { m_heading += ((a ? 1.f : 0.f) - (d ? 1.f : 0.f)) * turnRate * dt; }
    strafe += (q ? 1.f : 0.f) - (e ? 1.f : 0.f);
    m_heading = wrapAngle(m_heading);

    const glm::vec3 fwd (std::sin(m_heading), 0.f,  std::cos(m_heading));
    const glm::vec3 left(std::cos(m_heading), 0.f, -std::sin(m_heading));
    glm::vec3 move = fwd * ((w ? 1.f : 0.f) - (s ? 0.6f : 0.f)) + left * strafe * 0.8f;
    const f32 len = glm::length(move);
    if (len > 1.f) move /= len;
    // Gehen ein/aus (wie in WoW mit „/“; auch Num-/ und die Taste rechts neben „.“)
    if (win.keyPressed(SDL_SCANCODE_SLASH) || win.keyPressed(SDL_SCANCODE_KP_DIVIDE)) m_walkMode = !m_walkMode;
    // Test (WG_AUTOWALK=walk|run|sprint): läuft von allein, für Bildvergleiche
    static const char* autoWalk = std::getenv("WG_AUTOWALK");
    if (autoWalk) { m_autoRun = true; m_walkMode = std::strcmp(autoWalk, "walk") == 0; }
    const bool sprint = win.keyDown(SDL_SCANCODE_LSHIFT) || win.keyDown(SDL_SCANCODE_RSHIFT)
                     || (autoWalk && std::strcmp(autoWalk, "sprint") == 0);
    f32 speed = sprint ? runSpeed * sprintScale : (m_walkMode ? walkSpeed : runSpeed);
    if (m_swimming) speed = std::min(speed, 2.6f) * (sprint ? 1.3f : 1.f);   // schwimmen ist langsamer
    // Figur dreht sich in die Laufrichtung (seitwärts, schräg), statt steif seitlich zu laufen;
    // rückwärts läuft sie weiter mit Blick nach vorn
    {
        f32 target = m_heading;
        if (glm::length(move) > 0.05f && glm::dot(move, fwd) > -0.2f)
            target = std::atan2(move.x, move.z);
        m_bodyYaw = wrapAngle(m_bodyYaw + wrapAngle(target - m_bodyYaw) * std::min(dt * 10.f, 1.f));
    }
    if (voxels) { moveVoxel(win, dt, move, speed, fwd); return; }
    const glm::vec3 before = m_pos;
    m_pos += move * speed * dt;
    // Steine sind fest: zu hohe Brocken versperren den Weg (man gleitet daran
    // entlang), niedrige Kanten steigt man hinauf
    if (rocks) {
        constexpr f32 kBody = 0.22f, kStep = 0.4f;
        // zu hoch – oder eine steile Felswand über den Füßen – versperrt den Weg
        auto blocked = [&](const glm::vec3& p) {
            f32 top; glm::vec3 n;
            if (!rocks->surfaceAt(p.x, p.z, kBody, top, &n)) return false;
            return top > m_pos.y + kStep || (top > m_pos.y + 0.12f && n.y < kRockStand);
        };
        if (blocked(m_pos)) {
            const glm::vec3 slideX(m_pos.x, m_pos.y, before.z), slideZ(before.x, m_pos.y, m_pos.z);
            if      (!blocked(slideX)) m_pos = slideX;
            else if (!blocked(slideZ)) m_pos = slideZ;
            else { m_pos.x = before.x; m_pos.z = before.z; }
        }
    }
    if (trees) {   // nicht durch Stämme und Felswände laufen: sanft daran entlang schieben
        glm::vec2 push;
        for (int k = 0; k < 2 && trees->blocked(m_pos.x, m_pos.z, 0.22f, &push); ++k) { m_pos.x += push.x; m_pos.z += push.y; }
    }
    const glm::vec3 vel = (m_pos - before) / std::max(dt, 1e-4f);
    m_speed     = glm::length(glm::vec2(vel.x, vel.z));
    // Animation relativ zur Körperrichtung: die Figur dreht sich in die
    // Laufrichtung, also läuft sie seitwärts/schräg ganz normal vorwärts
    const glm::vec3 bodyFwd (std::sin(m_bodyYaw), 0.f,  std::cos(m_bodyYaw));
    const glm::vec3 bodyLeft(std::cos(m_bodyYaw), 0.f, -std::sin(m_bodyYaw));
    m_fwdSpeed  = glm::dot(vel, bodyFwd);
    m_sideSpeed = glm::dot(vel, bodyLeft);

    // Kamera folgt beim Laufen und Drehen sanft hinter die Figur (wie in WoW);
    // 5.0 = halb so viel Nachziehen wie zuvor (2.5)
    const bool turning = !rmb && (a || d);
    if ((m_speed > 0.1f || turning) && !lmb && !rmb)
        m_camYaw += wrapAngle(m_heading - m_camYaw) * std::min(dt * 5.0f, 1.f);
    m_camYaw = wrapAngle(m_camYaw);

    // ── Springen + Boden ──────────────────────────────────────
    if (m_grounded && !m_swimming && win.keyPressed(SDL_SCANCODE_SPACE)) { m_vy = 8.0f; m_grounded = false; }   // ~1,8 m hoch
    m_vy -= 18.f * dt;
    m_pos.y += m_vy * dt;
    f32 g = groundY(world, origin, m_pos, ground);
    if (rocks) {   // auf einem Stein stehen
        f32 top;
        glm::vec3 n;
        if (rocks->surfaceAt(m_pos.x, m_pos.z, 0.05f, top, &n) && top > g && top <= m_pos.y + 0.45f) {
            g = top;                                    // nie im Stein stecken
            if (n.y < kRockStand) {                     // zu steil: man rutscht nach außen ab
                const glm::vec2 out(n.x, n.z);
                if (glm::length(out) > 1e-3f) {
                    const f32 steep = std::clamp((kRockStand - n.y) / 0.4f + 0.5f, 0.5f, 1.5f);
                    const glm::vec2 d = glm::normalize(out) * 4.5f * steep * dt;
                    m_pos.x += d.x; m_pos.z += d.y;
                }
            }
        }
    }
    m_groundY = g;
    // Wasser: flach → waten (man steht auf dem Grund), tief → schwimmen
    // (Figur treibt an der Oberfläche; schwimmend liegt sie flacher im Wasser)
    m_swimming = false;
    if (ground) {
        const f32 w = ground->waterY(m_pos.x, m_pos.z, world, origin);
        if (w != kNoWater && w - g > 0.78f) {
            m_swimming = true;
            const f32 target = m_speed > 0.3f ? 0.42f : 0.74f;          // Kopf/Schultern über Wasser
            m_swimSink += (target - m_swimSink) * (1.f - std::exp(-dt * 3.f));
            const f32 bob = 0.03f * std::sin(m_bobT += dt * 2.1f);       // sanftes Auf und Ab
            g = w - m_swimSink + bob;
            m_groundY = w;
        }
    }
    if (m_pos.y <= g) { m_pos.y = g; m_vy = 0.f; m_grounded = true; }
    else if (m_grounded && m_pos.y - g < 0.4f) { m_pos.y = g; m_vy = 0.f; }  // bergab am Boden bleiben
    else m_grounded = false;
}

// ── Blockwelt: Quader der Figur gegen feste Blöcke ─────────
namespace { constexpr f32 kBodyR = 0.27f, kBodyH = 1.25f; }

bool PlayerController::hitsBlocks(const glm::vec3& p) const {
    const i32 x0 = (i32)std::floor(p.x - kBodyR), x1 = (i32)std::floor(p.x + kBodyR);
    const i32 z0 = (i32)std::floor(p.z - kBodyR), z1 = (i32)std::floor(p.z + kBodyR);
    const i32 y0 = (i32)std::floor(p.y + 0.01f), y1 = (i32)std::floor(p.y + kBodyH);
    for (i32 y = y0; y <= y1; ++y)
        for (i32 z = z0; z <= z1; ++z)
            for (i32 x = x0; x <= x1; ++x) {
                const u8 b = voxels->blockAt(x, y, z);
                if (!isSolid(b)) continue;
                if ((f32)y + solidHeightAt(b, p.x - (f32)x, p.z - (f32)z) > p.y + 0.01f) return true;   // Halbblock/Rampe: nur bis zur Oberfläche fest
            }
    return false;
}

// höchste Oberkante der festen Blöcke unter/an der Figur im Bereich [p.y − 0,02 … p.y + bis]
f32 PlayerController::topUnder(const glm::vec3& p, f32 upTo) const {
    const i32 x0 = (i32)std::floor(p.x - kBodyR), x1 = (i32)std::floor(p.x + kBodyR);
    const i32 z0 = (i32)std::floor(p.z - kBodyR), z1 = (i32)std::floor(p.z + kBodyR);
    f32 top = -1e9f;
    for (i32 y = (i32)std::floor(p.y - 0.02f); y <= (i32)std::floor(p.y + upTo); ++y)
        for (i32 z = z0; z <= z1; ++z)
            for (i32 x = x0; x <= x1; ++x) {
                const u8 b = voxels->blockAt(x, y, z);
                if (isSolid(b)) top = std::max(top, (f32)y + solidHeightAt(b, p.x - (f32)x, p.z - (f32)z));
            }
    return top;
}

void PlayerController::moveVoxel(Window& win, f32 dt, const glm::vec3& move, f32 speed, const glm::vec3& fwd) {
    // in der Erde gelandet (Teleport, Gelände erst danach geladen/angepasst): nach oben befreien
    if (hitsBlocks(m_pos)) {
        const f32 t = topUnder(m_pos, 4.f);
        m_pos.y = t > m_pos.y ? t : m_pos.y + 1.f;
        m_vy = 0.f;
    }
    const glm::vec3 before = m_pos;
    const bool rmb = !mouseBlocked && win.mouseButtonDown(SDL_BUTTON_RIGHT), lmb = !mouseBlocked && win.mouseButtonDown(SDL_BUTTON_LEFT);
    // waagerecht, Achse für Achse; eine Blockstufe steigt man von selbst hinauf
    const glm::vec3 dv = move * speed * dt;
    for (int ax = 0; ax < 2; ++ax) {
        glm::vec3 np = m_pos;
        if (ax == 0) np.x += dv.x; else np.z += dv.z;
        if (!hitsBlocks(np)) { m_pos = np; continue; }
        const glm::vec3 up = np + glm::vec3(0.f, 1.0f, 0.f);
        if ((m_grounded || m_swimming) && !hitsBlocks(up) && !hitsBlocks(m_pos + glm::vec3(0.f, 1.0f, 0.f))) {
            f32 ny = topUnder(np, 1.0f);                      // genau auf die Stufe (ganz oder halb)
            if (ny < np.y || ny > np.y + 1.01f) ny = std::floor(np.y + 0.01f) + 1.f;
            m_stepOff -= ny - m_pos.y;
            m_pos = glm::vec3(np.x, ny, np.z);
        }
    }
    // Wasser (wie in WoW):
    //  - an der Oberfläche bleibt man oben, auch wenn die Kamera nach unten schaut; abtauchen nur bewusst:
    //    mit beiden Maustasten vorwärts und dabei nach unten schauen
    //  - unter Wasser lenkt der Blick: vorwärts + nach unten = tiefer, vorwärts + nach oben = höher;
    //    ohne Eingabe bleibt man auf der Tiefe
    //  - Leertaste steigt auf, X sinkt ab
    // Wasserspiegel und Grund an der Figur (Spiegel liegt 0,1 unter der Blockoberkante)
    const i32 wx = (i32)std::floor(m_pos.x), wz = (i32)std::floor(m_pos.z);
    const i32 waistY = (i32)std::floor(m_pos.y + 0.3f);
    bool inWater = voxels->blockAt(wx, waistY, wz) == BWater;
    f32 surface = 0.f, depth = 0.f;
    if (inWater) {
        i32 t = waistY;
        while (t < waistY + 64 && voxels->blockAt(wx, t + 1, wz) == BWater) ++t;
        i32 b = waistY;
        while (b > waistY - 64 && voxels->blockAt(wx, b - 1, wz) == BWater) --b;
        surface = (f32)t + 0.9f;
        depth = surface - (f32)b;
        // flaches Wasser: waten (stehen auf dem Grund), erst ab gut einem Meter Tiefe schwimmen
        if (depth < 1.05f) inWater = false;
    }
    m_swimming = inWater;
    if (m_swimming) {
        constexpr f32 kFloat = 0.62f;                       // so tief liegt die Figur an der Oberfläche
        const f32 floatY = surface - kFloat;
        const bool head = m_pos.y < floatY - 0.35f;         // deutlich unter der Oberfläche = getaucht
        const bool fwdIn = glm::dot(move, fwd) > 0.3f;
        const f32 look = m_camPitch - 0.35f;   // 0 = waagerecht (Grundstellung der Kamera), > 0 = nach unten
        // abwärts schon bei leichtem Blick nach unten, aufwärts erst, wenn man deutlich über den Horizont schaut
        const bool steer = fwdIn && (look > 0.12f || look < -0.30f);
        const f32 steerV = -std::sin(look > 0.f ? look : look + 0.18f) * speed * 1.1f;
        f32 target = 0.f;
        bool floating = false;
        if (head) {
            if (steer) target = steerV;
            if (win.keyDown(SDL_SCANCODE_SPACE)) target = 2.6f;
            if (win.keyDown(SDL_SCANCODE_X)) target = -2.6f;
            if (target > 0.f && m_pos.y + target * dt > floatY) floating = true;   // auftauchen: sanft an der Oberfläche halten
        } else {
            const bool dive = (steer && look > 0.f && lmb && rmb) || win.keyDown(SDL_SCANCODE_X);
            if (dive) target = win.keyDown(SDL_SCANCODE_X) ? -2.6f : steerV;
            else floating = true;
            if (win.keyPressed(SDL_SCANCODE_SPACE)) { target = 6.5f; floating = false; }   // aus dem Wasser springen (an Ufer und Stufen)
        }
        if (floating) {
            // ruhig auf der Höhe treiben: Geschwindigkeit proportional zum Abstand, ohne Hin- und Herschalten
            target = std::clamp((floatY - m_pos.y) * 3.5f, -2.f, 2.f);
            if (std::abs(floatY - m_pos.y) < 0.004f) { m_pos.y = floatY; target = 0.f; m_vy = 0.f; }
        }
        if (floating) m_vy = target;   // direkt (verzögert würde es nachschwingen = Auf und Ab)
        else m_vy += (target - m_vy) * (1.f - std::exp(-dt * (target > 4.f ? 20.f : 4.f)));
    } else {
        if (m_grounded && win.keyPressed(SDL_SCANCODE_SPACE)) { m_vy = 7.6f; m_grounded = false; }   // gut 1,2 m hoch
        m_vy -= 24.f * dt;
        m_vy = std::max(m_vy, -40.f);
    }
    glm::vec3 np = m_pos + glm::vec3(0.f, m_vy * dt, 0.f);
    if (hitsBlocks(np)) {
        if (m_vy < 0.f) {   // landen: auf der Oberkante (Halbblock 0,5)
            const f32 t = topUnder(np, 0.6f);
            np.y = t > -1e8f ? t : std::floor(np.y + 0.01f) + 1.f;
            if (hitsBlocks(np)) np.y = m_pos.y;
            m_grounded = true;
        }
        else            { np.y = m_pos.y; }
        m_vy = 0.f;
    } else {
        m_grounded = hitsBlocks(np - glm::vec3(0.f, 0.06f, 0.f)) && m_vy <= 0.f;
        if (m_grounded) {   // fest auf der Oberkante stehen (sonst sinkt die Figur jedes Bild ein Stück ein und zittert)
            // auch wenn sie schon minimal eingesunken ist: bei hoher Bildrate sank sie sonst einige Bilder lang
            // um ~1 cm ein, bis die Kollision griff, und schnappte dann zurück (Zittern im Stand)
            const f32 t = topUnder(np - glm::vec3(0.f, 0.06f, 0.f), 0.14f);
            if (t > -1e8f && std::abs(np.y - t) < 0.07f) { np.y = t; m_vy = 0.f; }
        }
    }
    m_pos = np;
    // nicht auf der Kante in der Luft stehen: trägt nur der Rand des Körpers (Mitte über Luft),
    // rutscht die Figur weich von der Kante herunter
    if (m_grounded && !m_swimming) {
        const i32 by = (i32)std::floor(m_pos.y - 0.05f);
        constexpr f32 kFoot = 0.10f;
        bool center = false;
        for (f32 dz : { -kFoot, kFoot })
            for (f32 dx : { -kFoot, kFoot })
                if (voxels->solidAt((i32)std::floor(m_pos.x + dx), by, (i32)std::floor(m_pos.z + dz))) center = true;
        if (!center) {
            glm::vec2 push(0.f); int n = 0;   // weg von den tragenden Blöcken
            for (i32 z = (i32)std::floor(m_pos.z - kBodyR); z <= (i32)std::floor(m_pos.z + kBodyR); ++z)
                for (i32 x = (i32)std::floor(m_pos.x - kBodyR); x <= (i32)std::floor(m_pos.x + kBodyR); ++x)
                    if (voxels->solidAt(x, by, z)) { push += glm::vec2(m_pos.x - ((f32)x + 0.5f), m_pos.z - ((f32)z + 0.5f)); ++n; }
            if (n > 0 && glm::length(push) > 1e-4f) {
                const glm::vec2 d = glm::normalize(push) * 3.0f * dt;
                const glm::vec3 tryP(m_pos.x + d.x, m_pos.y + 0.02f, m_pos.z + d.y);
                if (!hitsBlocks(tryP)) { m_pos.x = tryP.x; m_pos.z = tryP.z; }
            }
            m_grounded = false;   // fällt, sobald der Rand nicht mehr trägt
        }
    }
    if (m_grounded) m_groundY = m_pos.y;
    m_stepOff *= std::exp(-dt * 14.f);
    if (std::abs(m_stepOff) < 1e-3f) m_stepOff = 0.f;

    const glm::vec3 vel = (m_pos - before) / std::max(dt, 1e-4f);
    m_speed = glm::length(glm::vec2(vel.x, vel.z));
    const glm::vec3 bodyFwd (std::sin(m_bodyYaw), 0.f,  std::cos(m_bodyYaw));
    const glm::vec3 bodyLeft(std::cos(m_bodyYaw), 0.f, -std::sin(m_bodyYaw));
    m_fwdSpeed  = glm::dot(vel, bodyFwd);
    m_sideSpeed = glm::dot(vel, bodyLeft);
    const bool turning = !rmb && (win.keyDown(SDL_SCANCODE_A) || win.keyDown(SDL_SCANCODE_D));
    if ((m_speed > 0.1f || turning) && !lmb && !rmb)
        m_camYaw += wrapAngle(m_heading - m_camYaw) * std::min(dt * 5.0f, 1.f);
    m_camYaw = wrapAngle(m_camYaw);
    (void)fwd;
}

void PlayerController::applyCamera(Camera& cam, WorldData& world, const WorldOrigin& origin) const {
    // Test (WG_CAMHIGH="höhe,neigung"): Kamera hoch über der Figur, um die Landschaft zu beurteilen
    static const char* camHigh = std::getenv("WG_CAMHIGH");
    if (camHigh) {
        f32 hh = 60.f, pt = 0.18f;
        std::sscanf(camHigh, "%f,%f", &hh, &pt);
        const glm::vec3 fw(std::sin(m_camYaw), 0.f, std::cos(m_camYaw));
        const glm::vec3 eye = m_pos + glm::vec3(0.f, hh, 0.f) - fw * hh * 0.5f;
        cam.lookAt(eye, eye + glm::normalize(fw * std::cos(pt) - glm::vec3(0.f, std::sin(pt), 0.f)));
        return;
    }
    if (firstPerson) {   // Ich-Sicht: Augen im Kopf der Figur, Neigung 0,35 = waagerecht
        const f32 pt = m_camPitch - 0.35f;
        const glm::vec3 dir(std::sin(m_camYaw) * std::cos(pt), -std::sin(pt), std::cos(m_camYaw) * std::cos(pt));
        const glm::vec3 eye = visualPos() + glm::vec3(0.f, 1.12f, 0.f) + glm::vec3(dir.x, 0.f, dir.z) * 0.08f;
        cam.lookAt(eye, eye + dir);
        return;
    }
    glm::vec3 target = visualPos() + glm::vec3(0.f, voxels ? 1.15f : 0.75f, 0.f);
    // Kamerahöhe und -abstand weich nachführen (kleine Höhenwechsel und Sichtlinien-Treffer zucken nicht)
    const u64 nowT = SDL_GetTicks64();
    const f32 cdt = m_camT ? std::min((f32)(nowT - m_camT) / 1000.f, 0.1f) : 0.f;
    m_camT = nowT;
    if (std::isnan(m_camTy) || std::abs(target.y - m_camTy) > 3.f) m_camTy = target.y;
    m_camTy += (target.y - m_camTy) * (1.f - std::exp(-cdt * 14.f));
    target.y = m_camTy;
    // Test (WG_CAMSIDE=1): Kamera seitlich, um Animationen zu prüfen
    static const f32 side = std::getenv("WG_CAMSIDE") ? (std::atoi(std::getenv("WG_CAMSIDE")) == 2 ? 3.1416f : 1.5708f) : 0.f;
    const f32 yaw = m_camYaw + side;
    // weiter nach oben schauen: die Kamera bleibt dann unten hinter der Figur
    // und neigt nur den Blick (hohe Bäume und Berge ganz ansehen)
    const f32 posPitch = std::max(m_camPitch, -0.25f);
    const glm::vec3 look(std::sin(yaw) * std::cos(posPitch),
                         -std::sin(posPitch),
                         std::cos(yaw) * std::cos(posPitch));
    const glm::vec3 lookView(std::sin(yaw) * std::cos(m_camPitch),
                             -std::sin(m_camPitch),
                             std::cos(yaw) * std::cos(m_camPitch));
    // Kamera nie durch den Berg: entlang der Sichtlinie prüfen und bei
    // Bedarf näher an die Figur heranrücken
    f32 dist = m_camDist;
    for (int k = 1; k <= 24; ++k) {
        const f32 d = m_camDist * (f32)k / 24.f;
        const glm::vec3 p = target - look * d;
        if (voxels) {
            if (voxels->solidAt((i32)std::floor(p.x), (i32)std::floor(p.y), (i32)std::floor(p.z))) { dist = std::max(d - m_camDist / 24.f - 0.15f, 0.5f); break; }
            continue;
        }
        f32 gy = groundY(world, origin, p, ground);
        f32 rt;   // auch Felsen versperren die Sicht
        if (rocks && rocks->surfaceAt(p.x, p.z, 0.f, rt)) gy = std::max(gy, rt);
        if (p.y < gy + 0.35f) { dist = std::max(d - m_camDist / 24.f, 0.6f); break; }
    }
    if (m_camDistS < 0.f || dist < m_camDistS) m_camDistS = dist;                    // näher: sofort (nicht durch Wände)
    else m_camDistS += (dist - m_camDistS) * (1.f - std::exp(-cdt * 4.f));          // weiter weg: sanft
    dist = m_camDistS;
    glm::vec3 eye = target - look * dist;
    if (!voxels) eye.y = std::max(eye.y, groundY(world, origin, eye, ground) + 0.3f);   // nicht in den Boden
    cam.lookAt(eye, m_camPitch < posPitch ? eye + lookView * std::max(dist, 1.f) : target);
}

glm::mat4 PlayerController::worldMatrix() const {
    return glm::rotate(glm::translate(glm::mat4(1.f), visualPos()), m_bodyYaw, glm::vec3(0, 1, 0));
}

} // namespace wg
