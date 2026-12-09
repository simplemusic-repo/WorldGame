$input v_normal, v_color0, v_info, v_worldPos, v_flow

// ─────────────────────────────────────────────────────────────
//  Gelände-Fragment-Shader im BotW-Stil
//
//  Die Welt-Datei liefert nur Klimafarbe, Höhe und Wasser. Alles
//  andere wird hier "gemalt":
//    gemalte Bodentextur  → weiche Flecken, Pinselstriche, Erdstellen
//    Almwiese / Schnee    → aus Höhe + Breitengrad (unregelmäßige Grenzen)
//    Fels                 → aus der Steilheit (ausgefranst)
//    Strand               → knapp über dem Meer
//  Licht weich und leicht verwaschen, nirgends harte gerade Kanten.
// ─────────────────────────────────────────────────────────────

#include <bgfx_shader.sh>
#include "wg_common.sh"
#include "wg_rock.sh"

uniform vec4 u_lightDir;    // xyz = Richtung, in die das Licht fällt
uniform vec4 u_lightColor;  // rgb = Sonnen-/Mondfarbe, a = Umgebungslicht
uniform vec4 u_camPos;      // xyz = Kameraposition
uniform vec4 u_fogColor;    // rgb = Dunstfarbe (= Himmel am Horizont)
uniform vec4 u_fogParams;   // x = Beginn (m), y = Ende (m), z = Stärke
uniform vec4 u_holeRect;    // xmin, zmin, xmax, zmax: hier liegt das feine Bodennetz
uniform vec4 u_quality;     // x = Bodendetails (0 niedrig … 2 hoch), y = Wasser
SAMPLER2D(s_forestTex, 12);  // Waldboden (Nadelstreu)
SAMPLER2D(s_snowTex, 13);    // gemalter Schnee (Tileset)
SAMPLER2D(s_sandTex, 14);    // gemalter Wüstensand (Tileset)
SAMPLER2D(s_crackTex, 15);   // rissige trockene Erde (Tileset)
SAMPLER2D(s_canyonWall, 0);  // Canyon-Wand (Tileset) für Steilhänge im Trockenland
SAMPLER2D(s_wearTex, 11);    // Trampelpfade: wie oft dort gelaufen wurde (0 … 1 = ~200×)
uniform vec4 u_wearRect;     // x0, z0, 1/Größe, an

// Waldboden ohne sichtbare Wiederholung: zwei gedrehte Lagen, weich gemischt
vec3 wg_forestTex(vec2 q, float bias)
{
    vec2 a = q * 0.24;
    vec2 b = vec2(q.x * 0.81 - q.y * 0.59, q.x * 0.59 + q.y * 0.81) * 0.19 + vec2(0.37, 0.71);
    float m = smoothstep(0.3, 0.7, wg_noise(q * 0.09 + vec2(4.0, 2.0)));
    // Kachel aus dem Tileset (Gras mit Erdflecken), auf die Waldboden-Grundfarbe geeicht
    return mix(texture2DBias(s_forestTex, a, bias).rgb, texture2DBias(s_forestTex, b, bias).rgb, m) * vec3(0.395, 0.298, 0.474);
}

float snowLine(float alat)
{
    if (alat < 30.0) return mix(5000.0, 4600.0, alat / 30.0);
    if (alat < 45.0) return mix(4600.0, 2900.0, (alat - 30.0) / 15.0);
    if (alat < 60.0) return mix(2900.0, 1500.0, (alat - 45.0) / 15.0);
    if (alat < 70.0) return mix(1500.0,  300.0, (alat - 60.0) / 10.0);
    return mix(300.0, -100.0, (alat - 70.0) / 20.0);
}

