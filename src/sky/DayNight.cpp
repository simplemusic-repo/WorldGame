#include "DayNight.h"

#include <algorithm>
#include <cmath>
#include <ctime>

namespace wg {

namespace {
constexpr f32 kPi = 3.14159265358979f;
f32 sstep(f32 a, f32 b, f32 x) { const f32 t = std::clamp((x - a) / (b - a), 0.f, 1.f); return t * t * (3.f - 2.f * t); }
} // namespace

f64 DayNight::clockHours() const {
    if (!realTime) return (f64)time * 24.0;
    const f64 zone = std::round(longitude / 15.0);   // Zonenzeit (ganze Stunden)
    f64 h = (m_utc - std::floor(m_utc)) * 24.0 + zone;
    h = std::fmod(h + 48.0, 24.0);
    return h;
}

void DayNight::update(f32 dt) {
    if (realTime) {
        // echte Zeit: Weltzeit (UTC) von der Systemuhr; Sonnenstand = wahre Ortszeit nach Längengrad
        const std::time_t now = std::time(nullptr);
        m_utc = (f64)(now % 86400) / 86400.0;
        const std::tm* g = std::gmtime(&now);
        dayOfYear = g ? (f64)g->tm_yday : 172.0;
        m_init = true;
        const f64 local = m_utc + longitude / 360.0;
        time = (f32)(local - std::floor(local));
    } else
    // Weltzeit läuft überall gleich; die Ortszeit (Sonnenstand) hängt vom Längengrad ab
    if (!m_init && !placed) { time += dt / dayLength; time -= std::floor(time); }
    else if (!m_init) {
        m_init = true;
        m_utc = (f64)time - longitude / 360.0;   // Startwert von time = Ortszeit am Startpunkt
        if (dayOfYear < 0.0) {
            const std::time_t now = std::time(nullptr);
            const std::tm* tmv = std::localtime(&now);
            dayOfYear = tmv ? (f64)tmv->tm_yday : 172.0;
        }
    }
    if (m_init) {
        m_utc += (f64)dt / (f64)dayLength;
        const f64 local = m_utc + longitude / 360.0;
        time = (f32)(local - std::floor(local));
    }
    // Jahreszeit: Deklination der Sonne (Winter auf der Nordhalbkugel: Sonne tief, Tage kurz)
    const f64 doy = dayOfYear + std::floor(m_utc);
    const f64 decl = -23.44 * kPi / 180.0 * std::cos(2.0 * kPi * (doy + 10.0) / 365.0);

    // Himmelskugel für den Ort auf der Erde: Breite φ, Stundenwinkel H,
    // Deklination δ → lokale Richtung (x = Osten, y = oben, z = Süden).
    // Die Sonne steht je nach Jahreszeit auf δ (Wendekreise ±23,4°), der Mond
    // ihr gegenüber (Vollmond). Dieselbe Drehung gilt für die Sterne.
    const f64 phi = latitude * kPi / 180.0;
    auto sky = [&](f64 H, f64 dec) {
        const f64 up = std::sin(phi) * std::sin(dec) + std::cos(phi) * std::cos(dec) * std::cos(H);
        const f64 north = std::cos(phi) * std::sin(dec) - std::sin(phi) * std::cos(dec) * std::cos(H);
        const f64 east = -std::cos(dec) * std::sin(H);
        return glm::normalize(glm::vec3((f32)east, (f32)up, (f32)-north));
    };
    const f64 Hsun = 2.0 * kPi * (time - 0.5);          // Mittag: Sonne im Meridian
    siderealAngle = (f32)Hsun;                          // Sonne bei Rektaszension 0
    sunDir  = sky(Hsun, decl);
    moonDir = sky(Hsun - kPi, -decl + 0.09);            // gegenüber, leicht versetzt
    celestialPole = glm::normalize(glm::vec3(0.f, (f32)std::sin(phi), (f32)-std::cos(phi)));

    const f32 se = sunDir.y, me = moonDir.y;
    const f32 day    = sstep(-0.10f, 0.18f, se);           // 0 Nacht … 1 Tag
    const f32 low    = 1.f - sstep(0.05f, 0.40f, se);      // tief stehende Sonne
    sunset = day * low * sstep(-0.12f, 0.02f, se) * 0.9f + (1.f - day) * sstep(-0.18f, -0.02f, se) * 0.6f;
    sunset = std::clamp(sunset, 0.f, 1.f);

    sunVisible  = sstep(-0.06f, 0.02f, se);
    moonVisible = sstep(-0.06f, 0.04f, me) * (1.f - day * 0.6f);
    stars       = 1.f - sstep(-0.18f, 0.02f, se);

    // Licht: tagsüber die Sonne, nachts der Mond (Wechsel, wenn beide schwach sind)
    const f32 wSun  = sstep(-0.05f, 0.15f, se);
    const f32 wMoon = sstep(0.0f, 0.2f, me) * (1.f - wSun);
    const glm::vec3 sunCol  = glm::mix(glm::vec3(1.00f, 0.96f, 0.88f), glm::vec3(1.0f, 0.62f, 0.40f), low);
    const glm::vec3 moonCol = glm::vec3(0.42f, 0.50f, 0.70f) * 0.65f;
    lightColor = sunCol * wSun + moonCol * wMoon;
    lightDir   = -(wSun >= wMoon ? sunDir : moonDir);
    // tief stehendes Licht nie ganz waagerecht (sonst fast nur Schatten)
    lightDir.y = std::min(lightDir.y, -0.12f);
    lightDir   = glm::normalize(lightDir);
    ambient    = glm::mix(0.31f, 0.55f, day);               // nachts nicht ganz dunkel (etwa 13 % dunkler als früher)
    shadowStrength = 0.62f * wSun + 0.35f * wMoon;

    // Himmel
    const glm::vec3 dayZ(0.36f, 0.64f, 0.93f), dayH(0.66f, 0.85f, 0.97f);
    const glm::vec3 nightZ(0.07f, 0.10f, 0.24f), nightH(0.16f, 0.22f, 0.38f);
    const glm::vec3 duskZ(0.34f, 0.42f, 0.66f), duskH(0.98f, 0.70f, 0.52f);
    skyZenith  = glm::mix(glm::mix(nightZ, dayZ, day), duskZ, sunset * 0.6f);
    skyHorizon = glm::mix(glm::mix(nightH, dayH, day), duskH, sunset * 0.75f);
}

} // namespace wg
