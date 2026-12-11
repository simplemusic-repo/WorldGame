#include "world/CaveGuide.h"
#include "voxel/VoxelWorld.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <unordered_map>

namespace wg {

namespace {
inline i64 pk(i32 x, i32 y, i32 z) {
    return ((i64)(x & 0x1FFFFF) << 42) | ((i64)(y & 0x1FFFFF) << 21) | (i64)(z & 0x1FFFFF);
}
inline i64 pk2(i32 x, i32 z) { return ((i64)(u32)x << 32) | (u32)z; }
} // namespace

void CaveGuide::reset() {
    m_path.clear(); m_seen.clear(); m_seenList.clear();
    m_wispOn = false; m_under = false; m_draft = glm::vec3(0.f);
}

void CaveGuide::search(const glm::vec3& feet, const VoxelWorld& vox) {
    auto solid = [&](i32 x, i32 y, i32 z) { return vox.solidAt(x, y, z); };
    auto walk = [&](i32 x, i32 y, i32 z) { return !solid(x, y, z) && !solid(x, y + 1, z) && solid(x, y - 1, z); };
    auto sky = [&](i32 x, i32 y, i32 z) {   // unter freiem Himmel (auch: Schluchtboden)
        for (i32 k = 2; k <= 34; ++k) if (solid(x, y + k, z)) return false;
        return true;
    };
    const i32 sx = (i32)std::floor(feet.x), sz = (i32)std::floor(feet.z);
    i32 sy = INT32_MIN;
    for (const i32 dy : { 0, -1, 1, -2 }) {
        const i32 y = (i32)std::floor(feet.y + 0.02f) + dy;
        if (walk(sx, y, sz)) { sy = y; break; }
    }
    m_path.clear();
    if (sy == INT32_MIN) return;
    struct N { i32 x, y, z; u16 d; };
    std::deque<N> q;
    std::unordered_map<i64, i64> parent;
    parent.reserve(12000);
    const i64 sk = pk(sx, sy, sz);
    parent[sk] = sk;
    q.push_back({ sx, sy, sz, 0 });
    i64 goal = -1;
    static const i32 kD[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
    while (!q.empty() && parent.size() < 11000) {
        const N n = q.front(); q.pop_front();
        if (n.d <= 9) {   // nah: als gesehen merken (Höhlenkarte)
            const i64 k2 = pk2(n.x, n.z);
            if (m_seen.insert(k2).second) m_seenList.push_back({ n.x, n.z });
        }
        if (n.d > 2 && sky(n.x, n.y, n.z)) { goal = pk(n.x, n.y, n.z); break; }
        if (std::abs(n.x - sx) > 90 || std::abs(n.z - sz) > 90) continue;
        for (const auto& d : kD) {
            const i32 nx = n.x + d[0], nz = n.z + d[1];
            i32 ny = INT32_MIN;
            if (!solid(n.x, n.y + 2, n.z) && walk(nx, n.y + 1, nz)) ny = n.y + 1;   // eine Stufe hinauf
            else if (walk(nx, n.y, nz)) ny = n.y;
            else if (!solid(nx, n.y, nz) && !solid(nx, n.y + 1, nz))
                for (i32 dy = 1; dy <= 3; ++dy) {   // hinunter (höchstens drei Blöcke)
                    if (walk(nx, n.y - dy, nz)) { ny = n.y - dy; break; }
                    if (solid(nx, n.y - dy, nz)) break;
                }
            if (ny == INT32_MIN) continue;
            const i64 k = pk(nx, ny, nz);
            if (parent.count(k)) continue;
            parent[k] = pk(n.x, n.y, n.z);
            q.push_back({ nx, ny, nz, (u16)(n.d + 1) });
        }
    }
    if (goal < 0) return;
    auto unpack = [](i64 k) {
        auto sx21 = [](i64 v) { v &= 0x1FFFFF; return (i32)(v & 0x100000 ? v - 0x200000 : v); };
        return glm::ivec3(sx21(k >> 42), sx21(k >> 21), sx21(k));
    };
    for (i64 k = goal;; k = parent[k]) {
        m_path.push_back(unpack(k));
        if (k == sk || m_path.size() > 4000) break;
    }
    std::reverse(m_path.begin(), m_path.end());
}

int CaveGuide::connected(const glm::ivec3& f, const VoxelWorld& vox) {
    bool unknown = false;
    auto solid = [&](i32 x, i32 y, i32 z) {
        if (!vox.nearReady({ (f32)x + 0.5f, (f32)y, (f32)z + 0.5f })) { unknown = true; return true; }
        return vox.solidAt(x, y, z);
    };
    auto walk = [&](i32 x, i32 y, i32 z) { return !solid(x, y, z) && !solid(x, y + 1, z) && solid(x, y - 1, z); };
    auto sky = [&](i32 x, i32 y, i32 z) {
        for (i32 k = 2; k <= 34; ++k) if (solid(x, y + k, z)) return false;
        return true;
    };
    if (!vox.nearReady({ (f32)f.x + 0.5f, (f32)f.y, (f32)f.z + 0.5f })) return -1;
    if (!walk(f.x, f.y, f.z)) return 0;
    std::deque<glm::ivec3> q;
    std::unordered_set<i64> vis;
    vis.insert(pk(f.x, f.y, f.z));
    q.push_back(f);
    static const i32 kD[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
    while (!q.empty()) {
        if (vis.size() > 1600) return 1;   // großes Netz: hängt fast sicher irgendwo mit draußen zusammen
        const glm::ivec3 n = q.front(); q.pop_front();
        if (sky(n.x, n.y, n.z)) return 1;
        for (const auto& d : kD) {
            const i32 nx = n.x + d[0], nz = n.z + d[1];
            i32 ny = INT32_MIN;
            if (!solid(n.x, n.y + 2, n.z) && walk(nx, n.y + 1, nz)) ny = n.y + 1;
            else if (walk(nx, n.y, nz)) ny = n.y;
            else if (!solid(nx, n.y, nz) && !solid(nx, n.y + 1, nz))
                for (i32 dy = 1; dy <= 3; ++dy) {
                    if (walk(nx, n.y - dy, nz)) { ny = n.y - dy; break; }
                    if (solid(nx, n.y - dy, nz)) break;
                }
            if (ny == INT32_MIN) continue;
            if (vis.insert(pk(nx, ny, nz)).second) q.push_back({ nx, ny, nz });
        }
        if (unknown) return 1;   // läuft aus dem Geladenen hinaus: offen
    }
    return 0;
}

void CaveGuide::update(f32 dt, const glm::vec3& feet, bool underground, const VoxelWorld& vox) {
    m_feet = feet;
    m_under = underground;
    if (underground) {
        if ((m_timer -= dt) <= 0.f) { m_timer = 0.8f; search(feet, vox); }
    } else { m_path.clear(); m_timer = 0.f; }
    // Luftzug: zu einem Wegpunkt ein paar Schritte voraus
    glm::vec3 want(0.f);
    if (m_under && m_path.size() > 1) {
        const glm::ivec3 t = m_path[std::min<size_t>(6, m_path.size() - 1)];
        glm::vec3 d((f32)t.x + 0.5f - feet.x, 0.f, (f32)t.z + 0.5f - feet.z);
        if (glm::length(d) > 0.01f) want = glm::normalize(d);
    }
    m_draft += (want - m_draft) * std::min(1.f, dt * 2.f);

    // Glühwürmchen
    if (m_wispOn) {
        m_wispBob += dt;
        m_wispT += dt;
        const glm::vec3 head = feet + glm::vec3(0.f, 1.6f, 0.f);
        glm::vec3 target = head + glm::vec3(0.f, 0.4f, 0.f);
        if (!m_path.empty()) {
            size_t near = 0; f32 best = 1e9f;
            for (size_t i = 0; i < m_path.size(); ++i) {
                const glm::vec3 c((f32)m_path[i].x + 0.5f, (f32)m_path[i].y + 1.4f, (f32)m_path[i].z + 0.5f);
                const f32 d = glm::dot(c - m_wisp, c - m_wisp);
                if (d < best) { best = d; near = i; }
            }
            const glm::ivec3 t = m_path[std::min(near + 3, m_path.size() - 1)];
            target = glm::vec3((f32)t.x + 0.5f, (f32)t.y + 1.4f, (f32)t.z + 0.5f);
        }
        const f32 lead = glm::distance(m_wisp, head);
        const bool wait = lead > 6.5f && !m_path.empty();   // zu weit voraus: warten
        const glm::vec3 to = target - m_wisp;
        const f32 l = glm::length(to);
        if (!wait && l > 0.05f) m_wisp += to / l * std::min(l, 3.4f * dt);
        if (!m_path.empty() || m_under) m_wispT = 0.f;
        m_wisp.y += 0.12f * std::sin(m_wispBob * 4.f) * dt * 4.f;
        m_wisp.x += 0.06f * std::sin(m_wispBob * 2.3f) * dt * 4.f;
        if (!m_under && m_wispT > 4.f) m_wispOn = false;   // draußen: es fliegt davon
    }
}

bool CaveGuide::toggleWisp(const glm::vec3& head) {
    if (m_wispOn) { m_wispOn = false; return true; }
    if (!m_under || m_path.empty()) return false;
    m_wispOn = true; m_wispT = 0.f;
    m_wisp = head + glm::vec3(0.f, 0.5f, 0.f);
    return true;
}

} // namespace wg