void main()
{
    if (v_worldPos.x > u_holeRect.x && v_worldPos.x < u_holeRect.z &&
        v_worldPos.z > u_holeRect.y && v_worldPos.z < u_holeRect.w)
        discard;

    float dist  = length(v_worldPos - u_camPos.xyz);
    vec2  q     = v_worldPos.xz;   // ohne Umbruch (sonst gerade Kanten im Muster)
    // Detailstufen je nach Entfernung (fern: nur große Flecken → kein Flimmern)
    float nearW = 1.0 - smoothstep(25.0, 140.0, dist);
    float midW  = 1.0 - smoothstep(250.0, 2500.0, dist);
    float farW  = 1.0 - smoothstep(6000.0, 60000.0, dist);
    float fineW = 1.0 - smoothstep(250.0, 450.0, dist);   // feine Rausch-Oktaven nur nah
    float fineN = 1.0 - smoothstep(120.0, 260.0, dist);   // Meter-Muster nur ganz nah

    // Normale leicht "malerisch" verbiegen → keine glatten Dreiecksflächen
    float bx = wg_fbm(q * 0.004 + vec2(3.0, 9.0)) - 0.5;
    float bz = wg_fbm(q * 0.004 + vec2(11.0, 2.0)) - 0.5;
    vec3  n  = normalize(normalize(v_normal) + vec3(bx, 0.0, bz) * 0.35 * farW);

    float h      = v_info.x;
    float alat   = abs(v_info.y);
    float slope  = 1.0 - n.y;
    // Alpha = 0.5 + Wassertiefe/4 (linear zwischen den Ecken) → die Uferlinie
    // folgt der echten Höhenlinie, weich und leicht unregelmäßig, nie zackig
    float wetA   = v_color0.a;

    // großräumige Unregelmäßigkeit für alle Grenzen
    float wob  = wg_fbm(q * 0.0011) - 0.5;
    float wob2 = wg_fbmD(q * 0.013 + vec2(7.0, 3.0), fineW) - 0.5;

    vec3 col = v_color0.rgb;
    float tq  = u_quality.x * step(dist, 2600.0);   // Bodendetails; jenseits 2,6 km sind die Texturen ohnehin ausgeblendet
    float hb  = 0.5;    // gemalte Höhe (für das Relief der Normalen)
    float wet = 0.0;    // feucht glänzend (Fels)
    float snowA = 0.0;  // Schnee (glatt: kein Relief)
    float bumpK = 0.3;  // Reliefstärke: Gras sanft; Waldboden, Steine und Fels kräftiger
    vec3  mac = wg_macro(q);
    // Bodenfarbe: weiche, gemalte Flecken in mehreren Größen
    float big   = wg_fbm(q * 0.0025);
    float mid   = wg_fbmD(q * 0.035 + vec2(1.0, 4.0), fineW);
    float small = wg_fbmN(q * 0.45, fineN);
    float strok = nearW > 0.0 ? wg_strokes(q * 1.3) : 0.5;
    col *= 0.90 + 0.20 * big * farW + (0.14 * mid - 0.07) * midW;
    col *= 1.0 + (0.10 * small + 0.10 * strok - 0.10) * nearW;
    // warme/kühle Zonen wie gemalt
    float tint = wg_noise(q * 0.0009 + vec2(17.0, 5.0));
    col *= mix(vec3(0.95, 1.0, 1.03), vec3(1.05, 1.0, 0.94), tint);

    // Grasboden-Textur: Muster aus dem Bild, Farbe aus der Vegetation
    {
        vec3  gt  = tq > 0.5 ? wg_groundTex(q, 0.08, 0.0) : vec3(0.42, 0.47, 0.23);
        vec3  avg = vec3(0.42, 0.47, 0.23);             // Mittelwert der Grastextur
        vec3  pat = gt / avg;
        // Wüste/Trockengebiete: gemalter Sand, stellenweise rissige Erde (Tileset)
        float sandE = smoothstep(0.10, 0.22, v_color0.r - v_color0.b) * smoothstep(0.55, 0.68, v_color0.r)
                    * smoothstep(-0.03, 0.03, v_color0.r - v_color0.g);
        float dryE  = smoothstep(0.02, 0.12, v_color0.r - v_color0.g) * (1.0 - sandE);   // Savanne, Trockenbusch
        if (tq > 0.5 && sandE + dryE > 0.01)
        {
            vec2  rq  = vec2(q.x * 0.8 - q.y * 0.6, q.x * 0.6 + q.y * 0.8);
            vec3  sp  = mix(texture2DBias(s_sandTex, q * 0.11, 0.8).rgb, texture2DBias(s_sandTex, rq * 0.073 + vec2(0.4, 0.2), 0.8).rgb,
                            smoothstep(0.35, 0.65, wg_noise(q * 0.012))) / vec3(0.992, 0.838, 0.541);
            vec3  cp  = texture2DBias(s_crackTex, rq * 0.12, 0.8).rgb / vec3(0.939, 0.727, 0.470);
            float crk = smoothstep(0.55, 0.75, wg_noise(q * 0.008 + vec2(7.0, 3.0)) * 0.8 + wg_noise(q * 0.05) * 0.2);
            vec3  dp  = mix(sp, cp, max(crk * sandE * 0.3, dryE * (0.3 + 0.6 * crk)));
            dp  = mix(dp, vec3_splat(dot(dp, vec3(0.333))), 0.6);   // Sand nicht zitronengelb
            pat = mix(pat, dp, clamp(sandE + dryE * 0.8, 0.0, 1.0));
        }
        vec3  tinted = pat * v_color0.rgb;
        col = mix(col, tinted * (0.92 + 0.16 * big), 0.70 * midW);   // Genshin: kaum Textur, Farbe zählt
        hb = dot(gt, vec3(0.299, 0.587, 0.114)) * 0.6;
        // der Boden wechselt: hellere und dunklere Flächen, trockene gelbliche
        // Stellen und sattgrüne Mulden (verschiedene Größen, weich)
        float gv1 = wg_fbmD(q * 0.028 + vec2(9.0, -3.0), fineW);
        float gv2 = wg_fbmD(q * 0.010 + vec2(-21.0, 6.0), fineW);
        float gv3 = wg_fbmD(q * 0.065 + vec2(2.0, 15.0), fineW);
        col *= mix(vec3(0.86, 0.92, 0.82), vec3(1.10, 1.06, 0.94), gv1 * 0.7 + gv3 * 0.3) * midW + (1.0 - midW);
        float dryP  = smoothstep(0.58, 0.76, gv2 + (gv3 - 0.5) * 0.3) * midW;
        col = mix(col, col * vec3(1.16, 1.06, 0.70), dryP * 0.55);
        float lushP = smoothstep(0.60, 0.78, gv3 + (gv1 - 0.5) * 0.4) * (1.0 - dryP) * midW;
        col = mix(col, col * vec3(0.82, 1.02, 0.80), lushP * 0.6);
    }
    // Wüstensand: Rippeln wie vom Wind (dunklere, geschwungene Wellenlinien)
    {
        float sandW = smoothstep(0.10, 0.22, v_color0.r - v_color0.b) * smoothstep(0.55, 0.68, v_color0.r)
                    * smoothstep(-0.03, 0.03, v_color0.r - v_color0.g);   // weich, sonst Kanten entlang der Dreiecke
        if (sandW > 0.001)
        {
            // Sand wie in BotW: feine Windrippeln (~35 cm), wellig verbogen, mal
            // unterbrochen, Richtung wechselt großräumig – dazu weiche verzweigte Kämme.
            // Wirkt durch das Relief (Licht/Schatten), nicht durch Farbe.
            vec2  wq   = q + vec2(wg_noise(q * 0.012), wg_noise(q * 0.012 + vec2(5.3, 1.7))) * 55.0
                           + vec2(wg_noise(q * 0.07 + vec2(3.3, 0.4)), wg_noise(q * 0.07 + vec2(8.1, 2.2))) * 4.0
                           + vec2(wg_noise(q * 0.21), wg_noise(q * 0.21 + vec2(2.1, 7.4))) * 1.2;
            float lam  = 0.24 + 0.22 * wg_noise(q * 0.05 + vec2(6.0, 3.0));                    // Abstand wechselt
            float ph   = dot(wq, vec2(0.93, 0.37)) / lam + wg_noise(q * 0.9) * 1.8;   // Kämme wackeln, gabeln sich
            float fr   = fract(ph);
            float prof = fr < 0.68 ? smoothstep(0.0, 0.68, fr) : 1.0 - smoothstep(0.68, 1.0, fr);   // flach hoch, steil ab
            float brk  = smoothstep(0.38, 0.72, wg_noise(q * 0.35 + vec2(1.0, 4.0))) * smoothstep(0.2, 0.6, wg_noise(q * 0.09 + vec2(4.0, 9.0)))
                       * (0.5 + 0.5 * wg_noise(q * 1.3));             // Rippeln laufen aus
            float nearR = 1.0 - smoothstep(6.0, 24.0, dist);
            float patchA = smoothstep(0.30, 0.60, wg_noise(q * 0.006 + vec2(9.0, 2.0)));
            float r1  = 1.0 - abs(wg_noise(wq * 0.09) * 2.0 - 1.0);
            float near2 = 1.0 - smoothstep(40.0, 160.0, dist);
            float rip  = prof * brk * nearR * (0.55 + 0.45 * patchA) + r1 * r1 * r1 * patchA * near2 * 0.5;
            col *= 1.0 - 0.05 * rip * sandW;     // kaum Farbe – das Relief macht die Wellen
            hb  += 0.16 * rip * sandW;
            bumpK = max(bumpK, 1.0 + 1.3 * sandW * nearR);
        }
    }
    // Wiesen: hier und da große kahle Stellen (Erde, Kies, Felsplatten) und
    // ganz leicht durchschimmerndes Gestein – weich ausgefranst
    {
        // nur auf grünem Boden – weich und unregelmäßig, sonst gerade Kanten entlang der Dreiecke
        float green = smoothstep(0.98, 1.16, v_color0.g / max(v_color0.r, 0.01) + (wg_noise(q * 0.05) - 0.5) * 0.12);
        float mb    = wg_meadowBare(q) * green;
        float rp    = wg_rockPeek(q) * green * (1.0 - mb);
        if (mb + rp > 0.001)
        {
            vec3  dirt = (tq > 0.5 ? wg_groundTex(q, 0.03, 1.0) : vec3(0.515, 0.478, 0.402)) * vec3(1.02, 0.94, 0.80);
            vec3  slb  = tq > 0.5 ? wg_top2(q, 0.025, 0.0) : vec3(0.55, 0.53, 0.50);
            vec3  grv  = tq > 0.5 ? wg_top2(q, 0.06, 1.0) : vec3(0.50, 0.46, 0.40);
            float sm   = smoothstep(0.55, 0.8, wg_noise(q * 0.03 + vec2(5.0, 1.0)));
            float gm   = smoothstep(0.45, 0.7, wg_noise(q * 0.05 + vec2(-2.0, 8.0)));
            vec3  bareC = mix(mix(dirt, grv, gm * 0.5), slb, sm * 0.22);   // vor allem Erde, kaum Pflaster
            // Rand: zuerst ragen helle Steine heraus (nach Helligkeit gemischt)
            float edge = clamp(mb + (dot(bareC, vec3(0.333)) - 0.45) * 0.5 * mb, 0.0, 1.0);
            col = mix(col, bareC, edge * 0.92);
            col = mix(col, slb * 0.95, rp * 0.12);   // kaum Pflaster-Muster (wirkte eingesetzt)
            hb  = mix(hb, dot(bareC, vec3(0.333)) * 1.2, edge);
            bumpK = max(bumpK, 1.0 + 1.6 * edge + 1.2 * rp);
        }
        // Trampelpfade aus Erde, Ränder durchschimmernd (Gras schaut durch)
        float pth = wg_path(q) * green * (1.0 - v_flow.x);
        if (pth > 0.001)
        {
            vec3  dirtP = (tq > 0.5 ? wg_groundTex(q, 0.05, 1.0) : vec3(0.515, 0.478, 0.402)) * vec3(1.10, 0.98, 0.80);
            float fray  = smoothstep(0.15, 0.85, pth + (wg_noise(q * 0.6) - 0.5) * 0.6);
            col = mix(col, dirtP, fray * 0.85);
            hb  = mix(hb, dot(dirtP, vec3(0.333)) * 0.9, fray);
        }
        // Trampelpfade, die durch Laufen entstehen: erst plattgetretenes, matteres
        // Gras, dann schimmert Erde durch, nach ~200× ein brauner Erdpfad
        if (u_wearRect.w > 0.5)
        {
            // leicht verbogen abtasten → natürlich geschwungene Ränder
            vec2  wq   = q + vec2(wg_noise(q * 0.45) - 0.5, wg_noise(q * 0.45 + vec2(7.0, 3.0)) - 0.5) * 1.1;
            vec2  wuv  = (wq - u_wearRect.xy) * u_wearRect.z;
            float wr   = texture2D(s_wearTex, wuv).r * step(0.0, wuv.x) * step(wuv.x, 1.0) * step(0.0, wuv.y) * step(wuv.y, 1.0);
            if (wr > 0.004)
            {
                float edgeN = (wg_noise(q * 0.9) - 0.5) * 0.35 + (wg_noise(q * 2.7) - 0.5) * 0.15;
                float flat_ = smoothstep(0.02, 0.45, wr);                       // plattgetreten
                // weicher, breiter Übergang; selbst ganz ausgetreten bleibt etwas Grün im Braun
                float dirt  = smoothstep(0.25, 1.1, wr + edgeN * 0.5 * wr) * 0.78;
                vec3  soilW = (tq > 0.5 ? wg_groundTex(q, 0.05, 1.0) : vec3(0.515, 0.478, 0.402)) * vec3(0.84, 0.72, 0.56);   // gedecktes, matschiges Braun
                soilW = mix(soilW, col * vec3(0.78, 0.70, 0.55), 0.3);         // Grün schimmert durch
                col = mix(col, col * vec3(0.88, 0.86, 0.74), flat_ * 0.45 * (1.0 - dirt));
                col = mix(col, soilW, dirt);
                hb  = mix(hb, dot(soilW, vec3(0.333)) * 0.8, dirt);
            }
        }
    }

    // Waldboden: unter den Bäumen kaum Gras – Nadelstreu (Nadelwald) bzw. Laub,
    // gemischt mit grünen, moosigen Flecken; weich ausgefranst zum Waldrand
    {
        float forF = v_flow.x * midW;
        if (forF > 0.005)
        {
            float nd   = v_flow.y;
            vec3  ft   = tq > 0.5 ? wg_forestTex(q, 2.4) : vec3(0.30, 0.23, 0.17);
            vec3  favg = vec3(0.30, 0.23, 0.17);
            // verwaschen und etwas heller (gemalt statt Foto)
            ft = mix(ft, favg, 0.65) * 1.22;   // dezent: wenig Kontrast
            vec3  needleC = ft * vec3(1.02, 1.0, 0.92);
            vec3  leafC   = ft * vec3(1.18, 0.98, 0.72);          // Laub: wärmer
            vec3  litter  = mix(leafC, needleC, nd);
            // der Waldboden wechselt: Zonen mit dichter Streu, nackter Erde,
            // Moosteppichen, Grasinseln und hellem Falllaub
            float zA = wg_fbmD(q * 0.055 + vec2(3.0, 41.0), fineW) * 0.75 + wg_fbmD(q * 0.014, fineW) * 0.25;
            float zB = wg_fbmD(q * 0.075 + vec2(-17.0, 5.0), fineW) * 0.75 + wg_fbmD(q * 0.02 + vec2(4.0, 1.0), fineW) * 0.25;
            float zC = wg_fbmD(q * 0.035 + vec2(23.0, -9.0), fineW);
            litter *= 0.78 + 0.45 * wg_fbmD(q * 0.06 + vec2(8.0, 8.0), fineW);         // hell/dunkel fleckig
            vec3  soil  = (tq > 0.5 ? wg_groundTex(q, 0.03, 1.0) : vec3(0.515, 0.478, 0.402)) * vec3(0.78, 0.66, 0.50);
            float bareZ = smoothstep(0.52, 0.68, zB);
            float mossZ = smoothstep(0.50, 0.66, zA);
            float fg    = wg_forestGrass(q);
            float fallZ = smoothstep(0.60, 0.78, zC) * (1.0 - nd);             // Laubwald: hellere Laubteppiche
            float moss = smoothstep(0.42, 0.72, wg_noise(q * 0.16 + vec2(2.0, 9.0)) + 0.25 * (wg_noise(q * 0.8) - 0.5));
            vec3  greenC = v_color0.rgb * vec3(0.80, 0.95, 0.70) * (0.85 + 0.3 * small);
            vec3  mossC  = v_color0.rgb * vec3(0.62, 0.92, 0.55) * (0.8 + 0.35 * mid);
            vec3  floorC = mix(litter, litter * vec3(1.25, 1.05, 0.75) + vec3(0.06, 0.03, 0.0), fallZ * 0.8);
            floorC = mix(floorC, soil, bareZ * 0.75);
            floorC = mix(floorC, greenC, clamp(0.06 + moss * 0.35, 0.0, 1.0) * (1.0 - bareZ));
            floorC = mix(floorC, mossC, mossZ * 0.85);
            floorC = mix(floorC, v_color0.rgb * (0.92 + 0.16 * small), fg * 0.85);   // Grasinseln
            // dazwischen karge Stellen: Kies, Steine und Felsplatten
            float stn = smoothstep(0.58, 0.78, wg_noise(q * 0.045 + vec2(-7.0, 3.0)) + 0.2 * (wg_noise(q * 0.4) - 0.5));
            float grv = smoothstep(0.50, 0.70, wg_noise(q * 0.11 + vec2(12.0, -4.0))) * (1.0 - stn);
            vec3  slbC = (tq > 0.5 ? wg_top2(q, 0.03, 0.0) : vec3(0.55, 0.53, 0.50)) * vec3(0.92, 0.95, 0.90);
            vec3  grvC = (tq > 0.5 ? wg_top2(q, 0.07, 1.0) : vec3(0.50, 0.46, 0.40)) * mix(vec3(1.0), litter * 2.2, 0.3);
            floorC = mix(floorC, grvC, grv * 0.55);
            floorC = mix(floorC, slbC, stn * 0.85);
            // ausgefranster Übergang
            float edge = clamp(forF * 1.25 + (wg_noise(q * 0.07) - 0.5) * 0.5, 0.0, 1.0);
            // Laubwald überwiegend grün (wie Genshin), Nadelwald mehr Streu
            floorC = mix(mix(greenC, floorC, 0.35 + 0.45 * nd), floorC, bareZ);
            col = mix(col, floorC, edge * 0.85);
            // Zweige und Nadeln heben sich ab, Steine ragen heraus
            // Relief aus einer weicheren Stufe der Textur (kein Flimmern)
            float fl = tq > 0.5 ? dot(wg_forestTex(q, 3.0), vec3(0.333)) : 0.25;
            fl *= (1.0 - mossZ * 0.6) * (1.0 - fg * 0.5);
            hb  = mix(hb, fl * 0.8 + stn * dot(slbC, vec3(0.333)) * 0.8, edge);
            bumpK = max(bumpK, 1.0 + 0.5 * edge);
        }
    }

    vec3 seabedC = vec3(0.80, 0.74, 0.54) * (0.9 + 0.2 * mid);   // Seegrund: Sand
    {
        // vereinzelte Erd- und trockene Stellen (nur im Grünen)
        float dirt = smoothstep(0.62, 0.78, wg_fbmD(q * 0.06 + vec2(31.0, 8.0), fineW)) * midW;
        col = mix(col, vec3(0.62, 0.54, 0.38) * (0.9 + 0.2 * small), dirt * 0.15);

        float snow = snowLine(alat) + wob * 500.0;
        float tree = snow - 900.0 + wob2 * 250.0;

        col = mix(vec3(0.90, 0.83, 0.60), col, smoothstep(2.0, 6.0 + wob2 * 4.0, h));                 // Strand
        col = mix(col, vec3(0.52, 0.62, 0.38) * (0.9 + 0.2 * mid), smoothstep(tree - 300.0, tree + 100.0, h));   // Almwiese
        // gemalte Felstextur mit Schichten (BotW: warmes Grau, weich)
        // Felswände wie in BotW gemalt: große weiche Formen, senkrechte
        // Rinnen und Wülste, warmes Grau, in Spalten ein Hauch Moos
        // an Wänden senkrecht gemalt, auf flachem Gelände von oben (keine Höhenringe)
        float bare   = smoothstep(tree - 150.0, tree + 700.0, h + wob * 350.0);
        float rock = 0.0, rockA = 0.0;
        // teure Fels-/Geröll-Texturen nur, wo es kahl oder geneigt ist
        if (bare > 0.001 || slope > 0.04)
        {
        float wall  = smoothstep(0.35, 0.75, slope);
        vec2  fp    = mix(v_worldPos.xz, vec2(v_worldPos.x * 0.7 + v_worldPos.z * 0.7, v_worldPos.y), wall);
        float r1    = wg_fbm(fp * vec2(0.018, 0.007) + vec2(3.0, 1.0));
        float r2    = wg_fbmD(fp * vec2(0.09, 0.035) + vec2(9.0, 4.0), fineW);
        float r3    = wg_noise(fp * vec2(0.6, 0.25));
        float layer = r1 * 0.55 + r2 * 0.35 + r3 * 0.10 * nearW;
        vec3  rockC = mix(vec3(0.44, 0.42, 0.40), vec3(0.74, 0.71, 0.67), smoothstep(0.25, 0.75, layer));
        rockC = mix(rockC, vec3(0.62, 0.58, 0.52), (wg_noise(q * 0.004) - 0.5) * 0.4 + 0.2);       // warme Zonen
        // Felswände mit der gemalten Felstextur (zwei Maßstäbe, nah sichtbar)
        // größer aufgetragen (Fels ~35 m, Bergboden ~22 m je Wiederholung)
        vec3 rockT = tq > 0.5 ? wg_rockTex(v_worldPos, n, 0.014, fract(wg_noise(q * 0.0005) * 3.0)) : rockC;
        // Detail beim Nahekommen: dieselbe Textur sehr fein darüber
        if (nearW > 0.0 && tq > 1.5)
        {
            vec3 rockD = wg_rockTex(v_worldPos, n, 0.105, fract(wg_noise(q * 0.0007) * 5.0 + 0.3));
            rockT *= mix(vec3_splat(1.0), rockD / max(dot(rockD, vec3(0.333)), 0.05) * 0.55 + 0.45, nearW * 0.7);
        }
        float rockL = dot(rockT, vec3(0.299, 0.587, 0.114));
        rockC = mix(rockC, rockT * (0.85 + 0.25 * big), 0.75 * midW);
        rockC = mix(rockC, vec3(0.40, 0.48, 0.30), smoothstep(0.55, 0.30, r2) * 0.22);              // Moos in Spalten
        // Nach oben immer kahler: erst lückige Matten, dann Geröll, dann Fels
        float patchy = wg_fbmD(q * 0.012 + vec2(13.0, 4.0), fineW);
        float bareA  = clamp(bare * (0.65 + 0.7 * patchy), 0.0, 1.0);
        vec3  scree  = mix(vec3(0.57, 0.54, 0.49), vec3(0.69, 0.65, 0.59), small) * (0.94 + 0.12 * mid);
        // Bergboden-Textur (Geröll, Steinplatten, Moos) für kahle Hänge
        vec3  mtex   = (tq > 0.5 ? wg_groundTex(q, 0.0225, 1.0) : vec3(0.515, 0.478, 0.402)) * 1.12;
        if (nearW > 0.0 && tq > 1.5)
        {
            vec3 mdet = wg_groundTex(q, 0.165, 1.0);
            mtex *= mix(vec3_splat(1.0), mdet / max(dot(mdet, vec3(0.333)), 0.05) * 0.5 + 0.5, nearW * 0.7);
        }
        // stellenweise feiner Kies statt Bergboden (weich nach Höhe gemischt)
        vec3  grav   = tq > 0.5 ? wg_top2(q, 0.055, 1.0) : vec3(0.50, 0.46, 0.40);
        float gravL  = dot(grav, vec3(0.299, 0.587, 0.114));
        float gravA  = smoothstep(0.0, 0.25, wg_fbm(q * 0.007 + vec2(41.0, 6.0)) - 0.48 + (gravL - 0.45) * 0.4);
        mtex = mix(mtex, grav * 1.05, gravA * 0.9);
        float mtexL  = dot(mtex, vec3(0.299, 0.587, 0.114));
        // Felsplatten: auf flacheren kahlen Stellen und im Fels (von oben gesehen)
        vec3  slab   = tq > 0.5 ? wg_top2(q, 0.0225, 0.0) : vec3(0.55, 0.53, 0.50);
        float slabL  = dot(slab, vec3(0.299, 0.587, 0.114));
        float slabF  = 1.0 - smoothstep(0.30, 0.55, slope);
        float slabM  = smoothstep(0.0, 0.2, wg_fbm(q * 0.0055 + vec2(8.0, 29.0)) - 0.45 + (slabL - 0.5) * 0.5);
        // Farbkarte: in den Bergen grauer, stellenweise bis fast schwarz
        float macA   = 0.35 + 0.55 * smoothstep(tree - 400.0, tree + 900.0, h);
        rockC = mix(rockC, slab * 1.05, slabF * slabM * 0.85);
        rockL = mix(rockL, slabL, slabF * slabM * 0.85);
        rockC = wg_macroTint(rockC, mac, macA);
        mtex  = wg_macroTint(mtex, mac, macA * 0.8);
        slab  = wg_macroTint(slab, mac, macA * 0.8);
        scree = mix(scree, mtex, 0.85 * midW);
        // Übergänge nach den gemalten Höhen: Geröll füllt Senken, Fels ragt heraus
        float screeA = smoothstep(0.15, 0.65, bareA + (mtexL - 0.45) * 0.35);
        col = mix(col, scree, screeA);
        // Felsplatten brechen aus dem kahlen Boden hervor
        float slabA = bareA * slabF * slabM * midW;
        col = mix(col, slab, slabA * 0.9);
        hb  = mix(hb, slabL * 1.3, slabA);
        rockA  = smoothstep(0.55, 0.95, bareA + (mid - 0.5) * 0.35 + (rockL - 0.5) * 0.4);
        col = mix(col, rockC, rockA);
        // Moos schimmert grün auf flacheren Felspartien (unterhalb der Schneegrenze)
        {
            float mz = smoothstep(0.52, 0.72, wg_fbmD(q * 0.012 + vec2(17.0, 3.0), fineW) + (wg_noise(q * 0.15) - 0.5) * 0.25);
            float mo = mz * smoothstep(0.55, 0.85, n.y) * rockA * (1.0 - smoothstep(snow - 400.0, snow, h));
            col = mix(col, vec3(0.44, 0.60, 0.28) * (0.85 + 0.3 * mid), mo * 0.55);
        }
        hb  = mix(hb, mtexL, screeA);
        hb  = mix(hb, rockL * 1.4, rockA);

        // Geröllfelder: zufällig verteilt, bevorzugt an kahlen und mäßig steilen
        // Hängen; am Rand ragen zuerst die großen Steine heraus (Höhenmischung)
        if (tq > 0.5)
        {
            vec3  gt2   = wg_screeTex(q, 0.0425);
            gt2 = wg_macroTint(gt2, mac, macA * 0.6);
            float gl    = dot(gt2, vec3(0.299, 0.587, 0.114));
            float where = max(bareA, smoothstep(0.10, 0.32, slope)) * (1.0 - rockA * 0.6);
            float field = wg_fbm(q * 0.0045 + vec2(21.0, 13.0)) * 0.7 + wg_fbmD(q * 0.03 + vec2(4.0, 17.0), fineW) * 0.3;
            float m     = field + where * 0.45 - 0.62;
            float sA    = smoothstep(0.0, 0.22, m + (gl - 0.5) * 0.45) * midW;
            // feiner Kies als Übergang rund um die Geröllfelder
            float gR = smoothstep(-0.16, 0.0, m) * (1.0 - sA) * midW;
            vec3  gk = wg_macroTint(grav, mac, macA * 0.6);
            col = mix(col, gk, gR * 0.75);
            hb  = mix(hb, gravL, gR * 0.75);
            col = mix(col, gt2 * (0.92 + 0.16 * big), sA);
            hb  = mix(hb, gl * 1.3, sA);
            bumpK = max(bumpK, 1.0 + 1.8 * max(sA, gR * 0.8));
        }
        // Fels an steilen Hängen, ausgefranste Grenze
        float rockN = slope + wob2 * 0.12 + (mid - 0.5) * 0.10 + bare * 0.10;
        rock  = smoothstep(0.26, 0.40, rockN + (rockL - 0.5) * 0.12);
        // heller Grasrand oben an Felskanten (wie gemalt)
        float rim = smoothstep(0.16, 0.26, rockN) * (1.0 - rock);
        col = mix(col, col * 1.10 + vec3(0.02, 0.03, 0.0), rim * 0.35);
        col = mix(col, rockC, rock);
        hb  = mix(hb, rockL * 1.4, rock);
        bumpK = max(bumpK, 1.0 + 1.5 * max(max(rock, rockA), max(screeA, slabA)));
        }
        // Fels stellenweise feucht: dunkler und glänzend
        wet = smoothstep(0.35, 0.9, mac.b) * max(rock, rockA) * (1.0 - smoothstep(snow - 200.0, snow, h));
        col *= 1.0 - 0.22 * wet;
        // Schnee, rutscht an Steilwänden ab, Rand ausgefranst
        float s = smoothstep(snow - 80.0, snow + 80.0, h + wob2 * 150.0) * (1.0 - smoothstep(0.50, 0.70, slope + wob2 * 0.1));
        // Schnee ist nicht nur weiß: sanfte Verwehungen, kühles Blau in den Mulden,
        // leicht körnig, ganz selten ein Glitzern – alles dezent
        float sd   = wg_fbmD(q * 0.045 + vec2(5.0, 1.0), fineW) * 0.55 + wg_fbmN(q * 0.16 + vec2(2.0, 9.0), fineN) * 0.35
                   + wg_noise(q * 1.7) * 0.10;
        vec3  snowC = mix(vec3(0.80, 0.85, 0.93), vec3(0.93, 0.95, 0.97), smoothstep(0.30, 0.70, sd));   // weiß, Mulden zart blau
        if (tq > 0.5)
        {   // gemalte Schneekachel (zwei gedrehte Lagen), auf die Grundfarbe geeicht
            vec3 st = mix(texture2DBias(s_snowTex, q * 0.09, 2.2).rgb,
                          texture2DBias(s_snowTex, vec2(q.x * 0.8 - q.y * 0.6, q.x * 0.6 + q.y * 0.8) * 0.061 + vec2(0.3, 0.7), 2.2).rgb,
                          smoothstep(0.35, 0.65, wg_noise(q * 0.01)));
            // Textur nur als zarte Struktur (keine blauen „Leopardenflecken“)
            snowC *= mix(vec3_splat(1.0), st / vec3(0.857, 0.912, 0.991), 0.28 * midW) * 0.97;
        }
        snowC *= 0.98 + 0.03 * wg_noise(q * 2.5) * nearW;                      // feines Korn
        col = mix(col, snowC, s);   // nicht überstrahlt
        hb  = mix(hb, sd * 1.1, s); // Verwehungen als Relief
        snowA = s;   // nicht überstrahlt → Schatten bleiben sichtbar
    }
    // Ufer: nasser, dunklerer Sand knapp über dem Wasser, darunter Seegrund
    float edgeN = (wg_fbmN(q * 0.35 + vec2(2.0, 7.0), fineN) - 0.5) * 0.05;
    float wetS  = smoothstep(0.38, 0.47, wetA + edgeN) * (1.0 - smoothstep(0.47, 0.53, wetA + edgeN));
    col = mix(col, seabedC * vec3(0.78, 0.76, 0.72), wetS * 0.8 * step(0.01, wetA));
    float wW    = smoothstep(0.47, 0.53, wetA + edgeN);
    col = mix(col, seabedC, wW);
    bool  water = wW > 0.5;

    // kleine Buckel und Mulden (feiner als das Bodennetz), im Wald mehr
    hb += (wg_fbmN(q * 0.42 + vec2(3.0, 7.0), fineN) - 0.5) * (0.7 + 0.8 * v_flow.x) * (1.0 - snowA);
    // Trockenland: Steilwände der Tafelberge und Schluchten in Canyon-Schichten
    {
        float desC = smoothstep(0.08, 0.20, v_color0.r - v_color0.b) * smoothstep(-0.03, 0.03, v_color0.r - v_color0.g);
        float sl0  = mix(0.16, 0.05, smoothstep(250.0, 600.0, dist));   // fern: Wände sind grob → früher Schichten
        float cw   = desC * smoothstep(sl0, sl0 + 0.2, slope + (mid - 0.5) * 0.1);
        if (cw > 0.01 && tq > 0.5)
        {
            float vv = v_worldPos.y / 60.0 + wg_noise(q * 0.004) * 0.15;
            vec3  ca = texture2DBias(s_canyonWall, vec2(v_worldPos.z / 80.0, vv), 1.0).rgb;
            vec3  cb = texture2DBias(s_canyonWall, vec2(v_worldPos.x / 80.0, vv), 1.0).rgb;
            float wx = abs(n.x), wz = abs(n.z);
            vec3  cc = (ca * wx + cb * wz) / (wx + wz + 1e-3);
            col = mix(col, cc * 1.02, cw);
            hb  = mix(hb, dot(cc, vec3(0.333)) * 1.3, cw);
            bumpK = max(bumpK, 1.0 + cw);
        }
    }
    // ── Aus einem Guss: alle Böden auf eine gemeinsame Palette (Töne aus dem Vorbild) ──
    // Jede Textur behält ihre Hell/Dunkel-Struktur, aber Grün, Erde und Fels teilen sich
    // wenige abgestimmte Farbtöne → nichts wirkt wie aus einem anderen Bild eingesetzt
    {
        float L     = dot(col, vec3(0.299, 0.587, 0.114));
        float green = clamp((col.g - max(col.r, col.b)) * 5.0, 0.0, 1.0);
        float earth = clamp((col.r - col.b) * 3.5, 0.0, 1.0) * (1.0 - green);
        float grey  = clamp(1.0 - green - earth, 0.0, 1.0);
        vec3  grassT = vec3(0.36, 0.50, 0.22) / 0.426;   // olivgrün, leicht bläulich im Schatten (Nachbearbeitung)
        vec3  earthT = vec3(0.57, 0.43, 0.25) / 0.447;   // Ocker-Erde, trockenes Gras
        vec3  greyT  = vec3(0.53, 0.52, 0.48) / 0.519;   // warmes Grau (Fels, Kies)
        vec3  target = (grassT * green + earthT * earth + greyT * grey) * min(L, 0.62);
        col = mix(col, target, 0.6 * (1.0 - snowA));
    }
    vec3 nGeo = n;   // Form ohne Relief: bestimmt Licht/Schatten-Grenze (sonst dunkle Körner)
    // Relief aus den Texturen (nah stark, fern aus → kein Flimmern)
    if (tq > 0.5) n = wg_bump(n, v_worldPos, hb, (0.28 * nearW + 0.10 * midW) * bumpK * (1.0 - snowA * 0.35) * min(tq * 0.5, 1.0));

    // Licht: weich (umhüllend), dazu Himmelslicht von oben und Schatten
    vec3  L     = normalize(-u_lightDir.xyz);
    float ndl   = dot(nGeo, L);
    float ndlB  = dot(n, L) - ndl;   // Relief: nur sanfte Helligkeit, nie harte Stufen
    // Comic-Look wie BotW: zwei Licht-Töne mit weichem Übergang + sanfter Verlauf
    // Schatten auf dem Boden etwas weicher/heller (keine harten Linien), auf Schnee noch mehr
    float sh    = mix(1.0, wg_shadow(v_worldPos), 0.8 - 0.35 * snowA);
    float toon  = smoothstep(0.02, 0.28, ndl + (wob2 * 0.12));
    float soft  = smoothstep(-0.35, 0.75, ndl);
    // Seegrund: nur weiches Licht (harte Stufen würden durchs Wasser als Linien wirken)
    float lf    = clamp((water ? soft : mix(toon, soft, 0.35)) + ndlB * 0.6, 0.0, 1.0) * sh;
    // Hügel plastisch: auch auf der Sonnenseite je nach Neigung heller/dunkler
    // (sonst ist jeder Hang, der irgendwie zur Sonne zeigt, gleich hell → flach)
    lf *= 0.66 + 0.46 * smoothstep(0.05, 0.95, ndl);
    // Kronenschatten im Wald (wie im Vorbild: Boden unter Bäumen tief schattig mit
    // Sonnenflecken). Nah werfen die Bäume echte Schatten, dort nur ergänzend.
    {
        float canopy = smoothstep(0.25, 0.75, v_flow.x) * (1.0 - snowA);
        float dap    = smoothstep(0.55, 0.75, wg_noise(q * 0.21 + vec2(5.0, 1.0)) * 0.7 + wg_noise(q * 0.07 - vec2(3.0, 8.0)) * 0.5);
        float nearSh = smoothstep(25.0, 70.0, dist);
        lf *= 1.0 - canopy * (1.0 - dap) * mix(0.35, 0.62, nearSh);
    }
    lf = max(lf, snowA * 0.5);   // Schnee im Schatten bleibt hell (zartes Blau, nie grau)
    vec3  lit   = wg_shade(col, lf, n.y, u_lightColor);
    // Glanz nach Rauheit: nasser Fels und Schnee glänzen, Erde/Gras bleiben stumpf
    {
        vec3  V     = normalize(u_camPos.xyz - v_worldPos);
        float rough = 1.0 - max(wet * 0.85, 0.0);
        float sp    = pow(max(dot(reflect(-L, n), V), 0.0), mix(70.0, 6.0, rough));
        lit += u_lightColor.rgb * sp * (1.0 - rough) * 0.45 * sh;
    }

    // leicht verwaschen wie gemalt
    lit = wg_wash(lit, 0.7);
    lit = wg_aerial(lit, dist, u_fogColor.rgb);

    // Dunst: früh und sanft, am Horizont dicht; hohe Gipfel ragen heraus
    float ft    = clamp((dist - u_fogParams.x) / (u_fogParams.y - u_fogParams.x), 0.0, 1.0);
    float fog   = (1.0 - exp(-3.0 * ft)) / (1.0 - exp(-3.0)) * u_fogParams.z;
    float above = max(v_worldPos.y - max(u_camPos.y, 0.0), 0.0);
    float lift  = smoothstep(500.0, 9000.0, above);
    float farFt = clamp((dist - u_fogParams.x) / (u_fogParams.y * 2.2 - u_fogParams.x), 0.0, 1.0);
    float fogHigh = (1.0 - exp(-3.0 * farFt)) / (1.0 - exp(-3.0)) * 0.82;
    fog = mix(fog, fogHigh, lift);
    lit = mix(lit, u_fogColor.rgb, fog);

    gl_FragColor = vec4(clamp(lit, 0.0, 1.0), 1.0);
}
