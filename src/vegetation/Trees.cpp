#include "Trees.h"
#include "renderer/Frustum.h"
#include "renderer/Shaders.h"
#include "terrain/DetailPatch.h"
#include "world/WorldData.h"

#include <SDL.h>
#include <algorithm>
#include <unordered_map>
#include <cmath>
#include <cstdio>

namespace wg {

namespace {

constexpr f32 kPi = 3.14159265358979f;
constexpr f32 kCell = 24.f;   // Kandidaten-Raster für Bäume (m) – Wälder dicht wie echte
constexpr f32 kTreeScale = 5.f;   // Bäume groß wie in BotW (Figur ~1 m)
thread_local bool t_leafy = false;   // ganz nahe Stücke: Kronen aus einzelnen Blättern
thread_local int  t_leafCap = 0;      // > 0: höchstens so viele Blätter je Büschel (kleine Büschel an Zweigen)
thread_local f32  t_leafSize = 1.f;   // Blattgröße für diese Büschel
thread_local f32  t_leafNarrow = 1.f; // < 1: schmale Blätter (Nadelbüschel)
thread_local f32 t_snow = 0.f;      // 0 … 1: Schnee auf den Zweigen (Winter, Gebirge)

struct Rng {
    u32 s;
    explicit Rng(u32 seed) : s(seed ? seed : 0x9e3779b9u) {}
    u32 next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    f32 f() { return (f32)(next() & 0xFFFFFF) / (f32)0x1000000; }
};
u32 cellSeed(i64 cx, i64 cz, u32 salt) {
    u32 h = (u32)(cx * 73856093) ^ (u32)(cz * 19349663) ^ salt;
    h ^= h >> 16; h *= 0x7feb352dU; h ^= h >> 15; h *= 0x846ca68bU; h ^= h >> 16;
    return h;
}
f32 sstep(f32 a, f32 b, f32 x) { const f32 t = std::clamp((x - a) / (b - a), 0.f, 1.f); return t * t * (3.f - 2.f * t); }

// Farbe + Teil (untere 4 Bit) + Wiegen im Wind (obere 4 Bit) ins Alpha
enum Part : u32 { PTrunk = 0, PLeaf = 1, PBirch = 2, PBush = 3, PButte = 4, PLeafCard = 5 };
u32 packC(const glm::vec3& c, Part part, f32 sway) {
    auto b = [](f32 v) { return (u32)std::clamp(v * 255.f + 0.5f, 0.f, 255.f); };
    const u32 a = (u32)part | ((u32)std::clamp(sway * 15.f + 0.5f, 0.f, 15.f) << 4);
    return a << 24 | b(c.b) << 16 | b(c.g) << 8 | b(c.r);
}

struct Mesh {
    std::vector<RockVertex> v;
    std::vector<u32> idx;
    glm::vec3 base{ 0.f };
    void vert(const glm::vec3& p, const glm::vec3& n, u32 col) {
        v.push_back({ p.x, p.y, p.z, n.x, n.y, n.z, col, base.x, base.y, base.z });
    }
};

// Stamm: verjüngte, leicht gebogene Röhre
void tube(Mesh& m, glm::vec3 a, glm::vec3 b, f32 r0, f32 r1, int sides, int rings, glm::vec3 bend,
          const glm::vec3& col, Part part, f32 sway0, f32 sway1, f32 knob = 0.f) {
    const u32 b0 = (u32)m.v.size();
    const glm::vec3 axis = glm::normalize(b - a);
    glm::vec3 side = std::abs(axis.y) < 0.95f ? glm::normalize(glm::cross(axis, glm::vec3(0, 1, 0))) : glm::vec3(1, 0, 0);
    const glm::vec3 up2 = glm::cross(side, axis);
    for (int r = 0; r <= rings; ++r) {
        const f32 t = (f32)r / (f32)rings;
        glm::vec3 c = a + (b - a) * t + bend * (std::sin(t * kPi) * 1.f);
        const f32 rad = r0 + (r1 - r0) * t;
        // Stämme sind nie gerade: leicht krumm, mit Beulen und Knubbeln abgebrochener Äste
        const f32 ph = a.x * 0.731f + a.z * 1.37f;
        // unten gerade aus dem Boden (kein Versatz am Fuß), nach oben krummer
        const f32 foot = std::min(1.f, t * 5.f);
        if (knob > 0.f && r > 0)
            c += (side * std::sin(t * 5.3f + ph) + up2 * std::cos(t * 4.1f + ph * 1.7f)) * rad * 0.35f * knob * foot;
        for (int s = 0; s <= sides; ++s) {
            const f32 ang = 2.f * kPi * (f32)s / (f32)sides;
            const glm::vec3 n = side * std::cos(ang) + up2 * std::sin(ang);
            const f32 shade = 0.82f + 0.18f * (0.5f + 0.5f * n.x);
            f32 rr = rad;
            if (knob > 0.f) {
                rr *= 1.f + knob * 0.09f * std::sin(ang * 3.f + t * 9.f + ph) * std::sin(t * 13.f + ph * 2.f);
                // Stammfuß weich verbreitert (in einem Stück, keine Stufe)
                const f32 hm = t * glm::length(b - a);
                rr *= 1.f + 0.28f * std::exp(-hm / (rad * 1.6f + 0.05f)) * (1.f + 0.5f * std::sin(ang * 3.f + ph));
                for (int k = 0; k < 4; ++k) {   // Knubbel: alte Astansätze
                    const f32 tk = std::fmod(std::abs(std::sin(ph * (3.1f + k) + k)) * 0.9f + 0.05f, 1.f);
                    const f32 ak = std::fmod(std::abs(std::cos(ph * (1.7f + k) + k * 2.f)) * 6.2831f, 6.2831f);
                    f32 da = std::abs(ang - ak); da = std::min(da, 6.2831f - da);
                    const f32 dt = (t - tk) * glm::length(b - a) / (rad * 2.5f + 0.05f);
                    rr *= 1.f + knob * 0.45f * std::exp(-dt * dt - da * da * 3.f);
                }
            }
            m.vert(c + n * rr, n, packC(col * shade, part, sway0 + (sway1 - sway0) * t));
        }
    }
    for (int r = 0; r < rings; ++r)
        for (int s = 0; s < sides; ++s) {
            const u32 i0 = b0 + r * (sides + 1) + s, i1 = i0 + sides + 1;
            m.idx.insert(m.idx.end(), { i0, i1, i0 + 1, i0 + 1, i1, i1 + 1 });
        }
}

// Blatt-Ballen: Ikosaeder (1× unterteilt) mit Beulen; Farbe oben hell, unten dunkel
void blob(Mesh& m, glm::vec3 c, glm::vec3 r, const glm::vec3& col, Rng& rng, bool fine, Part part, f32 sway,
          f32 lumpy = 0.18f, f32 core = 0.80f) {
    static std::vector<glm::vec3> ico[3];
    static std::vector<u32> icoI[3];
    if (ico[0].empty()) {
        for (int lvl = 0; lvl < 3; ++lvl) {
            const f32 t = (1.f + std::sqrt(5.f)) * 0.5f;
            std::vector<glm::vec3> p = { {-1, t, 0}, {1, t, 0}, {-1, -t, 0}, {1, -t, 0}, {0, -1, t}, {0, 1, t},
                                         {0, -1, -t}, {0, 1, -t}, {t, 0, -1}, {t, 0, 1}, {-t, 0, -1}, {-t, 0, 1} };
            for (auto& q : p) q = glm::normalize(q);
            std::vector<u32> f = { 0,11,5, 0,5,1, 0,1,7, 0,7,10, 0,10,11, 1,5,9, 5,11,4, 11,10,2, 10,7,6, 7,1,8,
                                   3,9,4, 3,4,2, 3,2,6, 3,6,8, 3,8,9, 4,9,5, 2,4,11, 6,2,10, 8,6,7, 9,8,1 };
            for (int it = 0; it < lvl; ++it) {   // unterteilen (gemeinsame Kantenpunkte)
                std::vector<u32> nf;
                std::unordered_map<u64, u32> cache;
                auto mid = [&](u32 a, u32 b) {
                    const u64 k = a < b ? ((u64)a << 32 | b) : ((u64)b << 32 | a);
                    auto f2 = cache.find(k);
                    if (f2 != cache.end()) return f2->second;
                    p.push_back(glm::normalize(p[a] + p[b]));
                    return cache[k] = (u32)p.size() - 1;
                };
                for (size_t i = 0; i < f.size(); i += 3) {
                    const u32 a = f[i], b = f[i + 1], c2 = f[i + 2];
                    const u32 ab = mid(a, b), bc = mid(b, c2), ca = mid(c2, a);
                    nf.insert(nf.end(), { a, ab, ca, b, bc, ab, c2, ca, bc, ab, bc, ca });
                }
                f = nf;
            }
            ico[lvl] = p; icoI[lvl] = f;
        }
    }
    const int lvl = fine ? (t_leafy ? 2 : 1) : 0;   // fern: einfache Ballen (weich beleuchtet, siehe spherizeCrown)
    const u32 b0 = (u32)m.v.size();
    // Kronen bestehen in JEDER Entfernung aus einzelnen Blättern (wie in Zelda), die im
    // Wind flattern – weiter weg nur weniger, dafür größere Blätter (Bildrate)
    const bool leavesOnly = fine && (part == PLeaf || part == PBush);   // nah und mittel: Kronen aus Blättern
    const f32 leafScale = t_leafy ? 1.f : 1.8f;
    const f32 ph = rng.f() * 6.f, ph2 = rng.f() * 6.f;
    if (!leavesOnly) for (const auto& d : ico[lvl]) {
        const f32 bump = 1.f + lumpy * std::sin(d.x * 3.1f + ph) * std::sin(d.z * 2.7f + ph2) + lumpy * 0.5f * std::sin(d.y * 4.f + ph);
        const glm::vec3 p = c + d * r * bump;
        const f32 up = 0.5f + 0.5f * d.y;
        const glm::vec3 cc = col * (0.62f + 0.50f * up);
        m.vert(p, glm::normalize(d / r), packC(cc, part, sway));
    }
    if (!leavesOnly) for (u32 i : icoI[lvl]) m.idx.push_back(b0 + i);
    // ganz nah: die Krone besteht sichtbar aus einzelnen Blättern (wie gemalt),
    // ohne Ballen: auch das Innere ist mit (dunkleren) Blättern gefüllt
    if (leavesOnly) {
        (void)core;
        const bool bush = part == PBush;
        // kleinere Blätter (keine „Schuppen“): der ganze Baum wird später noch vergrößert
        const f32 L = (bush ? 0.22f : std::clamp(0.34f + 0.055f * r.x, 0.38f, 0.62f) * 0.62f) * leafScale * t_leafSize;   // halbe Blattlänge
        const f32 surf = 4.f * kPi * (r.x * r.y + r.y * r.z + r.x * r.z) / 3.f;
        int n = std::clamp((int)(surf / (0.84f * L * L) * 1.5f), leafScale > 2.f ? 16 : 24, leafScale > 1.5f ? 260 : 560);   // dicht belaubt
        if (t_leafCap > 0) n = std::min(n, t_leafCap);
        for (int k = 0; k < n; ++k) {
            // gleichmäßig auf der Oberfläche, leicht nach oben gewichtet
            f32 dy = rng.f() * 2.f - 1.f;
            dy = dy < 0.f ? dy * 0.85f : dy;
            const f32 a = rng.f() * 6.2831f, rr = std::sqrt(std::max(0.f, 1.f - dy * dy));
            const glm::vec3 d(std::cos(a) * rr, dy, std::sin(a) * rr);
            // meist außen, ein Teil füllt das Innere (dunkler, liegt im Schatten)
            const bool inner = rng.f() < 0.3f;
            const f32 rad = inner ? 0.35f + 0.5f * rng.f() : 0.84f + 0.18f * rng.f();
            const glm::vec3 p = c + d * r * rad;
            // Blätter hängen schuppenartig nach außen/unten
            glm::vec3 down = glm::vec3(0, -1, 0) - d * (-d.y);
            if (glm::dot(down, down) < 0.04f) down = glm::vec3(std::cos(a + 1.3f), 0.f, std::sin(a + 1.3f));
            const glm::vec3 rnd(rng.f() - 0.5f, rng.f() - 0.5f, rng.f() - 0.5f);
            glm::vec3 t1 = glm::normalize(glm::normalize(down) + (rnd - d * glm::dot(rnd, d)) * 1.4f);
            const glm::vec3 t2 = glm::normalize(glm::cross(d, t1));
            const f32 ll = L * (0.75f + 0.5f * rng.f()), ww = ll * 0.45f * t_leafNarrow;
            const f32 shade = (0.80f + 0.45f * rng.f()) * (0.80f + 0.30f * (0.5f + 0.5f * d.y)) * (inner ? 0.68f : 1.f);
            glm::vec3 lc = col * shade * glm::vec3(0.94f + 0.12f * rng.f(), 1.f, 0.88f + 0.18f * rng.f());
            if (t_snow > 0.01f && !inner)   // Schnee auf den Oberseiten der Nadelbüschel
                lc = glm::mix(lc, glm::vec3(0.94f, 0.96f, 1.0f), t_snow * 0.85f * std::clamp((d.y - 0.15f) / 0.5f, 0.f, 1.f));
            const glm::vec3 nn = glm::normalize(d + glm::vec3(0, 0.35f, 0));
            const u32 v0 = (u32)m.v.size();
            const u32 pc = packC(lc, PLeafCard, sway), pm = packC(lc * 1.12f, PLeafCard, sway);
            const glm::vec3 base = p - t1 * ll * 0.35f, tip = p + t1 * ll * 1.25f;
            // 6 Ecken, 4 Dreiecke als Fächer vom Stiel; beidseitig sichtbar, weil Baum-
            // Stücke ohne Rückseiten-Auslassung gezeichnet werden (spart die Hälfte)
            m.vert(base, nn, pc);                                       // Stiel
            m.vert(p + t2 * ww + d * 0.04f, nn, pc);                   // breiteste Stelle (rund)
            m.vert(p + t1 * ll * 0.55f + t2 * ww * 0.7f + d * 0.06f, nn, pm);
            m.vert(tip + d * 0.02f, nn, pm);                            // Spitze
            m.vert(p + t1 * ll * 0.55f - t2 * ww * 0.7f + d * 0.06f, nn, pm);
            m.vert(p - t2 * ww + d * 0.04f, nn, pc);
            for (u32 e = 1; e < 5; ++e) m.idx.insert(m.idx.end(), { v0, v0 + e, v0 + e + 1 });
        }
    }
}

// Nadelbaum-Zweig: flaches, nach unten hängendes „Blatt“ mit gezacktem Rand
// (wie die gemalten Tannen: gestufte Lagen aus überlappenden Zweigen)
void frond(Mesh& m, glm::vec3 root, glm::vec3 dir, f32 len, f32 droop, f32 wid, const glm::vec3& col, f32 sway, Rng& rng) {
    const int S = t_leafy ? 4 : 3;   // weiter weg genügen weniger Glieder
    const glm::vec3 up(0, 1, 0);
    const glm::vec3 side = glm::normalize(glm::cross(up, dir));
    const u32 b0 = (u32)m.v.size();
    for (int i = 0; i < S; ++i) {
        const f32 t = (f32)i / (f32)S;
        const glm::vec3 c = root + dir * len * t + up * (len * 0.04f * std::sin(t * kPi) - droop * (0.2f * t + 0.8f * t * t));
        f32 w = wid * std::pow(1.f - t, 0.6f) * std::min(1.f, 0.35f + t * 3.f);
        const f32 jag = (i & 1) ? 0.78f : 1.08f;   // gezackter Rand
        const glm::vec3 nU = glm::normalize(up + dir * 0.35f);
        const f32 lit = 0.82f + 0.3f * t;
        m.vert(c + side * w * jag - up * w * 0.28f, glm::normalize(nU + side * 0.5f), packC(col * lit * 0.86f, PLeaf, sway * (0.3f + t)));
        // Oberseite der Zweige: bei Schnee weiß (wie im Winter-Tileset)
        const glm::vec3 topC = glm::mix(col * lit * 1.10f, glm::vec3(0.97f, 0.98f, 1.0f), t_snow * (0.55f + 0.4f * rng.f()));
        m.vert(c + up * w * 0.10f, nU, packC(topC, PLeaf, sway * (0.3f + t)));
        m.vert(c - side * w * (2.f - jag - 0.1f * rng.f()) - up * w * 0.28f, glm::normalize(nU - side * 0.5f),
               packC(col * lit * 0.86f, PLeaf, sway * (0.3f + t)));
        // Unterseite: das Polster hat Volumen (geschlossen, dunkler) – stilisierte Nadelmasse statt dünner Fläche
        m.vert(c - up * w * 0.50f, glm::normalize(-up + dir * 0.2f), packC(col * lit * 0.62f, PLeaf, sway * (0.3f + t)));
    }
    const glm::vec3 tipP = root + dir * len - up * droop * 1.05f;
    m.vert(tipP, glm::normalize(up + dir), packC(col * 1.05f, PLeaf, sway * 1.3f));
    const u32 tip = (u32)m.v.size() - 1;
    for (int i = 0; i < S - 1; ++i)
        for (int k = 0; k < 4; ++k) {
            const u32 a = b0 + i * 4 + k, b = b0 + i * 4 + (k + 1) % 4, c2 = a + 4, d = b + 4;
            m.idx.insert(m.idx.end(), { a, c2, b, b, c2, d });   // beidseitig über den Zeichenzustand
        }
    const u32 l = b0 + (S - 1) * 4;
    for (int k = 0; k < 4; ++k) m.idx.insert(m.idx.end(), { l + k, tip, l + (k + 1) % 4 });
}

// Nadelbaum-Etage: Kegel mit gezacktem Rand
void cone(Mesh& m, glm::vec3 base, f32 r, f32 h, const glm::vec3& col, Rng& rng, int sides, f32 sway, Part part = PLeaf,
          bool under = true) {
    const u32 b0 = (u32)m.v.size();
    const glm::vec3 tip = base + glm::vec3(0, h, 0);
    m.vert(tip, { 0, 1, 0 }, packC(col * 1.12f, part, sway));
    const f32 rot = rng.f() * 6.f;
    for (int s = 0; s <= sides; ++s) {
        const f32 ang = rot + 2.f * kPi * (f32)s / (f32)sides;
        const f32 rr = r * ((s & 1) ? 0.78f : 1.f) * (0.92f + 0.16f * rng.f());
        const glm::vec3 d(std::cos(ang), 0.f, std::sin(ang));
        const glm::vec3 p = base + d * rr + glm::vec3(0, (s & 1) ? 0.12f * h : -0.05f * h, 0);
        const glm::vec3 n = glm::normalize(d * h + glm::vec3(0, r, 0));
        m.vert(p, n, packC(col * 0.72f, part, sway));
    }
    for (int s = 0; s < sides; ++s) m.idx.insert(m.idx.end(), { b0, b0 + 1 + s + 1, b0 + 1 + s });
    if (!under) return;   // fern: Unterseite sieht man nicht
    // Unterseite (dunkel)
    const u32 c0 = (u32)m.v.size();
    m.vert(base + glm::vec3(0, 0.1f * h, 0), { 0, -1, 0 }, packC(col * 0.45f, part, sway));
    for (int s = 0; s < sides; ++s) m.idx.insert(m.idx.end(), { c0, b0 + 1 + s, b0 + 1 + s + 1 });
}

// Tafelberg/Felsnadel der Wüste: unregelmäßiger Grundriss, steile Wände, flache Kuppe
void butte(Mesh& m, glm::vec3 c, f32 radius, f32 height, Rng& rng, bool fine) {
    const int sides = fine ? 28 : 14, rings = fine ? 9 : 4;
    const u32 b0 = (u32)m.v.size();
    f32 ph[3] = { rng.f() * 6.f, rng.f() * 6.f, rng.f() * 6.f };
    auto rad = [&](f32 ang, f32 t) {   // t = 0 Fuß … 1 Kuppe
        const f32 shape = 1.f + 0.22f * std::sin(ang * 2.f + ph[0]) + 0.12f * std::sin(ang * 5.f + ph[1])
                        + 0.05f * std::sin(ang * 11.f + ph[2]);
        const f32 taper = 1.15f - 0.25f * t + 0.12f * (1.f - sstep(0.f, 0.25f, t));   // Schutthang am Fuß
        return radius * shape * taper;
    };
    for (int r = 0; r <= rings; ++r) {
        const f32 t = (f32)r / (f32)rings;
        const f32 y = c.y - 6.f + (height + 6.f) * t;
        for (int s = 0; s <= sides; ++s) {
            const f32 ang = 2.f * kPi * (f32)s / (f32)sides;
            const glm::vec3 d(std::cos(ang), 0.f, std::sin(ang));
            const glm::vec3 p = glm::vec3(c.x, y, c.z) + d * rad(ang, t);
            m.vert(p, d, packC({ 0.80f, 0.52f, 0.34f }, PButte, 0.f));
        }
    }
    for (int r = 0; r < rings; ++r)
        for (int s = 0; s < sides; ++s) {
            const u32 i0 = b0 + r * (sides + 1) + s, i1 = i0 + sides + 1;
            m.idx.insert(m.idx.end(), { i0, i1, i0 + 1, i0 + 1, i1, i1 + 1 });
        }
    // Kuppe (leicht gewölbt)
    const u32 top = (u32)m.v.size();
    m.vert(glm::vec3(c.x, c.y + height + radius * 0.06f, c.z), { 0, 1, 0 }, packC({ 0.86f, 0.62f, 0.42f }, PButte, 0.f));
    const u32 ring = b0 + rings * (sides + 1);
    for (int s = 0; s < sides; ++s) m.idx.insert(m.idx.end(), { top, ring + s + 1, ring + s });
}

struct Spot {
    f32 cover = 0.f, needle = 0.f;   // Wald
    f32 lone = 0.f;                  // einzelne Bäume außerhalb von Wäldern
    f32 bush = 0.f;
    bool savanna = false, tropical = false, desert = false;
    f32 snowM = 3000.f;
};

f32 snowLineM(f64 alat) {
    const f64 a[] = { 0, 30, 45, 60, 70, 90 }, h[] = { 5000, 4600, 2900, 1500, 300, -100 };
    for (int i = 0; i < 5; ++i)
        if (alat <= a[i + 1]) return (f32)(h[i] + (h[i + 1] - h[i]) * (alat - a[i]) / (a[i + 1] - a[i]));
    return -100.f;
}

Spot spotAt(const WorldData& world, f64 lat, f64 lon) {
    Spot s;
    const Vegetation v = vegetationAt(world, lat, lon);
    f32 vc = 0.f, vn = 0.f;
    switch (v) {
        case Vegetation::Conifer:             vc = 0.75f; vn = 1.0f; break;
        case Vegetation::Mixed:               vc = 0.6f;  vn = 0.5f; break;
        case Vegetation::Deciduous:           vc = 0.6f;  vn = 0.1f; break;
        case Vegetation::TemperateRainforest: vc = 0.8f;  vn = 0.4f; break;
        case Vegetation::TropicalRainforest:  vc = 0.9f;  s.tropical = true; break;
        case Vegetation::TropicalDryForest:   vc = 0.5f;  s.tropical = true; break;
        case Vegetation::OpenWoodland:        vc = 0.3f;  vn = 0.3f; break;
        case Vegetation::Mediterranean:       vc = 0.2f;  vn = 0.2f; break;
        case Vegetation::Grassland:           vc = 0.03f; vn = 0.2f; break;
        case Vegetation::Savanna:             vc = 0.06f; s.savanna = true; break;
        case Vegetation::DryScrub:            vc = 0.02f; s.savanna = true; break;
        case Vegetation::Tundra:              vc = 0.05f; vn = 1.0f; break;
        case Vegetation::Desert:              s.desert = true; break;
        default: break;
    }
    if (world.treeCover(lat, lon, s.cover, s.needle)) {
        // echte Wälder; Nadelanteil zusätzlich nach Norden hin
        if (s.cover < 0.05f) s.needle = vn;
    } else { s.cover = vc; s.needle = vn; }
    const f64 al = std::abs(lat);
    s.needle = std::clamp(s.needle + (f32)sstep(52.f, 62.f, (f32)al) * 0.5f, 0.f, 1.f);
    const bool green = !s.desert && v != Vegetation::Ice && v != Vegetation::Water;
    s.lone = green ? (s.savanna ? 0.03f : s.tropical ? 0.04f : 0.012f) : 0.f;   // Tropen: Palmen verstreut
    s.bush = green ? (s.savanna ? 0.05f : 0.025f) : 0.f;
    s.snowM = snowLineM(al);
    return s;
}

// Wald nur dort, wo er wirklich dicht ist; Äcker, Wiesen und Weiden mit
// wenigen Bäumen bleiben offen (große freie Flächen)
f32 coverAt(f32 cover, f32 x, f32 z);
f32 forestNoise(f32 x, f32 z) {
    return 0.5f + 0.5f * gradientNoise(x / 140.0 + 13.0, z / 140.0 - 7.0) * 1.4f
         + 0.25f * gradientNoise(x / 40.0, z / 40.0 + 3.0);
}

// Waldbestände sind meist rein: großflächig entweder Nadel- oder Laubwald
// (Bestände ~150–500 m), nur an den Grenzen und vereinzelt gemischt.
f32 standNeedle(f32 x, f32 z, f32 needle) {
    if (needle <= 0.02f) return 0.f;
    if (needle >= 0.98f) return 1.f;
    const f32 n = std::clamp(0.5f + 0.75f * gradientNoise(x / 320.0 - 41.0, z / 320.0 + 17.0)
                                  + 0.2f * gradientNoise(x / 90.0 + 5.0, z / 90.0 - 3.0), 0.f, 1.f);
    return sstep(n - 0.06f, n + 0.06f, needle);
}
// Birkenhaine innerhalb der Laubwälder
f32 birchStand(f32 x, f32 z) {
    return sstep(0.25f, 0.45f, gradientNoise(x / 180.0 + 77.0, z / 180.0 - 29.0));
}

// kurze Aststümpfe am Stamm (abgebrochen, schräg nach oben)
void stubs(Mesh& m, glm::vec3 base, glm::vec3 top, f32 r, int n, const glm::vec3& col, Part part, Rng& rng) {
    for (int k = 0; k < n; ++k) {
        const f32 t = 0.25f + 0.6f * rng.f();
        const glm::vec3 p = base + (top - base) * t;
        const f32 a = rng.f() * 6.2831f;
        const glm::vec3 d = glm::normalize(glm::vec3(std::cos(a), 0.25f + 0.5f * rng.f(), std::sin(a)));
        const f32 len = r * (2.0f + 3.5f * rng.f()) + 0.15f;
        const f32 rr = r * (0.22f + 0.15f * rng.f());
        tube(m, p - d * r * 0.5f, p + d * len, rr, rr * 0.55f, 5, 1, { 0, -0.03f, 0 }, col * 0.92f, part, 0.f, 0.05f);
    }
}

// Ast mit Verzweigungen (krumm, verjüngt); Spitzen werden gesammelt
void limb(Mesh& m, glm::vec3 p, glm::vec3 dir, f32 len, f32 r, int depth, const glm::vec3& col, Part part, Rng& rng,
          f32 sway, std::vector<glm::vec3>* tips, bool twisted) {
    const glm::vec3 bend = glm::vec3(rng.f() - 0.5f, (rng.f() - 0.6f) * 0.6f, rng.f() - 0.5f) * len * (twisted ? 0.35f : 0.18f);
    const glm::vec3 e = p + dir * len;
    tube(m, p, e, r, r * (depth == 0 ? 0.25f : 0.62f), t_leafy ? 5 : 3, t_leafy ? 3 : 1, bend, col, part, sway, sway + 0.25f,
         twisted ? 0.9f : 0.5f);   // mittlere Entfernung: schlichte Äste
    const glm::vec3 eb = e;   // Ende (Biegung ist an den Enden 0)
    if (depth == 0) { if (tips) { tips->push_back(eb); tips->push_back(p + (e - p) * 0.5f + bend * 0.5f); } return; }
    const int n = 2 + (int)(rng.f() * (twisted ? 2.2f : 1.8f));
    for (int k = 0; k < n; ++k) {
        glm::vec3 nd = dir + glm::vec3(rng.f() - 0.5f, (rng.f() - 0.2f) * 0.7f, rng.f() - 0.5f) * (twisted ? 1.6f : 1.1f);
        nd = glm::normalize(nd + glm::vec3(0, twisted ? 0.15f : 0.3f, 0));
        limb(m, eb, nd, len * (0.55f + 0.2f * rng.f()), r * 0.6f, depth - 1, col, part, rng, sway + 0.25f, tips, twisted);
    }
}

// Stammfuß: leicht verbreitert, ein paar Wurzelansätze laufen schräg in den Boden
void roots(Mesh& m, glm::vec3 base, f32 r, const glm::vec3& col, Part part, Rng& rng) {
    // nur angedeutet: Fuß kaum breiter, Wurzelansätze flach und schnell im Boden;
    // jeder Baum anders (manche ganz ohne sichtbare Wurzeln)
    (void)col;
    if (rng.f() < 0.3f) return;
    const int n = 2 + (int)(rng.f() * 4.f);
    const f32 a0 = rng.f() * 6.2831f;
    for (int k = 0; k < n; ++k) {
        const f32 a = a0 + 6.2831f * ((f32)k + 0.5f * (rng.f() - 0.5f)) / (f32)n;
        const glm::vec3 d(std::cos(a), 0.f, std::sin(a));
        // Wurzelanlauf: beginnt ganz im Stamm (offenes Ende nie sichtbar), wölbt sich weich
        // nach außen und taucht flach in den Boden – rund, verjüngt, ohne Knick und ohne Spitze
        const f32 len = r * (0.7f + 0.6f * rng.f());
        const f32 h0  = r * (0.55f + 0.35f * rng.f());
        const glm::vec3 p0 = base + d * r * 0.30f + glm::vec3(0, h0, 0);
        const glm::vec3 p1 = base + d * (r + len) - glm::vec3(0, r * 0.25f + 0.25f, 0);
        tube(m, p0, p1, r * (0.30f + 0.08f * rng.f()), r * 0.05f, 7, 6, glm::vec3(0, h0 * 0.22f, 0) + d * r * 0.08f,
             col * 0.9f, part, 0.f, 0.f);
    }
}

f32 coverAt(f32 cover, f32 x, f32 z) {
    const f32 c = sstep(0.26f, 0.70f, cover);
    return std::clamp(c * 1.3f - (1.f - forestNoise(x, z)) * 0.75f, 0.f, 1.f);
}

} // namespace

f32 mesaAt(const WorldData& world, f64 lat, f64 lon);
void forestStats(const WorldData& world) {
    if (std::getenv("WG_MESASCAN")) {
        int found = 0;
        for (f64 la = 34.0; la > 15.0 && found < 6; la -= 0.37)
            for (f64 lo = -10.0; lo < 30.0 && found < 6; lo += 0.41) {
                const f32 mv = mesaAt(world, la, lo);
                if (mv > 50.f) { SDL_Log("Tafelberg: %.2f,%.2f  %.0f", la, lo, mv); ++found; }
            }
    }
    // Prüfung: welcher Anteil der Landfläche wird im Spiel zu Wald?
    Rng rng(12345);
    int land = 0, forest = 0, hasData = 0, anyT = 0;
    f64 rawSum = 0;
    for (int i = 0; i < 200000; ++i) {
        const f64 lat = std::asin(rng.f() * 2.0 - 1.0) * 57.29578, lon = rng.f() * 360.0 - 180.0;
        const Vegetation v = vegetationAt(world, lat, lon);
        if (v == Vegetation::Water) continue;
        if (std::abs(lat) > 60.0 && v == Vegetation::Ice) continue;   // Antarktis/Grönland nicht als Land zählen
        ++land;
        f32 c = 0, n = 0;
        if (world.treeCover(lat, lon, c, n)) ++hasData;
        const Spot sp = spotAt(world, lat, lon);
        rawSum += sp.cover;
        const f32 x = rng.f() * 100000.f, z = rng.f() * 100000.f;
        const f32 cv = coverAt(sp.cover, x, z);
        if (cv > 0.25f) ++forest;
        if (cv > 0.03f) ++anyT;
    }
    SDL_Log("Waldstatistik: Land %d, mit Walddaten %d, Rohdeckung %.1f %%, im Spiel Wald %.1f %%, mit Bäumen %.1f %%",
            land, hasData, 100.0 * rawSum / std::max(land, 1), 100.0 * forest / std::max(land, 1), 100.0 * anyT / std::max(land, 1));
}

BiomeSpot biomeAt(const WorldData& world, f64 lat, f64 lon) {
    const Spot sp = spotAt(world, lat, lon);
    BiomeSpot b;
    b.cover = sp.cover; b.needle = sp.needle; b.lone = sp.lone; b.bush = sp.bush;
    b.savanna = sp.savanna; b.tropical = sp.tropical; b.desert = sp.desert; b.snowM = sp.snowM;
    return b;
}
f32 forestCoverAt(f32 cover, f32 x, f32 z) { return coverAt(cover, x, z); }
f32 standNeedleAt(f32 x, f32 z, f32 needle) { return standNeedle(x, z, needle); }

f32 forestFloorAt(const WorldData& world, f64 lat, f64 lon, f32 x, f32 z, f32* needle) {
    const Spot sp = spotAt(world, lat, lon);
    if (needle) *needle = standNeedle(x, z, sp.needle);
    if (sp.cover < 0.05f) return 0.f;
    const f32 cover = coverAt(sp.cover, x, z);
    return sstep(0.25f, 0.6f, cover);
}

TreeField::~TreeField() { release(); }

void TreeField::destroy(Chunk& c) {
    if (bgfx::isValid(c.vb)) bgfx::destroy(c.vb);
    if (bgfx::isValid(c.ib)) bgfx::destroy(c.ib);
    c.vb = BGFX_INVALID_HANDLE; c.ib = BGFX_INVALID_HANDLE;
}

void TreeField::release() {
    for (auto& [k, c] : m_near) destroy(c);
    for (auto& [k, c] : m_far) destroy(c);
    m_near.clear(); m_far.clear();
}

// Krone wie eine einzige weiche Kugel beleuchten (wie in BotW): die Normalen aller
// Blätter/Büschel zeigen von der Kronenmitte weg → eine große helle Sonnenseite und
// eine große kühle Schattenseite statt vieler eckiger Facetten
void spherizeCrown(Mesh& m, size_t vStart) {
    glm::vec3 mn(1e9f), mx(-1e9f);
    int nl = 0;
    auto isCrown = [](u32 abgr) { const u32 pt = (abgr >> 24) & 15u; return pt == PLeaf || pt == PLeafCard || pt == PBush; };
    for (size_t i = vStart; i < m.v.size(); ++i)
        if (isCrown(m.v[i].abgr)) { const glm::vec3 q(m.v[i].x, m.v[i].y, m.v[i].z); mn = glm::min(mn, q); mx = glm::max(mx, q); ++nl; }
    if (nl < 4) return;
    const glm::vec3 ext = glm::max((mx - mn) * 0.5f, glm::vec3(0.3f));
    glm::vec3 c = (mn + mx) * 0.5f;
    c.y -= ext.y * 0.2f;   // Mitte etwas tiefer: die Oberseite zeigt mehr zum Himmel
    for (size_t i = vStart; i < m.v.size(); ++i) {
        RockVertex& v = m.v[i];
        if (!isCrown(v.abgr)) continue;
        const glm::vec3 q = (glm::vec3(v.x, v.y, v.z) - c) / ext;
        const glm::vec3 nS = glm::normalize(q + glm::vec3(0.f, 0.15f, 0.f) + glm::vec3(1e-4f));
        const glm::vec3 n0(v.nx, v.ny, v.nz);
        // einzelne Blätter behalten ihre eigene Lage (lebendig, flatternd) – nur ein Hauch Kugel
        const f32 k = ((v.abgr >> 24) & 15u) == PLeafCard ? 0.3f : 0.75f;
        const glm::vec3 nn = glm::normalize(glm::mix(n0, nS, k));
        v.nx = nn.x; v.ny = nn.y; v.nz = nn.z;
    }
}

TreeField::Chunk TreeField::build(i32 cx, i32 cz, bool far, bool leafy, WorldData& world, const WorldOrigin& o) const {
    Chunk ch;
    ch.leafy = leafy && !far;
    t_leafy = ch.leafy;
    const f32 size = far ? kFarChunk : kNearChunk;
    const f32 x0 = cx * size, z0 = cz * size;
    Mesh m;
    // Bodenhöhe in diesem Stück: grobes Raster, dann interpolieren
    constexpr int G = 9;
    const f32 gs = size / (G - 1);
    f32 hg[G * G];
    for (int j = 0; j < G; ++j)
        for (int i = 0; i < G; ++i) hg[j * G + i] = detailedHeight(world, o, x0 + i * gs, z0 + j * gs, 1.f, nullptr);
    auto groundAt = [&](f32 x, f32 z) {
        const f32 fx = std::clamp((x - x0) / gs, 0.f, G - 1.001f), fz = std::clamp((z - z0) / gs, 0.f, G - 1.001f);
        const int ix = (int)fx, iz = (int)fz; const f32 tx = fx - ix, tz = fz - iz;
        const f32 a = hg[iz * G + ix], b = hg[iz * G + ix + 1], c = hg[(iz + 1) * G + ix], d = hg[(iz + 1) * G + ix + 1];
        return (a + (b - a) * tx) * (1.f - tz) + (c + (d - c) * tx) * tz;
    };
    f64 lat, lon;
    o.toLatLon({ x0 + size * 0.5f, 0.f, z0 + size * 0.5f }, lat, lon);
    const Spot sp = spotAt(world, lat, lon);
    const glm::vec3 groundRGB = terrainColorAt(world, lat, lon) / 255.f;
    const f32 wl = waterLevelAt(world, lat, lon);
    const f32 waterY = wl == kNoWater ? kNoWater : wl * o.heightScale;

    // ── Bäume und Sträucher (Raster 12 m, je Zelle fester Zufall → nah/fern gleich) ──
    const i64 gx0 = (i64)std::floor(x0 / kCell), gz0 = (i64)std::floor(z0 / kCell);
    const int cells = (int)(size / kCell);
    for (int gz = 0; gz < cells; ++gz)
        for (int gx = 0; gx < cells; ++gx) {
            for (int slot = 0; slot < (far ? 1 : 2); ++slot) {   // fern: halb so viele Bäume (sieht man im Dunst nicht)
                Rng rng(cellSeed(gx0 + gx, gz0 + gz, 0x51ed27u + slot * 977u));
                const f32 x = (gx0 + gx + rng.f()) * kCell, z = (gz0 + gz + rng.f()) * kCell;
                const f32 pick = rng.f();
                // Waldrand und Lichtungen aus Rauschen; dichte Wälder bleiben dicht
                const f32 forestN = forestNoise(x, z);
                const f32 cover = coverAt(sp.cover, x, z); (void)forestN;
                const f32 grove = sstep(0.62f, 0.85f, forestN) * sp.lone * 6.f;     // Haine
                // Einzelbäume stehen in kleinen Gruppen beisammen, nicht gleichmäßig verstreut
                const f32 clump = sstep(0.55f, 0.75f, gradientNoise(x / 90.0 + 31.0, z / 90.0 - 17.0) * 0.5f + 0.5f);
                f32 p = (cover * 0.97f + sp.lone * 2.5f * clump + grove * 0.3f * clump) * density * (slot ? 0.75f : 1.f);
                // Palmen: in Oasen der Wüste (kleine Gruppen) und zwischen Tropenbäumen
                const f32 oasis = sp.desert ? sstep(0.30f, 0.42f, gradientNoise(x / 650.0 + 5.0, z / 650.0 - 3.0)) : 0.f;
                p = std::max(p, oasis * 0.9f * density);
                const bool isPalm = oasis > 0.05f || (sp.tropical && rng.f() < 0.25f);
                // Sträucher in Gruppen (bei Baumgruppen, am Waldrand), nicht als Streusel
                const f32 bushHab = std::max(clump, sstep(0.15f, 0.5f, cover) * (1.f - sstep(0.7f, 0.95f, cover)));
                const bool isBush = !slot && rng.f() < std::min(0.9f, sp.bush * 18.f * density) * (0.08f + 0.92f * bushHab) && pick > p;
                if (pick > p && !isBush) continue;
                if (far && isBush) continue;   // Sträucher nur nah
                const f32 y = groundAt(x, z);
                if (waterY != kNoWater && y < waterY + 0.3f) continue;
                const f32 hm = WorldData::realHeight(y / o.heightScale);
                const f32 tree = sp.snowM - 900.f;
                if (hm > tree + 150.f) continue;                          // über der Baumgrenze kahl
                const f32 sx = groundAt(x + 2.f, z) - groundAt(x - 2.f, z), sz = groundAt(x, z + 2.f) - groundAt(x, z - 2.f);
                if (std::sqrt(sx * sx + sz * sz) * 0.25f > 0.9f) continue; // nicht an Felswänden
                if (meadowBareAt(x, z) > 0.5f) continue;                   // nicht auf kahlen Flächen
                if (!far && pondAt(world, o, x, z)) continue;               // nicht im Tümpel
                m.base = { x, y, z };
                const size_t vStart = m.v.size(), tStart = ch.trunks.size();
                glm::vec3 fallCol(-1.f);   // Laubbaum: Farbe der Blätter, die am Boden liegen
                f32 fallR = 0.f, coneR = 0.f;
                const f32 nearTop = sstep(tree - 500.f, tree, hm);         // zur Baumgrenze: Nadelbäume, kleiner
                const f32 needle = std::clamp(sp.needle + nearTop, 0.f, 1.f);
                const f32 age = 0.7f + 0.5f * (gradientNoise(x / 160.0 - 9.0, z / 160.0 + 4.0) * 0.5f + 0.5f);   // Altersklasse des Bestands
                const f32 r0 = rng.f();
                const f32 sc = age * (0.62f + 0.6f * r0 * r0 + 0.15f * rng.f()) * (1.f - 0.4f * nearTop);
                const glm::vec3 tint(0.9f + 0.2f * rng.f(), 0.9f + 0.2f * rng.f(), 0.9f + 0.15f * rng.f());
                // Art und Belaubung vorab würfeln – nah und fern gleich (danach verbrauchen nur die
                // nahen Stufen Zufallszahlen für Wurzeln/Äste; sonst wäre derselbe Baum fern
                // belaubt und nah kahl oder ein Stumpf)
                const f32 rStump = rng.f(), rSap = rng.f(), rForm = rng.f(), rOne = rng.f();
                if (isBush) {
                    // Strauch: mal grün, mal bunt (rosa, blauviolett) wie in BotW
                    static const glm::vec3 cols[] = { { 0.36f, 0.55f, 0.24f }, { 0.42f, 0.60f, 0.28f }, { 0.88f, 0.62f, 0.70f },
                                                      { 0.58f, 0.58f, 0.92f }, { 0.75f, 0.55f, 0.88f } };
                    // Farbe aus dem Boden ringsum (passt zur Umgebung); nur selten leicht bunt
                    const glm::vec3 gnd = groundRGB * glm::vec3(0.92f, 1.02f, 0.85f);
                    const bool bunt = rng.f() < 0.15f;
                    const glm::vec3 col = (bunt ? glm::mix(gnd, cols[2 + (int)(rng.f() * 2.99f)], 0.35f)
                                                : glm::mix(gnd, cols[(int)(rng.f() * 1.99f)], 0.3f)) * tint;
                    const int n = 2 + (int)(rng.f() * 3.f);
                    for (int k = 0; k < n; ++k) {
                        const f32 a = rng.f() * 6.28f, d = rng.f() * 0.5f;
                        blob(m, { x + std::cos(a) * d, y + 0.35f + rng.f() * 0.2f, z + std::sin(a) * d },
                             glm::vec3(0.55f, 0.45f, 0.55f) * (0.7f + 0.6f * rng.f()), col, rng, true, PBush, 0.5f, 0.32f);
                    }
                    spherizeCrown(m, vStart);
                    continue;
                }
                if (!sp.savanna && cover > 0.25f && rStump < 0.035f) {
                    if (far) continue;   // Stumpf: fern nichts
                    // alter Baumstumpf mit Wurzelansätzen, bemoost
                    const f32 sr = (0.32f + 0.22f * rng.f()) * 2.6f, sh = (0.45f + 0.6f * rng.f()) * 1.8f;
                    const glm::vec3 bc(0.40f, 0.36f, 0.27f);
                    roots(m, { x, y, z }, sr, bc, PTrunk, rng);
                    tube(m, { x, y - 0.3f, z }, { x, y + sh, z }, sr * 1.05f, sr * 0.95f, 9, 2, { 0, 0, 0 }, bc, PTrunk, 0.f, 0.f);
                    cone(m, { x, y + sh - 0.02f, z }, sr * 0.97f, 0.06f, glm::vec3(0.72f, 0.60f, 0.42f) * 0.8f, rng, 12, 0.f, PTrunk);
                    ch.trunks.push_back({ x, z, sr + 0.05f });
                    continue;
                }
                if (!sp.savanna && rSap < 0.07f) {
                    if (far) continue;   // Bäumchen: fern nichts
                    // junges Bäumchen (wie frisch gepflanzt): dünner Stamm, ein paar kleine Blattbüschel
                    const f32 H = 1.4f + 1.3f * rng.f();
                    const glm::vec3 lean((rng.f() - 0.5f) * 0.3f, 0.f, (rng.f() - 0.5f) * 0.3f);
                    tube(m, { x, y - 0.1f, z }, glm::vec3(x, y + H, z) + lean, 0.035f, 0.015f, 5, 3, lean * 0.3f,
                         { 0.40f, 0.30f, 0.22f }, PTrunk, 0.05f, 0.9f);
                    const glm::vec3 leaf = glm::vec3(0.42f, 0.62f, 0.26f) * tint;
                    for (int k = 0; k < 3; ++k) {
                        const f32 t = 0.55f + 0.17f * k;
                        const f32 a = rng.f() * 6.28f;
                        blob(m, glm::vec3(x, y + H * t, z) + lean * t + glm::vec3(std::cos(a), 0.f, std::sin(a)) * 0.18f,
                             glm::vec3(0.28f, 0.22f, 0.28f) * (0.8f + 0.4f * rng.f()), leaf, rng, true, PLeaf, 1.f, 0.3f);
                    }
                    continue;
                }
                if (isPalm) {
                    // Palme: schlanker, gebogener Stamm mit Ringen, oben ein Kranz langer, hängender Wedel
                    const f32 H = (2.6f + 1.4f * rng.f()) * sc;
                    const f32 la = rng.f() * 6.2831f;
                    const glm::vec3 lean(std::cos(la) * H * 0.22f, 0.f, std::sin(la) * H * 0.22f);
                    const glm::vec3 top = glm::vec3(x, y + H, z) + lean;
                    const f32 tr = 0.07f * sc + 0.04f;
                    tube(m, { x, y - 0.2f, z }, top, tr * 1.3f, tr * 0.85f, far ? 4 : 7, far ? 2 : 10, lean * 0.35f,
                         { 0.58f, 0.47f, 0.33f }, PTrunk, 0.f, 0.35f, far ? 0.f : 0.35f);
                    const int nf = far ? 6 : 9 + (int)(rng.f() * 4.f);
                    const glm::vec3 pg = glm::vec3(0.40f, 0.62f, 0.22f) * tint;
                    const f32 a0 = rng.f() * 6.2831f;
                    for (int k = 0; k < nf; ++k) {
                        const f32 a = a0 + 6.2831f * ((f32)k + 0.3f * (rng.f() - 0.5f)) / (f32)nf;
                        const glm::vec3 dir = glm::normalize(glm::vec3(std::cos(a), 0.25f + 0.35f * rng.f(), std::sin(a)));
                        const f32 len = H * (0.38f + 0.12f * rng.f());
                        frond(m, top, dir, len, len * (0.5f + 0.2f * rng.f()), len * 0.20f, pg * (0.9f + 0.2f * rng.f()), 0.7f, rng);
                    }
                    blob(m, top, glm::vec3(tr * 2.2f), glm::vec3(0.45f, 0.40f, 0.25f), rng, !far, PTrunk, 0.2f, 0.2f);   // Fruchtansatz
                    ch.trunks.push_back({ x, z, tr * 1.3f + 0.05f });
                } else {
                const f32 stand = std::clamp(standNeedle(x, z, sp.needle) + nearTop, 0.f, 1.f);
                if (rng.f() < stand * 0.96f + (1.f - stand) * 0.03f * needle) {
                    // Nadelbaum: drei Wuchsformen, je Bestand eine (aus einem Guss):
                    // Tanne (breite, hängende Etagen bis fast zum Boden), schlanke Fichte,
                    // Kiefer (hoher kahler Stamm, lockere Krone oben)
                    const f32 formN = gradientNoise(x / 260.0 + 13.0, z / 260.0 - 7.0) * 0.5f + 0.5f;
                    const f32 fk = rng.f() < 0.92f ? formN : rng.f();
                    const int form = fk < 0.24f ? 2 : fk < 0.55f ? 1 : 0;
                    // Schnee auf den Zweigen: nahe der Schneegrenze und im hohen Norden
                    t_snow = std::clamp(std::max(sstep(tree - 500.f, tree + 200.f, hm), sstep(65.f, 71.f, (f32)std::abs(lat))), 0.f, 1.f);
                    const f32 H = (form == 1 ? 14.f + 10.f * rng.f() : 12.f + 9.f * rng.f()) * sc;
                    const f32 R = H * (form == 0 ? 0.24f + 0.05f * rng.f() : form == 1 ? 0.14f + 0.03f * rng.f() : 0.18f + 0.04f * rng.f());
                    const glm::vec3 green = glm::vec3(0.25f, 0.45f, 0.28f) * tint * (form == 2 ? glm::vec3(1.08f, 1.04f, 0.9f) : glm::vec3(1.f));
                    const glm::vec3 bark = form == 2 ? glm::vec3(0.55f, 0.34f, 0.22f) : glm::vec3(0.44f, 0.28f, 0.19f);
                    const f32 trR = 0.16f * sc + 0.12f;
                    const f32 crown0 = form == 2 ? 0.62f + 0.1f * rng.f() : 0.10f + 0.08f * rng.f();   // ab hier Zweige
                    tube(m, { x, y - 0.3f, z }, { x, y + H * 0.97f, z }, trR, trR * 0.25f, far ? 3 : t_leafy ? 8 : 6, far ? 1 : t_leafy ? 12 : 6,
                         { 0, 0, 0 }, bark, PTrunk, 0.f, 0.5f, far ? 0.f : 1.f);
                    if (!far) roots(m, { x, y, z }, trR, bark, PTrunk, rng);
                    if (!far && form == 2) stubs(m, { x, y + 1.f, z }, { x, y + H * crown0, z }, trR * 0.8f, 2 + (int)(rng.f() * 4.f), bark, PTrunk, rng);
                    if (far) {
                        if (form == 2) {   // Kiefer fern: zwei lockere Büschel oben
                            t_leafCap = 10; t_leafSize = 2.4f;
                            for (int k = 0; k < 2; ++k)
                                blob(m, { x + (rng.f() - 0.5f) * R, y + H * (0.82f + 0.1f * k), z + (rng.f() - 0.5f) * R },
                                     glm::vec3(R * 0.8f, R * 0.35f, R * 0.8f), green, rng, true, PLeaf, 0.6f);
                            t_leafCap = 0; t_leafSize = 1.f;
                        } else
                            for (int t = 0; t < 2; ++t) {   // fern: zwei Kegel genügen
                                const f32 f = (f32)t / 2.f;
                                const f32 yb = y + H * (crown0 + (1.f - crown0) * f * 0.9f);
                                cone(m, { x, yb, z }, R * (1.f - 0.7f * f), H * (1.f - crown0) * 0.5f,
                                     green * (0.85f + 0.3f * f), rng, 6, 0.25f + 0.6f * f, PLeaf, false);
                            }
                    } else if (form == 2) {
                        // Kiefer: wenige kräftige Äste oben, die sich verzweigen; Nadelbüschel an den Zweigen
                        std::vector<glm::vec3> tips;
                        const int nl = 3 + (int)(rng.f() * 3.f);
                        for (int k = 0; k < nl; ++k) {
                            const f32 a = rng.f() * 6.2831f;
                            const glm::vec3 base(x, y + H * (crown0 + (0.95f - crown0) * rng.f()), z);
                            const glm::vec3 dir = glm::normalize(glm::vec3(std::cos(a), 0.25f + 0.4f * rng.f(), std::sin(a)));
                            limb(m, base, dir, R * (0.6f + 0.4f * rng.f()), trR * 0.35f, t_leafy ? 2 : 1, bark, PTrunk, rng, 0.2f, &tips, true);
                        }
                        t_leafCap = t_leafy ? 18 : 9; t_leafSize = t_leafy ? 0.6f : 1.0f; t_leafNarrow = 0.3f;
                        for (const glm::vec3& tp : tips) {
                            const f32 rs = R * (0.32f + 0.12f * rng.f());
                            blob(m, tp, glm::vec3(rs, rs * 0.45f, rs), green * (0.9f + 0.2f * rng.f()), rng, true, PLeaf, 0.6f);
                        }
                        t_leafCap = 0; t_leafSize = 1.f; t_leafNarrow = 1.f;
                    } else {
                        // Tanne/Fichte: Äste in Etagen, schräg nach außen und zur Spitze hängend
                        const int tiersFull = form == 1 ? 9 + (int)(rng.f() * 4.f) : 7 + (int)(rng.f() * 4.f);
                        const int tiers = t_leafy ? tiersFull : 4 + (tiersFull - 7) / 3;   // mittel: wenige, breite Etagen
                        const f32 lodW = t_leafy ? 1.f : 1.3f;
                        for (int t = 0; t < tiers; ++t) {
                            const f32 f = (f32)t / (f32)(tiers - 1);
                            const f32 yT = y + H * (crown0 + (0.92f - crown0) * f) + (rng.f() - 0.5f) * 0.3f * sc;
                            // Lagen unten breit, oben schmal; nicht jede Lage gleich groß
                            const f32 Rt = R * (1.05f - 0.88f * f) * (0.8f + 0.4f * rng.f()), ht = Rt * 0.42f;
                            const glm::vec3 gc = green * (0.78f + 0.42f * f);
                            const int nfFull = (form == 1 ? 4 : 5) + (int)(rng.f() * 3.f);
                            const int nf = t_leafy ? nfFull : std::max(3, (nfFull * 3) / 5 + 1);
                            const f32 a0 = rng.f() * 6.2831f;
                            for (int k = 0; k < nf; ++k) {
                                if (rng.f() < 0.15f) continue;   // Lücken: Zweige fehlen hier und da
                                const f32 a = a0 + 6.2831f * ((f32)k + 0.45f * (rng.f() - 0.5f)) / (f32)nf;
                                const glm::vec3 dir = glm::normalize(glm::vec3(std::cos(a), 0.12f + 0.1f * rng.f(), std::sin(a)));
                                const f32 len = Rt * (0.75f + 0.45f * rng.f());
                                const f32 droop = ht * (0.6f + 0.6f * rng.f());
                                const glm::vec3 root = glm::vec3(x, yT, z) + dir * trR * 0.5f;
                                if (!t_leafy) {   // mittlere Entfernung: billige Zweigfläche
                                    frond(m, root, dir, len, droop, len * (0.55f + 0.15f * rng.f()) * lodW,
                                          gc * (0.9f + 0.2f * rng.f()), 0.3f + 0.6f * f, rng);
                                    continue;
                                }
                                // nah: sichtbarer Ast, darauf ein kräftiges Nadelpolster und zwei seitliche
                                // Polster wie ein Fächer – grob und stilisiert (keine feinen Nadelkärtchen)
                                const f32 sw = 0.3f + 0.6f * f;
                                const glm::vec3 brEnd = root + dir * len * 0.85f - glm::vec3(0.f, droop * 0.75f, 0.f);
                                tube(m, root, brEnd, trR * 0.30f, trR * 0.08f, 4, 2, glm::vec3(0.f, droop * 0.12f, 0.f),
                                     bark * 0.9f, PTrunk, sw * 0.3f, sw);
                                frond(m, root + glm::vec3(0.f, ht * 0.10f, 0.f), dir, len, droop, len * (0.42f + 0.12f * rng.f()),
                                      gc * (0.9f + 0.2f * rng.f()), sw, rng);
                                const glm::vec3 sideV = glm::normalize(glm::cross(glm::vec3(0, 1, 0), dir));
                                for (int j = -1; j <= 1; j += 2) {
                                    const f32 u = 0.35f + 0.15f * rng.f();
                                    const glm::vec3 sp = root + dir * len * u - glm::vec3(0.f, droop * u * u, 0.f);
                                    const glm::vec3 sd = glm::normalize(dir + sideV * (f32)j * (0.75f + 0.3f * rng.f()));
                                    const f32 sl = len * (0.55f + 0.15f * rng.f());
                                    frond(m, sp, sd, sl, droop * 0.6f, sl * 0.45f, gc * (0.85f + 0.2f * rng.f()), sw, rng);
                                }
                            }
                        }
                        // Spitze
                        cone(m, { x, y + H * 0.92f, z }, R * 0.12f, H * 0.12f, green * 1.15f, rng, 7, 0.9f);
                    }
                    coneR = R;   // ganz nah: ein paar Zapfen am Boden (nach dem Vergrößern gesetzt)
                    ch.trunks.push_back({ x, z, 0.25f * sc + 0.1f });
                } else if (sp.savanna) {
                    // Schirmbaum (Savanne): krummer Stamm, flache breite Krone
                    const f32 H = (4.f + 3.f * rng.f()) * sc;
                    const glm::vec3 lean(rng.f() - 0.5f, 0.f, rng.f() - 0.5f);
                    tube(m, { x, y - 0.3f, z }, { x + lean.x, y + H, z + lean.z }, 0.22f * sc, 0.12f * sc, far ? 4 : 6, 3,
                         lean * 0.5f, { 0.42f, 0.32f, 0.22f }, PTrunk, 0.f, 0.3f);
                    const glm::vec3 col = glm::vec3(0.40f, 0.52f, 0.22f) * tint;
                    // Schirmkrone aus mehreren flachen Büscheln (nie eine einzelne „Linse“):
                    // Äste gabeln sich oben am Stamm, jedes Büschel sitzt auf einem Ast,
                    // in leicht verschiedener Höhe; dazwischen Lücken, durch die Himmel scheint
                    const glm::vec3 fork(x + lean.x, y + H, z + lean.z);
                    const int nP = far ? 3 : 5 + (int)(rng.f() * 3.f);
                    const f32 spread = (2.6f + 1.2f * rng.f()) * sc, rot0 = rng.f() * 6.2831f;
                    for (int k = 0; k < nP; ++k) {
                        const bool mid = k == 0;
                        const f32 a = rot0 + 6.2831f * (f32)k / (f32)(nP - 1) + (rng.f() - 0.5f) * 0.7f;
                        const f32 rr = mid ? 0.f : spread * (0.65f + 0.45f * rng.f());
                        const glm::vec3 pc = fork + glm::vec3(std::cos(a) * rr, (mid ? 1.3f : 0.3f + 0.9f * rng.f()) * sc, std::sin(a) * rr);
                        if (!far && !mid)
                            tube(m, fork - glm::vec3(0, 0.6f * sc, 0), pc - glm::vec3(0, 0.25f * sc, 0), 0.09f * sc, 0.04f * sc, 5, 2,
                                 glm::vec3(0, 0.4f * sc, 0), { 0.42f, 0.32f, 0.22f }, PTrunk, 0.1f, 0.5f);
                        const f32 pr = (mid ? 1.7f : 1.25f + 0.5f * rng.f()) * sc;
                        blob(m, pc, glm::vec3(pr, pr * (0.32f + 0.1f * rng.f()), pr * (0.85f + 0.3f * rng.f())),
                             col * (0.92f + 0.16f * rng.f()), rng, !far, PLeaf, 0.6f, 0.30f);
                    }
                    ch.trunks.push_back({ x, z, 0.25f * sc });
                } else {
                    // Laubbaum: dick (rund), dünn (hoch), Birke
                    // ein Bestand = eine Art und Wuchsform (wie gepflanzt/gewachsen), nur ganz selten ein Fremder
                    const f32 standK = gradientNoise(x / 220.0 + 55.0, z / 220.0 - 21.0) * 0.5f + 0.5f;
                    const f32 kind = rng.f() < 0.95f ? standK : rng.f();
                    const bool birch = !sp.tropical && std::abs(lat) > 45.0 && birchStand(x, z) > 0.5f && rng.f() < 0.95f;
                    const bool thin = !birch && kind < 0.5f;
                    const f32 H = (birch ? 10.f : thin ? 9.f : 7.f) * sc * (1.f + 0.3f * rng.f()) * (sp.tropical ? 1.3f : 1.f);
                    const f32 tr = (birch ? 0.18f : thin ? 0.30f : 0.46f) * sc + 0.06f;   // kräftige Stämme wie im Vorbild
                    const glm::vec3 lean((rng.f() - 0.5f) * 0.8f, 0.f, (rng.f() - 0.5f) * 0.8f);
                    // Krone setzt tief an (breite, schwere Kronen wie im Vorbild, kein „Lutscher“)
                    const glm::vec3 top = glm::vec3(x, y + H * (birch ? 0.58f : thin ? 0.46f : 0.38f), z) + lean;
                    tube(m, { x, y - 0.4f, z }, top, tr, tr * 0.55f, far ? 4 : 8, far ? 1 : 9, lean * 0.4f,
                         birch ? glm::vec3(0.86f, 0.84f, 0.78f) : glm::vec3(0.38f, 0.35f, 0.31f), birch ? PBirch : PTrunk, 0.f, 0.15f,
                         far ? 0.f : 0.8f);
                    glm::vec3 leaf = sp.tropical ? glm::vec3(0.16f, 0.38f, 0.16f) : birch ? glm::vec3(0.46f, 0.62f, 0.24f)
                                                                                         : glm::vec3(0.30f, 0.52f, 0.20f);
                    // wie in Genshin: hier und da ein gelber oder orangeroter Baum zwischen den grünen
                    // Laubfarbe je Bestand (ganze Haine gelb/orange), selten ein einzelner bunter Baum
                    if (!sp.tropical) {
                        const f32 au = gradientNoise(x / 300.0 - 71.0, z / 300.0 + 13.0) * 0.5f + 0.5f;
                        const f32 one = rOne;
                        if (au > 0.82f || one < 0.015f) leaf = glm::vec3(0.86f, 0.64f, 0.16f);
                        else if (au < 0.12f) leaf = glm::vec3(0.88f, 0.46f, 0.14f);
                        else if (au > 0.70f) leaf = glm::vec3(0.56f, 0.72f, 0.22f);   // hellgrün-gelblich
                    }
                    leaf *= tint;
                    // Äste (nur nah)
                    if (!far) {
                        const int nb = thin || birch ? 2 : 3;
                        for (int k = 0; k < nb; ++k) {
                            const f32 a = rng.f() * 6.28f;
                            const glm::vec3 s0 = glm::vec3(x, y + H * (0.35f + 0.2f * rng.f()), z) + lean * 0.6f;
                            const glm::vec3 e = top + glm::vec3(std::cos(a), 0.4f, std::sin(a)) * H * 0.22f;
                            tube(m, s0, e, tr * 0.45f, tr * 0.2f, 5, 1, { 0, 0, 0 },
                                 birch ? glm::vec3(0.8f, 0.78f, 0.72f) : glm::vec3(0.36f, 0.33f, 0.29f), birch ? PBirch : PTrunk, 0.1f, 0.4f);
                        }
                    }
                    if (!far) roots(m, { x, y, z }, tr, birch ? glm::vec3(0.82f, 0.80f, 0.74f) : glm::vec3(0.38f, 0.35f, 0.31f),
                                    birch ? PBirch : PTrunk, rng);
                    if (!far && rng.f() < 0.75f)
                        stubs(m, { x, y, z }, glm::vec3(x, y, z) + (top - glm::vec3(x, y, z)) * 0.8f, tr * 0.8f, 1 + (int)(rng.f() * 3.f),
                              birch ? glm::vec3(0.8f, 0.78f, 0.72f) : glm::vec3(0.36f, 0.33f, 0.29f), birch ? PBirch : PTrunk, rng);
                    // Belaubung wechselt: meist voll, manche licht (Äste sichtbar, Blattbüschel
                    // an den Zweigenden), einzelne ganz kahl und knorrig (abgestorben)
                    const f32 fk = rForm;
                    const bool dead = !sp.tropical && fk < 0.03f;
                    const bool sparse = !dead && fk < 0.12f;
                    // breite, schwere Kronen wie im Vorbild (Laubbäume oft breiter als hoch)
                    const f32 cr = (birch ? 2.6f : thin ? 3.7f : 4.4f) * sc * (sp.tropical ? 1.2f : 1.f);
                    const glm::vec3 barkC = birch ? glm::vec3(0.8f, 0.78f, 0.72f) : glm::vec3(0.36f, 0.33f, 0.29f);
                    if (!dead) { fallCol = leaf; fallR = cr; }
                    if (dead || sparse) {
                        std::vector<glm::vec3> tips;
                        const int nl = 3 + (int)(rng.f() * 2.f);
                        for (int k = 0; k < nl; ++k) {
                            const f32 a = rng.f() * 6.28f;
                            const glm::vec3 d = glm::normalize(glm::vec3(std::cos(a), 0.8f + 0.6f * rng.f(), std::sin(a)));
                            limb(m, top - glm::vec3(0, 0.3f, 0), d, cr * (dead ? 0.85f : 0.7f), tr * 0.55f, far ? 0 : (dead ? 2 : 1),
                                 dead ? glm::vec3(0.46f, 0.43f, 0.39f) : barkC, birch ? PBirch : PTrunk, rng, 0.15f, &tips, dead);
                        }
                        if (sparse)
                            for (const glm::vec3& t : tips) {
                                const f32 rs = cr * (0.32f + 0.18f * rng.f()) * (far ? 1.4f : 1.f);
                                blob(m, t + glm::vec3(0, rs * 0.3f, 0), glm::vec3(rs, rs * 0.75f, rs), leaf * (0.9f + 0.25f * rng.f()),
                                     rng, !far, PLeaf, 0.7f, 0.18f, 0.35f);
                            }
                    } else {
                        // Krone wie im Vorbild, gewachsen statt aus Ballen gebaut: der Stamm teilt sich
                        // in 4–6 Äste, die sich in Zweige verzweigen; die Blätter wachsen in kleinen
                        // Büscheln an den Zweigspitzen und entlang der Zweige. Fern: einfache Ballen.
                        // jeder Baum anders: Zahl, Richtung, Länge und Ansatzhöhe der Äste zufällig,
                        // die Krone neigt sich etwas zur Seite (zum Licht), mal ein kurzer Ast
                        const int nl = (thin || birch ? 3 : 4) + (int)(rng.f() * 3.99f);
                        const f32 a0 = rng.f() * 6.2831f;
                        const f32 la = rng.f() * 6.2831f, lean2 = 0.3f * rng.f();   // Kronenneigung
                        const glm::vec3 lightDir(std::cos(la), 0.f, std::sin(la));
                        std::vector<glm::vec3> tips;
                        for (int k = 0; k < nl; ++k) {
                            const f32 a = a0 + 6.2831f * (f32)k / (f32)nl + (rng.f() - 0.5f) * 1.7f;   // unregelmäßig
                            f32 rise = (birch ? 1.1f : thin ? 0.85f : 0.62f) * (0.6f + 0.8f * rng.f());
                            if (k == 0) rise = 2.6f + 1.5f * rng.f();   // ein Ast wächst mittig nach oben und trägt die Kronenmitte
                            const glm::vec3 dir = glm::normalize(glm::vec3(std::cos(a), rise, std::sin(a)) + lightDir * lean2);
                            const bool stub = rng.f() < 0.15f;   // mal ein kurzer Ast
                            const f32 len = cr * (stub ? 0.5f : 0.7f + 0.7f * rng.f());
                            // Ansatz mal tiefer am Stamm, mal ganz oben
                            const glm::vec3 base = glm::vec3(x, y, z) + (top - glm::vec3(x, y, z)) * (0.75f + 0.25f * rng.f())
                                                 - glm::vec3(0.f, cr * 0.15f, 0.f);
                            if (far) {   // fern: wenige große Blätter am Astende (billig, aber nicht eckig)
                                const f32 rs = cr * (0.6f + 0.15f * rng.f()) * (stub ? 0.6f : 1.f);
                                t_leafCap = 10; t_leafSize = 2.4f;
                                blob(m, base + dir * len + glm::vec3(0.f, rs * 0.25f, 0.f), glm::vec3(rs, rs * 0.85f, rs),
                                     leaf * (0.88f + 0.22f * rng.f()), rng, true, PLeaf, 0.75f);
                                t_leafCap = 0; t_leafSize = 1.f;
                                continue;
                            }
                            // Ast mit Zweigen (nah zwei Verzweigungsebenen, mittel eine)
                            limb(m, base, dir, len * 0.62f, tr * (0.4f + 0.2f * rng.f()), t_leafy ? 2 : 1,
                                 barkC, birch ? PBirch : PTrunk, rng, 0.1f, &tips, false);
                        }
                        if (far) {
                            t_leafCap = 14; t_leafSize = 2.4f;
                            blob(m, top + glm::vec3(0.f, cr * 1.0f, 0.f), glm::vec3(cr * 0.7f), leaf, rng, true, PLeaf, 0.7f);
                        }
                        // Blattbüschel an Zweigspitzen und entlang der Zweige (Anzahl je Büschel begrenzt)
                        // Belaubung je Baum etwas anders (mal dichter, mal lockerer)
                        const f32 dens = 0.8f + 0.45f * rng.f();
                        t_leafCap = (int)((t_leafy ? 56.f : 18.f) * dens);
                        t_leafSize = t_leafy ? 1.4f : 1.9f;   // mittel: weniger, größere Blätter (weniger Büschel, da eine Zweigebene)
                        for (const glm::vec3& tp : tips) {
                            const f32 rs = cr * (t_leafy ? 0.25f : 0.40f) * (0.85f + 0.3f * rng.f());
                            blob(m, tp + glm::vec3(0.f, rs * 0.25f, 0.f), glm::vec3(rs, rs * 0.8f, rs),
                                 leaf * (0.86f + 0.24f * rng.f()), rng, true, PLeaf, 0.75f);
                        }
                        // oben zur Mitte hin geschlossen (sonst wirkt die Krone kahl)
                        // Kronenmitte trägt der mittlere Ast (kein schwebendes Büschel)
                        t_leafCap = 0; t_leafSize = 1.f;
                    }
                    ch.trunks.push_back({ x, z, tr + 0.1f });
                }
                }   // keine Palme
                spherizeCrown(m, vStart);
                // große Bäume: ganzes Modell um den Fußpunkt vergrößern (Blätter wachsen mit)
                for (size_t i = vStart; i < m.v.size(); ++i) {
                    RockVertex& v = m.v[i];
                    v.x = x + (v.x - x) * kTreeScale; v.y = y + (v.y - y) * kTreeScale; v.z = z + (v.z - z) * kTreeScale;
                }
                for (size_t i = tStart; i < ch.trunks.size(); ++i) ch.trunks[i].r *= kTreeScale;
                if (!far && t_leafy && coneR > 0.f) {   // Zapfen unter Nadelbäumen
                    const int nc = 4 + (int)(rng.f() * 7.f);
                    for (int k = 0; k < nc; ++k) {
                        const f32 a = rng.f() * 6.2831f, d = coneR * kTreeScale * (0.15f + 0.85f * rng.f() * rng.f());
                        const f32 cx2 = x + std::cos(a) * d, cz2 = z + std::sin(a) * d;
                        const f32 cy2 = detailedHeight(world, o, cx2, cz2, 1.f, nullptr);
                        if (waterY != kNoWater && cy2 < waterY + 0.05f) continue;
                        m.base = { cx2, cy2, cz2 };
                        const f32 cl = 0.09f + 0.06f * rng.f();
                        const glm::vec3 ax = glm::normalize(glm::vec3(std::cos(a * 3.f), 0.15f, std::sin(a * 3.f)));
                        tube(m, glm::vec3(cx2, cy2 + cl * 0.45f, cz2) - ax * cl, glm::vec3(cx2, cy2 + cl * 0.45f, cz2) + ax * cl,
                             cl * 0.55f, cl * 0.25f, 5, 1, { 0, 0, 0 }, glm::vec3(0.45f, 0.30f, 0.18f) * (0.85f + 0.3f * rng.f()), PTrunk, 0.f, 0.f);
                    }
                }
                // ganz nah: unter Laubbäumen liegen hier und da einzelne Blätter am Boden
                // (auch auf Pfaden), dichter am Stamm, lockerer zum Kronenrand
                if (!far && t_leafy && fallCol.x >= 0.f) {
                    const int nf = 70 + (int)(rng.f() * 50.f);
                    const f32 R = fallR * kTreeScale * 0.85f;
                    for (int k = 0; k < nf; ++k) {
                        const f32 a = rng.f() * 6.2831f, d = R * (0.08f + 0.92f * rng.f() * rng.f());   // dichter am Stamm
                        const f32 lx = x + std::cos(a) * d, lz = z + std::sin(a) * d;
                        const f32 ly = detailedHeight(world, o, lx, lz, 1.f, nullptr) + 0.035f;
                        if (waterY != kNoWater && ly < waterY + 0.05f) continue;
                        // Farbe: wie die Krone, teils schon gelb/braun (länger gefallen)
                        const f32 age2 = rng.f();
                        const glm::vec3 lc = glm::mix(fallCol, glm::mix(glm::vec3(0.78f, 0.62f, 0.22f), glm::vec3(0.50f, 0.36f, 0.20f), rng.f()),
                                                      age2 * age2 * 0.85f) * (0.85f + 0.25f * rng.f());
                        const f32 len = 0.24f + 0.16f * rng.f(), wid = len * (0.5f + 0.15f * rng.f()), rot = rng.f() * 6.2831f;
                        const glm::vec3 ax(std::cos(rot), 0.f, std::sin(rot)), sd(-ax.z, 0.f, ax.x);
                        const glm::vec3 c(lx, ly, lz), tilt(0.f, (rng.f() - 0.5f) * 0.05f, 0.f);
                        const u32 pc = packC(lc, PLeaf, 0.f), b0 = (u32)m.v.size();
                        m.base = c;
                        m.vert(c - ax * len, { 0, 1, 0 }, pc);
                        m.vert(c + sd * wid + tilt, { 0, 1, 0 }, pc);
                        m.vert(c + ax * len * 1.1f, { 0, 1, 0 }, pc);
                        m.vert(c - sd * wid - tilt, { 0, 1, 0 }, pc);
                        m.idx.insert(m.idx.end(), { b0, b0 + 1, b0 + 2, b0, b0 + 2, b0 + 3 });
                    }
                }
            }
        }

    // ── Wüste: Tafelberge und Felsnadeln (Raster 640 m, selten) ──
    if (false && sp.desert) {   // ersetzt durch zusammenhängendes Canyon-Land im Gelände (mesaAt)
        constexpr f32 kB = 640.f;
        const i64 bx0 = (i64)std::floor(x0 / kB), bz0 = (i64)std::floor(z0 / kB);
        const i64 bx1 = (i64)std::floor((x0 + size) / kB), bz1 = (i64)std::floor((z0 + size) / kB);
        for (i64 bz = bz0; bz <= bz1; ++bz)
            for (i64 bx = bx0; bx <= bx1; ++bx) {
                Rng rng(cellSeed(bx, bz, 0xb077e5u));
                if (rng.f() > 0.35f) continue;
                const f32 x = (bx + 0.15f + 0.7f * rng.f()) * kB, z = (bz + 0.15f + 0.7f * rng.f()) * kB;
                if (x < x0 || x >= x0 + size || z < z0 || z >= z0 + size) continue;   // gehört in ein anderes Stück
                const f32 y = detailedHeight(world, o, x, z, 1.f, nullptr);
                m.base = { x, y, z };
                const bool spire = rng.f() < 0.35f;
                const f32 r = spire ? 14.f + 12.f * rng.f() : 45.f + 70.f * rng.f();
                const f32 hgt = spire ? 40.f + 50.f * rng.f() : 30.f + 60.f * rng.f();
                if (far) butte(m, { x, y, z }, r, hgt, rng, true);   // sichtbar nur in der fernen Stufe (keine Überblendung)
                else { m.base = { x, y, z }; (void)hgt; }
                ch.trunks.push_back({ x, z, r * 0.95f });           // fest: nahe Stufe
            }
    }

    if (m.idx.empty()) return ch;
    ch.mn = glm::vec3(1e30f); ch.mx = glm::vec3(-1e30f);
    for (const auto& v : m.v) { ch.mn = glm::min(ch.mn, glm::vec3(v.x, v.y, v.z)); ch.mx = glm::max(ch.mx, glm::vec3(v.x, v.y, v.z)); }
    ch.vb = bgfx::createVertexBuffer(bgfx::copy(m.v.data(), (u32)(m.v.size() * sizeof(RockVertex))), RockVertex::layout);
    ch.tris = (u32)(m.idx.size() / 3);
    ch.ib = bgfx::createIndexBuffer(bgfx::copy(m.idx.data(), (u32)(m.idx.size() * sizeof(u32))), BGFX_BUFFER_INDEX32);
    if (far) ch.trunks.clear();   // fest sind nur die nahen
    return ch;
}

void TreeField::updateLevel(std::unordered_map<i64, Chunk>& map, f32 chunk, i32 radius, bool far,
                            const glm::vec3& focus, WorldData& world, const WorldOrigin& o, f64 budget) {
    const i32 fcx = (i32)std::floor(focus.x / chunk), fcz = (i32)std::floor(focus.z / chunk);
    for (auto it = map.begin(); it != map.end();) {
        const i32 cx = (i32)(it->first >> 32), cz = (i32)(u32)(it->first & 0xFFFFFFFF);
        // fertige Stücke etwas länger behalten: beim Hin- und Herlaufen nichts neu rechnen
        if (std::abs(cx - fcx) > radius + 2 || std::abs(cz - fcz) > radius + 2) { destroy(it->second); it = map.erase(it); }
        else ++it;
    }
    const u64 t0 = SDL_GetPerformanceCounter();
    const f64 limit = budget * (f64)SDL_GetPerformanceFrequency();
    i32 built = 0;
    auto more = [&] { return built == 0 || (f64)(SDL_GetPerformanceCounter() - t0) < limit; };
    for (i32 r = 0; r <= radius && more(); ++r)
        for (i32 dz = -r; dz <= r && more(); ++dz)
            for (i32 dx = -r; dx <= r && more(); ++dx) {
                if (std::max(std::abs(dx), std::abs(dz)) != r) continue;
                const i64 k = key(fcx + dx, fcz + dz);
                const bool wantLeafy = !far && r <= kLeafRing;
                auto it = map.find(k);
                if (it != map.end()) {
                    // ganz nah: Kronen aus einzelnen Blättern; weiter weg wieder schlicht (mit Abstand, kein Hin und Her)
                    const bool rebuild = (wantLeafy && !it->second.leafy) || (it->second.leafy && r > kLeafRing + 1);
                    if (!rebuild) continue;
                    destroy(it->second);
                }
                map[k] = build(fcx + dx, fcz + dz, far, wantLeafy, world, o);
                ++built;
            }
}

void TreeField::update(const glm::vec3& focus, WorldData& world, const WorldOrigin& o) {
    if (density <= 0.f) { release(); return; }
    updateLevel(m_near, kNearChunk, kNearRadius, false, focus, world, o, 0.002);
    updateLevel(m_far,  kFarChunk,  kFarRadius,  true,  focus, world, o, 0.0015);
}

void TreeField::draw(bgfx::ViewId view, bgfx::ProgramHandle program, bool far, bool cull) const {
    const auto& map = far ? m_far : m_near;
    for (const auto& [k, c] : map) {
        if (!bgfx::isValid(c.vb)) continue;
        if (cull && !cullFrustum().visible(c.mn, c.mx, 4.f)) continue;
        bgfx::setVertexBuffer(0, c.vb);
        bgfx::setIndexBuffer(c.ib);
        bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_WRITE_Z
                       | BGFX_STATE_DEPTH_TEST_LESS | BGFX_STATE_MSAA);   // ohne Rückseiten-Auslassung: Blätter/Zweige beidseitig
        bindShadowMap();
        bindCanyon();
        bgfx::submit(view, program);
    }
}

