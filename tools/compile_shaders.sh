#!/usr/bin/env bash
# ─────────────────────────────────────────────────────────────
#  Übersetzt alle Shader vorab und legt sie als Header unter
#  shaders/compiled/ ab. Dadurch muss der Build auf GitHub den
#  großen Shader-Übersetzer (shaderc) nicht jedes Mal mitbauen.
#
#  Aufruf:  tools/compile_shaders.sh <pfad/zu/shaderc> <bgfx-src>
#  (shaderc entsteht bei einem Build mit -DWG_COMPILE_SHADERS=ON)
#
#  Metal (macOS) und SPIR-V (Linux/Vulkan) lassen sich auf jedem
#  System übersetzen. DirectX (Windows) nur unter Windows → dort
#  baut CMake die Shader selbst.
# ─────────────────────────────────────────────────────────────
set -euo pipefail
SHADERC="$1"
BGFX_SRC="$2"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SRC="$ROOT/shaders/cel"
OUT="$ROOT/shaders/compiled"

compile() {   # name typ profil plattform ordner endung
    local name=$1 type=$2 profile=$3 platform=$4 dir=$5 ext=$6
    mkdir -p "$OUT/$dir"
    "$SHADERC" -f "$SRC/$name.sc" -o "$OUT/$dir/$name.sc.bin.h" \
        --bin2c "${name}_${ext}" --type "$type" --platform "$platform" -p "$profile" \
        --varyingdef "$SRC/varying.def.sc" -i "$BGFX_SRC/src" -i "$SRC" -O 3
    echo "  $dir/$name.sc.bin.h"
}

for s in vs_terrain vs_char vs_grass vs_ui vs_water vs_rock vs_cloud vs_skin vs_sky vs_tree vs_plant vs_post vs_block vs_figure; do
    compile $s vertex metal osx metal mtl
    compile $s vertex spirv linux spirv spv
done
for s in fs_terrain fs_char fs_grass fs_ui fs_water fs_cloud fs_map fs_skin fs_rock fs_text fs_sky fs_shadow_rock fs_shadow_skin fs_tree fs_shadow_tree fs_plant fs_post fs_down fs_blur fs_block fs_bwater fs_shadow_block fs_figure fs_shadow_figure; do
    compile $s fragment metal osx metal mtl
    compile $s fragment spirv linux spirv spv
done
echo "fertig."
