# WorldGame

An open-world game built on real-world geodata (SRTM heightmaps + OpenStreetMap biomes),
rendered in a Zelda BotW / World of Warcraft-inspired cel-shading style.

## Features
- **Real-world terrain** streamed on-the-fly from SRTM/Mapbox Terrain-RGB
- **OSM biomes** – grass, water, forest, rock, snow derived from real map data
- **Cel-shading** – BotW-style 3-band toon shading, saturated WoW colours
- **Cross-platform** – Windows (DX11/12), macOS (Metal), Linux (Vulkan) via bgfx

## Quick start

### Prerequisites
| Platform | Required |
|----------|----------|
| Windows  | Visual Studio 2022, CMake 3.20+, Git |
| macOS    | Xcode 14+, CMake 3.20+, Git |
| Linux    | GCC 12+ or Clang 15+, Ninja, CMake 3.20+, Vulkan SDK, Git |

### Clone & init submodules
```bash
git clone https://github.com/simplemusic-repo/WorldGame
cd WorldGame
git submodule update --init --recursive
```

### Build

**Windows:**
```bash
cmake --preset windows-debug
cmake --build build/windows-debug
```

**macOS:**
```bash
cmake --preset macos-debug
cmake --build build/macos-debug
```

**Linux:**
```bash
cmake --preset linux-debug
cmake --build build/linux-debug
```

## Controls
| Key | Action |
|-----|--------|
| W/A/S/D | Move |
| Q / E | Down / Up |
| Right Mouse + drag | Look |
| ESC | Quit |

## Architecture

```
src/
├── core/       Platform detection, types, logging, window (SDL2)
├── renderer/   bgfx wrapper (auto-selects DX11/Metal/Vulkan)
├── camera/     Free-roam camera
├── terrain/    Tile streaming, heightmap fetcher, mesh builder
├── world/      OSM biome data (Phase 2)
└── entities/   Player, NPCs (Phase 3)

shaders/
├── cel/        Terrain cel-shading (vs + fs)
└── outline/    Inverted-hull outline pass (Phase 2)
```

## Tile cache
Terrain tiles are cached locally on first visit:
- **Windows:** `%LOCALAPPDATA%\WorldGame\cache\`
- **macOS:**   `~/Library/Caches/WorldGame/`
- **Linux:**   `~/.cache/WorldGame/`

## Roadmap
- [x] Phase 1 – CMake, window, renderer, tile streaming, heightmap fetch, cel-shader skeleton
- [ ] Phase 2 – Shader compilation pipeline, outline pass, OSM biome overlay
- [ ] Phase 3 – Player character (cel-shaded, BotW proportions)
- [ ] Phase 4 – NPCs, animals, vegetation
- [ ] Phase 5 – Physics, collision
