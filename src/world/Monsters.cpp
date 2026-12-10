#include "world/Monsters.h"
#include "voxel/VoxelWorld.h"

#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdlib>

namespace wg {

namespace {

constexpr f32 kPi = 3.14159265f;
constexpr f32 kGoblinScale = 0.82f, kGuardScale = 1.28f;
constexpr f32 kGuardR = 220.f, kGuardDrop = 320.f;

inline u32 xs(u32& s) { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
inline f32 rnd(u32& s) { return (f32)(xs(s) & 0xFFFFFF) / 16777216.f; }
inline f32 angDiff(f32 a, f32 b) { f32 d = std::fmod(a - b + kPi, 2.f * kPi); if (d < 0) d += 2.f * kPi; return d - kPi; }
inline i64 cellKey(i32 cx, i32 cz) { return ((i64)cx << 32) ^ (i64)(u32)cz; }

} // namespace

bool Monsters::init(const std::string& goblinSkin, const std::string& monsterSkin) {
    bool ok = m_model[0].loadCreature(goblinSkin, false, 1, true, kGoblinScale);
    ok = m_model[1].loadCreature(goblinSkin, true, 1, true, kGoblinScale) && ok;
    ok = m_model[2].loadCreature(monsterSkin, false, 2, false, kGuardScale) && ok;
    ok = m_model[3].loadCreature(monsterSkin, true, 2, false, kGuardScale) && ok;
    return ok;
}

void Monsters::release() {
    for (BlockFigure& f : m_model) f.release();
}

// ── Bewegung: waagerecht mit Blöcken als Hindernis, eine Stufe hinauf, Schwerkraft ──
bool Monsters::moveTo(Mon& m, const glm::vec3& dir, f32 speed, f32 dt, const VoxelWorld& vox) {
    const f32 h = m.kind == Goblin ? 1.1f : 1.7f;
    auto blocked = [&](const glm::vec3& p) {
        for (f32 y = p.y + 0.05f; y < p.y + h; y += 0.9f)
            for (const f32 ox : { -0.22f, 0.22f })
                for (const f32 oz : { -0.22f, 0.22f })
                    if (vox.solidAt((i32)std::floor(p.x + ox), (i32)std::floor(y), (i32)std::floor(p.z + oz))) return true;
        return false;
    };
    glm::vec3 np = m.pos + dir * speed * dt;
    if (!blocked(np)) { m.pos = np; return true; }
    const glm::vec3 up = np + glm::vec3(0.f, 1.f, 0.f);   // Stufe
    if (m.grounded && !blocked(up) && !blocked(m.pos + glm::vec3(0.f, 1.f, 0.f))) { m.pos = up; return true; }
    return false;
}

void Monsters::physics(Mon& m, f32 dt, const VoxelWorld& vox) {
    // Boden unter den Füßen suchen
    const i32 bx = (i32)std::floor(m.pos.x), bz = (i32)std::floor(m.pos.z);
    i32 fy = INT_MIN;
    for (i32 y = (i32)std::floor(m.pos.y + 0.5f); y > (i32)std::floor(m.pos.y) - 6; --y)
        if (vox.solidAt(bx, y, bz)) { fy = y + 1; break; }
    if (fy == INT_MIN) { m.vy -= 18.f * dt; m.pos.y += m.vy * dt; m.grounded = false; return; }
    if (m.pos.y > (f32)fy + 0.01f || m.vy > 0.f) {
        m.vy -= 18.f * dt;
        m.pos.y += m.vy * dt;
        if (m.pos.y <= (f32)fy) { m.pos.y = (f32)fy; m.vy = 0.f; m.grounded = true; }
        else m.grounded = false;
    } else { m.pos.y = (f32)fy; m.vy = 0.f; m.grounded = true; }
}

void Monsters::update(f32 dt, const glm::vec3& player, f32 skyF, const VoxelWorld& vox, f64 originKey) {
    if (originKey != m_originKey) { m_originKey = originKey; clear(); }

    // Wächter an den Stolleneingängen in der Nähe
    {
        const f32 cs = (f32)VoxelWorld::kAditCellSize;
        const i32 pcx = (i32)std::floor(player.x / cs), pcz = (i32)std::floor(player.z / cs);
        const i32 R = (i32)std::ceil(kGuardR / cs);
        int made = 0;
        for (i32 cz = pcz - R; cz <= pcz + R && made < 1; ++cz)
            for (i32 cx = pcx - R; cx <= pcx + R && made < 1; ++cx) {
                const i64 k = cellKey(cx, cz);
                if (m_cells.count(k)) continue;
                m_cells.insert(k);
                ++made;   // je Bild höchstens eine Zelle prüfen (die Stollen kosten eine Geländerechnung)
                glm::vec3 mouth; glm::vec2 d;
                if (!vox.aditInCell(cx, cz, mouth, d)) continue;
                u32 r = (u32)(cx * 73856093) ^ (u32)(cz * 19349663) ^ 0x9E37u;
                if (rnd(r) > 0.7f) continue;   // nicht jeder Eingang ist bewacht
                Mon g;
                g.kind = Guardian; g.model = 2 + (int)(xs(r) % 2u); g.state = Stand; g.cell = k; g.seed = rnd(r) * 10.f;
                const glm::vec2 side(d.y, -d.x);
                const f32 sd = rnd(r) < 0.5f ? -1.f : 1.f;
                g.pos = glm::vec3(mouth.x - d.x * 1.2f + side.x * sd * 2.4f, mouth.y, mouth.z - d.y * 1.2f + side.y * sd * 2.4f);
                g.yaw = g.faceYaw = std::atan2(-d.x, -d.y);   // schaut aus dem Stollen hinaus
                m_list.push_back(g);
            }
        // weit weg: vergessen
        for (auto it = m_list.begin(); it != m_list.end();) {
            const glm::vec2 dd(it->pos.x - player.x, it->pos.z - player.z);
            if (it->kind == Guardian && it->cell != -1 && glm::dot(dd, dd) > kGuardDrop * kGuardDrop) {
                m_cells.erase(it->cell);
                it = m_list.erase(it);
            } else ++it;
        }
    }

    // Goblin an den Höhleneingängen: kommt man nah, springt einer heraus, macht Buh und rennt wieder hinein
    for (auto& [k, t] : m_doorUsed) t -= dt;
    if ((m_doorCheck -= dt) <= 0.f && skyF > 0.6f) {
        m_doorCheck = 0.4f;
        const bool busy = std::any_of(m_list.begin(), m_list.end(), [](const Mon& m) { return m.kind == Goblin && m.doorway; });
        auto tryDoor = [&](i64 key, const glm::vec3& mouth, const glm::vec2& d, bool adit) {
            if (busy) return false;
            const glm::vec2 pd(player.x - mouth.x, player.z - mouth.z);
            if (glm::dot(pd, pd) > 10.f * 10.f || glm::dot(pd, pd) < 2.5f * 2.5f) return false;
            if (auto it = m_doorUsed.find(key); it != m_doorUsed.end() && it->second > 0.f) return false;
            m_doorUsed[key] = 45.f;
            Mon g;
            g.kind = Goblin; g.model = rnd(m_rng) < 0.5f ? 0 : 1; g.state = Approach; g.cell = -3; g.seed = rnd(m_rng) * 10.f; g.doorway = true;
            const glm::vec3 in(d.x, 0.f, d.y);   // in die Höhle hinein
            g.pos = mouth + in * (adit ? 4.f : 3.5f);
            g.pos.y = adit ? mouth.y : (f32)vox.groundTop((i32)std::floor(g.pos.x), (i32)std::floor(g.pos.z)) + 1.f;
            g.target = mouth - in * 1.2f;
            g.target.y = player.y;
            g.flee = in;
            g.yaw = std::atan2(-in.x, -in.z);
            m_list.push_back(g);
            return true;
        };
        const f32 rc = (f32)VoxelWorld::kRampCellSize;
        for (i32 cz = (i32)std::floor(player.z / rc) - 1; cz <= (i32)std::floor(player.z / rc) + 1; ++cz)
            for (i32 cx = (i32)std::floor(player.x / rc) - 1; cx <= (i32)std::floor(player.x / rc) + 1; ++cx) {
                glm::vec2 m, d;
                if (!VoxelWorld::rampMouth(cx, cz, m, d)) continue;
                const glm::vec3 mouth(m.x, (f32)vox.groundTop((i32)std::floor(m.x), (i32)std::floor(m.y)) + 1.f, m.y);
                tryDoor(cellKey(cx, cz) * 3 + 1, mouth, d, false);
            }
        const f32 ac = (f32)VoxelWorld::kAditCellSize;
        for (i32 cz = (i32)std::floor(player.z / ac) - 1; cz <= (i32)std::floor(player.z / ac) + 1; ++cz)
            for (i32 cx = (i32)std::floor(player.x / ac) - 1; cx <= (i32)std::floor(player.x / ac) + 1; ++cx) {
                glm::vec3 mouth; glm::vec2 d;
                if (vox.aditInCell(cx, cz, mouth, d)) tryDoor(cellKey(cx, cz) * 3 + 2, mouth, d, true);
            }
    }

    // Goblin: tief in der Höhle lauert ab und zu einer, ein Stück weg im Dunkeln
    const bool goblinActive = std::any_of(m_list.begin(), m_list.end(), [](const Mon& m) { return m.kind == Goblin; });
    if (!goblinActive && skyF < 0.35f) {
        m_goblinCool -= dt;
        if (m_goblinCool <= 0.f) {
            m_goblinCool = 25.f + rnd(m_rng) * 35.f;
            for (int tries = 0; tries < 24; ++tries) {
                const f32 a = rnd(m_rng) * 2.f * kPi, dist = 9.f + rnd(m_rng) * 7.f;
                const i32 x = (i32)std::floor(player.x + std::sin(a) * dist), z = (i32)std::floor(player.z + std::cos(a) * dist);
                const i32 top = vox.groundTop(x, z);
                const i32 f = vox.caveFloor(x, z, top);
                if (f == INT_MIN || std::abs((f32)f - player.y) > 3.f) continue;
                Mon g;
                g.kind = Goblin; g.model = rnd(m_rng) < 0.5f ? 0 : 1; g.state = Approach; g.cell = -2; g.seed = rnd(m_rng) * 10.f;
                g.pos = { (f32)x + 0.5f, (f32)f, (f32)z + 0.5f };
                g.yaw = std::atan2(player.x - g.pos.x, player.z - g.pos.z);
                m_list.push_back(g);
                break;
            }
        }
    }

    for (Mon& m : m_list) {
        m.t += dt;
        const glm::vec3 to = player - m.pos;
        const f32 dist = std::sqrt(to.x * to.x + to.z * to.z);
        const glm::vec3 dirTo = dist > 1e-3f ? glm::vec3(to.x / dist, 0.f, to.z / dist) : glm::vec3(0.f, 0.f, 1.f);
        f32 speed = 0.f;
        if (m.kind == Guardian) {
            // lieb: schaut der Figur nach, wenn sie nah ist, und winkt
            const f32 want = dist < 12.f ? std::atan2(dirTo.x, dirTo.z) : m.faceYaw;
            m.yaw += angDiff(want, m.yaw) * std::min(1.f, dt * 2.5f);
            m.timer = dist < 7.f ? std::min(1.f, m.timer + dt * 2.f) : std::max(0.f, m.timer - dt * 2.f);   // Winken an
        } else {
            switch (m.state) {
            case Lurk:   // regungslos im Dunkeln, bis man nah genug ist
                if (dist < 9.f && !std::getenv("WG_GOBLINFREEZE")) { m.state = Approach; m.timer = 0.f; }
                break;
            case Approach: {   // schnell heran (am Eingang: nur bis vor die Tür)
                glm::vec3 go = dirTo;
                f32 left = dist;
                if (m.doorway) {
                    const glm::vec3 tt = m.target - m.pos;
                    left = std::sqrt(tt.x * tt.x + tt.z * tt.z);
                    go = left > 1e-3f ? glm::vec3(tt.x / left, 0.f, tt.z / left) : dirTo;
                }
                m.yaw += angDiff(std::atan2(go.x, go.z), m.yaw) * std::min(1.f, dt * 12.f);
                speed = 6.2f;
                if (!moveTo(m, go, speed, dt, vox)) speed = 0.f;
                m.timer += dt;
                if (dist < 2.1f || (m.doorway && left < 0.7f) || m.timer > (m.doorway ? 3.f : 5.f)) { m.state = Scare; m.timer = 0.f; m.vy = 4.2f; m.grounded = false; }   // Sprung!
                break;
            }
            case Scare:   // Buh! – Arme hoch, Hüpfer, dann weg
                m.yaw += angDiff(std::atan2(dirTo.x, dirTo.z), m.yaw) * std::min(1.f, dt * 12.f);
                m.timer += dt;
                if (m.timer > 0.75f) {
                    m.state = Flee; m.timer = 0.f;
                    if (!m.doorway) m.flee = -dirTo;   // am Eingang: zurück in die Höhle
                }
                break;
            case Flee: {   // ganz schnell ins Dunkle, um Ecken herum
                speed = 8.5f;
                if (!moveTo(m, m.flee, speed, dt, vox)) {
                    // anderen Weg suchen: zur Seite drehen
                    const f32 a = std::atan2(m.flee.x, m.flee.z) + (rnd(m_rng) < 0.5f ? 1.f : -1.f) * (0.6f + rnd(m_rng) * 1.4f);
                    m.flee = glm::vec3(std::sin(a), 0.f, std::cos(a));
                    if (glm::dot(m.flee, dirTo) > 0.3f) m.flee = -m.flee;
                    speed = 0.f;
                }
                m.yaw += angDiff(std::atan2(m.flee.x, m.flee.z), m.yaw) * std::min(1.f, dt * 14.f);
                m.timer += dt;
                break;
            }
            default: break;
            }
            physics(m, dt, vox);
        }
        // Lauf-Animation
        const f32 target = std::clamp(speed / 3.0f, 0.f, 1.3f);
        m.amp += (target - m.amp) * (1.f - std::exp(-dt * 10.f));
        m.run += ((speed > 5.f ? 1.f : 0.f) - m.run) * (1.f - std::exp(-dt * 6.f));
        m.air += ((m.grounded ? 0.f : 1.f) - m.air) * (1.f - std::exp(-dt * 12.f));
        m.phase += dt * speed / 0.45f * 1.5708f;
    }
    // geflohene Goblins verschwinden im Dunkeln
    m_list.erase(std::remove_if(m_list.begin(), m_list.end(), [&](const Mon& m) {
        if (m.kind != Goblin) return false;
        const f32 d = glm::distance(glm::vec2(m.pos.x, m.pos.z), glm::vec2(player.x, player.z));
        return (m.state == Flee && (d > 22.f || m.timer > (m.doorway ? 2.2f : 6.f))) || m.pos.y < player.y - 40.f || (m.state == Lurk && m.cell == -2 && d > 60.f);
    }), m_list.end());
}

glm::vec2 Monsters::collide(const glm::vec3& p, f32 r) const {
    glm::vec2 total(0.f);
    for (const Mon& m : m_list) {
        if (m.kind != Guardian || std::abs(p.y - m.pos.y) > 1.8f) continue;
        const glm::vec2 d(p.x - m.pos.x, p.z - m.pos.z);
        const f32 l = glm::length(d), R = 0.55f + r;
        if (l < R && l > 1e-4f) total += d / l * (R - l);
    }
    return total;
}

void Monsters::drawAll(bgfx::ViewId view, bgfx::ProgramHandle prog, const glm::vec3& c, f32 maxDist, bool depth) {
    for (const Mon& m : m_list) {
        const glm::vec3 d = m.pos - c;
        if (glm::dot(d, d) > maxDist * maxDist) continue;
        if (m.kind == Goblin && m.state == Lurk && depth) continue;
        BlockFigure& f = m_model[m.model];
        f32 air = m.air;
        if (m.kind == Goblin && m.state == Scare) air = 1.f;                   // Arme hoch: Buh!
        if (m.kind == Guardian) air = 0.6f * m.timer * (0.5f + 0.5f * std::sin(m.t * 6.f + m.seed));   // winkt
        f.setAnim(m.phase, m.amp, m.t + m.seed, m.run, air);
        const glm::mat4 w = glm::rotate(glm::translate(glm::mat4(1.f), m.pos), m.yaw, glm::vec3(0, 1, 0));
        if (depth) f.drawDepth(view, prog, w);
        else f.draw(view, prog, w);
    }
}

void Monsters::draw(bgfx::ViewId view, bgfx::ProgramHandle prog, const glm::vec3& cam, f32 maxDist) {
    drawAll(view, prog, cam, maxDist, false);
}

void Monsters::drawDepth(bgfx::ViewId view, bgfx::ProgramHandle prog, const glm::vec3& center, f32 radius) {
    drawAll(view, prog, center, radius, true);
}

void Monsters::spawnShowcase(const glm::vec3& player, f32 heading, const VoxelWorld& vox) {
    const glm::vec3 fwd(std::sin(heading), 0.f, std::cos(heading)), side(std::cos(heading), 0.f, -std::sin(heading));
    auto ground = [&](glm::vec3 p) { p.y = (f32)vox.groundTop((i32)std::floor(p.x), (i32)std::floor(p.z)) + 1.f; return p; };
    // Wächterpaar links vorn
    for (int k = 0; k < 2; ++k) {
        Mon g;
        g.kind = Guardian; g.model = 2 + k; g.state = Stand; g.cell = -1; g.seed = (f32)k * 3.f;
        g.pos = ground(player + fwd * 6.f - side * (5.f + (f32)k * 2.2f));
        g.yaw = g.faceYaw = std::atan2(player.x - g.pos.x, player.z - g.pos.z);
        m_list.push_back(g);
    }
    // ein lauernder Goblin rechts, ein Stück weg: kommt man näher, springt er einen an
    Mon g;
    g.kind = Goblin; g.model = 0; g.state = Lurk; g.cell = -2; g.seed = 1.f;
    g.pos = std::getenv("WG_GOBLINFREEZE") ? player + fwd * 2.6f : ground(player + fwd * 11.f + side * 7.f);
    g.yaw = std::atan2(player.x - g.pos.x, player.z - g.pos.z);
    m_list.push_back(g);
}

} // namespace wg