void TreeField::drawShadow(bgfx::ViewId view, bgfx::ProgramHandle program, const glm::vec3& c, f32 radius) const {
    for (const auto& [k, ch] : m_near) {
        if (!bgfx::isValid(ch.vb)) continue;
        if (ch.mx.x < c.x - radius || ch.mn.x > c.x + radius || ch.mx.z < c.z - radius || ch.mn.z > c.z + radius) continue;
        bgfx::setVertexBuffer(0, ch.vb);
        bgfx::setIndexBuffer(ch.ib);
        bgfx::setState(BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS);
        bgfx::submit(view, program);
    }
}

bool TreeField::nearestTrunk(f32 x, f32 z, f32 minR, glm::vec2& out) const {
    f32 best = 1e30f;
    for (const auto& [k, c] : m_near)
        for (const Trunk& t : c.trunks) {
            const f32 d = (t.x - x) * (t.x - x) + (t.z - z) * (t.z - z);
            if (t.r >= minR && d < best) { best = d; out = { t.x, t.z }; }
        }
    return best < 1e29f;
}

void TreeField::printStats() const {
    u64 leafy = 0, nearT = 0, farT = 0; int nl = 0, nn = 0, nf = 0;
    for (const auto& [k, c] : m_near) { if (c.leafy) { leafy += c.tris; ++nl; } else { nearT += c.tris; ++nn; } }
    for (const auto& [k, c] : m_far) { farT += c.tris; ++nf; }
    std::printf("Baeume: blattnah %llu (%d Stuecke)  nah %llu (%d)  fern %llu (%d)\n",
                (unsigned long long)leafy, nl, (unsigned long long)nearT, nn, (unsigned long long)farT, nf);
}

bool TreeField::blocked(f32 x, f32 z, f32 pad, glm::vec2* push) const {
    const i32 cx = (i32)std::floor(x / kNearChunk), cz = (i32)std::floor(z / kNearChunk);
    for (i32 dz = -1; dz <= 1; ++dz)
        for (i32 dx = -1; dx <= 1; ++dx) {
            auto it = m_near.find(key(cx + dx, cz + dz));
            if (it == m_near.end()) continue;
            for (const Trunk& t : it->second.trunks) {
                const f32 ox = x - t.x, oz = z - t.z, rr = t.r + pad;
                if (ox * ox + oz * oz < rr * rr) {
                    if (push) { const f32 l = std::max(std::sqrt(ox * ox + oz * oz), 1e-3f); *push = glm::vec2(ox, oz) / l * (rr - l); }
                    return true;
                }
            }
        }
    return false;
}

} // namespace wg
