#!/usr/bin/env python3
"""
Tilesets des Spielers (assets/tilesets/*.jpg, 8 × 8 Kacheln je 114 px, Raster 126 px) in einzelne
Texturen zerlegen → assets/textures/tiles/<name>.png (256 px). Ein Thema kann jede Kachel ersetzen.

Zäune und Schienen stehen auf dunklem Grund: der wird durchsichtig (Alpha), damit sie frei stehen.
Fahrbahnmarkierungen gibt es zusätzlich um 90° gedreht (Straßen in Ost-West-Richtung).
"""
import os, sys
import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "assets", "tilesets")
OUT = os.path.join(ROOT, "assets", "textures", "tiles")
SIZE = 256
INSET = 5           # Rand der Kachel weglassen (Schattenkante, dunkler Spalt)

# (Datei, Zeile, Spalte) → Name;  Zusatz "alpha" = dunkler Grund wird durchsichtig, "rot" = auch gedreht
TILES = {
    "haeuser.jpg": {
        (0, 0): "stone_moss", (0, 1): "stone_moss2", (0, 3): "brick_cracked", (0, 4): "brick_broken",
        (0, 6): "stonebrick_light", (0, 7): "stonebrick_grey",
        (1, 2): "gear_brass", (1, 4): "gear_broken", (1, 6): "gear_rune",
        (2, 0): "copper", (2, 1): "copper_patina", (2, 2): "copper_patina2", (2, 3): "steel_frame",
        (2, 4): "steel_plate", (2, 5): "copper_pipe", (2, 7): "copper_pipe2",
        (3, 1): "crate", (3, 2): "planks_h", (3, 3): "crate_x", (3, 4): "timber_plaster",
        (3, 6): "planks_floor", (3, 7): "planks_v",
        (4, 0): "shingle_orange", (4, 1): "shingle_red", (4, 2): "shingle_blue", (4, 3): "shingle_green",
        (4, 4): "slate_mixed", (4, 6): "shingle_wood",
        (5, 0): "window_gear", (5, 2): "window_bars", (5, 4): "porthole", (5, 6): "furnace", (5, 7): "gauge",
        (6, 0): "ivy_stone", (6, 2): "ivy_stone2", (6, 4): "moss_stone", (6, 6): "moss_brick",
        (7, 0): "pipe_wall", (7, 2): "grate",
    },
    "baustoffe_wege.jpg": {
        (0, 1): "plaster", (0, 2): "plaster_broken", (0, 5): "sandstone_brick",
        (1, 3): "log_bark", (1, 4): "log_end", (1, 7): "door_planks",
        (2, 0): "roof_tile_orange", (2, 7): "thatch",
        (3, 0): "cobble", (3, 1): "flagstone", (3, 2): "gravel_path", (3, 3): "dirt_path", (3, 6): "stepping_stones",
        (5, 0): ("rail_straight", "alpha", "rot"), (5, 1): ("rail_curve", "alpha"), (5, 2): ("rail_diag", "alpha", "rot"),
        (6, 0): ("fence_picket", "alpha"), (6, 2): ("fence_lattice", "alpha"), (6, 6): ("fence_rail", "alpha"),
        (7, 4): "window_wood",
    },
    "bahnuebergaenge.jpg": {
        (0, 0): ("barrier_bar", "alpha"), (0, 7): ("barrier_post", "alpha"),
        (1, 0): ("andreaskreuz", "alpha"), (1, 1): ("andreaskreuz_light", "alpha"),
        (3, 0): "crossing_rubber", (3, 1): "crossing_steel", (3, 7): "crossing_edge",
        (6, 0): ("barrier_fence", "alpha"),
    },
    "brueckenbau.jpg": {
        (2, 1): "bridge_stone", (2, 3): "bridge_stone_light", (2, 7): "bridge_stone_dark",
        (3, 1): "bridge_arch", (4, 1): "bridge_slabs", (5, 0): "bridge_steel_plate", (5, 1): ("bridge_ibeam", "alpha"),
        (5, 5): ("bridge_truss", "alpha"), (6, 0): ("bridge_baluster", "alpha"), (6, 3): ("bridge_iron_rail", "alpha"),
        (7, 1): ("bridge_truss_x", "alpha"), (7, 4): "bridge_pier",
    },
    "strassen.jpg": {
        (0, 0): "asphalt", (0, 2): "asphalt_cracked", (2, 2): ("road_dash", "rot"), (2, 0): ("road_yellow", "rot"),
        (4, 0): "cliff", (4, 2): "cliff2", (5, 0): "cliff3", (4, 5): "cliff_moss", (5, 4): "rubble",
        (6, 0): "bike_red", (6, 1): "concrete", (6, 2): "gravel_dirt",
    },
}


def cut(img, r, c, inset=INSET):
    x0, y0 = 14 + 126 * c + inset, 14 + 126 * r + inset
    return img.crop((x0, y0, x0 + 114 - 2 * inset, y0 + 114 - 2 * inset)).resize((SIZE, SIZE), Image.LANCZOS)


def key_dark(t):
    a = np.asarray(t.convert("RGB")).astype(np.float32)
    lum = a.sum(-1)
    alpha = np.clip((lum - 120.0) / 60.0, 0, 1)          # dunkler Grund (≈ 30,33,38) → durchsichtig
    rgba = np.dstack([a, alpha * 255]).astype(np.uint8)
    return Image.fromarray(rgba, "RGBA")


def main():
    os.makedirs(OUT, exist_ok=True)
    n = 0
    for fn, tiles in TILES.items():
        img = Image.open(os.path.join(SRC, fn)).convert("RGB")
        for (r, c), spec in tiles.items():
            spec = (spec,) if isinstance(spec, str) else spec
            name, opts = spec[0], spec[1:]
            t = cut(img, r, c, 2 if "alpha" in opts else INSET)
            if "alpha" in opts:
                t = key_dark(t)
            t.save(os.path.join(OUT, name + ".png"))
            if name.startswith("door"):   # Tür ist zwei Blöcke hoch: obere und untere Hälfte
                big = t.resize((SIZE, SIZE * 2), Image.LANCZOS)
                big.crop((0, 0, SIZE, SIZE)).save(os.path.join(OUT, name + "_top.png"))
                big.crop((0, SIZE, SIZE, SIZE * 2)).save(os.path.join(OUT, name + "_bottom.png"))
                n += 2
            if "rot" in opts:
                t.rotate(90).save(os.path.join(OUT, name + "_ew.png"))
                n += 1
            n += 1
    print(f"{n} Kacheln nach {OUT}")


if __name__ == "__main__":
    main()
