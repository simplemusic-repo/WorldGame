#pragma once
#include "WorldFormat.h"
#include <cmath>
#include <cstdint>

// ─────────────────────────────────────────────────────────────────
//  BiomeClassifier
//
//  Bestimmt das Biom eines Punktes rein aus physikalischen Daten:
//  Breitengrad, Höhe, theoretischer Niederschlag, Temperatur.
//  KEINE menschlichen Landnutzungsdaten — nur natürliche Zonen.
//
//  Modell basiert auf Whittaker-Biome + Höhenzonierung
// ─────────────────────────────────────────────────────────────────

class BiomeClassifier {
public:
    // Klassifiziert einen Landpunkt
    // lat: -90..+90, lon: -180..+180, elevation_m: Höhe in Metern
    static uint8_t classify(double lat, double lon, int16_t elevation_m) {
        // Höhen-basierte Überschreibungen zuerst
        if (elevation_m > 4800)  return 14; // Gletscher/Eis
        if (elevation_m > 3800)  return 13; // Fels/Geröll
        if (elevation_m > 2800)  return 12; // Alpin

        const double absLat = std::abs(lat);

        // Schätze Jahresmitteltemperatur (°C) nach Breitengrad + Höhe
        // Lapse rate: -6.5°C pro 1000m Höhe
        double baseTemp = estimateBaseTemp(absLat);
        double temp = baseTemp - (elevation_m / 1000.0) * 6.5;

        // Schätze Jahresniederschlag (mm) nach Breitengrad + Kontinentalität
        double precip = estimatePrecip(lat, lon, absLat, elevation_m);

        // Küstennahe Feuchtgebiete (flach + nass)
        if (elevation_m < 10 && precip > 500) {
            return 3; // Feuchtgebiet/Sumpf
        }

        // Polar / Tundra
        if (temp < -10.0)  return 11; // Polarwüste
        if (temp < 0.0)    return 4;  // Tundra

        // Heiße Wüste
        if (temp > 20.0 && precip < 150) return 10; // Wüste

        // Savanne / Trockengras
        if (temp > 15.0 && precip < 500 && precip >= 150) return 8;

        // Steppe / gemäßigtes Grasland
        if (temp > 5.0 && precip < 400 && absLat > 30.0) return 9;

        // Taiga (kalt + feucht genug)
        if (temp < 5.0 && precip > 200) return 5;

        // Tropischer Regenwald
        if (temp > 20.0 && precip > 1500) return 7;

        // Gemäßigter Laubwald (default für gemäßigte Breiten)
        if (temp > 5.0 && precip > 400) return 6;

        // Steppe als Fallback für trockene gemäßigte Zonen
        return 9;
    }

    // Strand-Erkennung (niedrig + Küste)
    static bool isBeach(int16_t elevation_m) {
        return elevation_m >= 0 && elevation_m < 20;
    }

private:
    // Vereinfachtes Temperaturmodell nach Breitengrad
    static double estimateBaseTemp(double absLat) {
        // Äquator ~27°C, Pole ~-30°C
        // Annäherung: Cosinus-förmig
        return 27.0 * std::cos(absLat * M_PI / 180.0) - 2.0;
    }

    // Vereinfachtes Niederschlagsmodell
    // Berücksichtigt: ITCZ (Äquator), Westwindzone, Kontinentalität
    static double estimatePrecip(double lat, double lon,
                                  double absLat, int16_t elev) {
        double p = 0.0;

        // ITCZ: Äquatoriale Regenzone (0–10°)
        if (absLat < 10.0)
            p = 1800.0 - absLat * 50.0;

        // Subtropische Trockenzone (15–35°)
        else if (absLat < 35.0)
            p = 150.0 + (35.0 - absLat) * 10.0;

        // Westwindzone (35–60°): feucht
        else if (absLat < 60.0)
            p = 400.0 + (absLat - 35.0) * 10.0;

        // Polar (60–90°): trocken
        else
            p = 300.0 - (absLat - 60.0) * 8.0;

        // Kontinentalitäts-Dämpfung: Inneres der Kontinente trockener
        // Grobe Heuristik: Entfernung von ±180° oder ±0° Länge
        // (vereinfacht — echte Kontinentalität wäre komplexer)
        double continentality = continentalityFactor(lat, lon);
        p *= continentality;

        // Leeseiten von Bergen: trockener (Regenschatten)
        if (elev > 500) p *= 1.2; // Luv-Seite: feuchter
        if (elev > 1500) p *= 0.8;

        return std::max(50.0, p);
    }

    // 0.3 (Kontinentinneres) bis 1.0 (Küste/Ozean)
    static double continentalityFactor(double lat, double lon) {
        // Sehr vereinfacht: Atlantik-Einfluss auf Europa/Amerika
        // Realismus reicht für Fantasiewelt-Biome
        (void)lat;
        // Längen nahe ±20° (Atlantikküsten) feuchter
        double distAtlantic = std::min(std::abs(lon + 20.0),
                                        std::abs(lon - 160.0));
        if (distAtlantic < 30.0) return 1.0;
        if (distAtlantic < 60.0) return 0.8;
        if (distAtlantic < 90.0) return 0.6;
        return 0.4;
    }
};
