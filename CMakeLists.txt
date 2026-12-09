cmake_minimum_required(VERSION 3.20)
project(WorldGame VERSION 0.1.0 LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# ─────────────────────────────────────────────
#  Output directories
# ─────────────────────────────────────────────
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)

# ─────────────────────────────────────────────
#  Platform detection
# ─────────────────────────────────────────────
if(WIN32)
    message(STATUS "Platform: Windows → bgfx will use DirectX 11/12")
    add_compile_definitions(WG_PLATFORM_WINDOWS)
    # NOMINMAX: windows.h definiert sonst min/max als Makros (bricht std::min/max)
    # _USE_MATH_DEFINES: MSVC liefert M_PI nur damit
    add_compile_definitions(NOMINMAX _USE_MATH_DEFINES WIN32_LEAN_AND_MEAN)
elseif(APPLE)
    message(STATUS "Platform: macOS → bgfx will use Metal")
    add_compile_definitions(WG_PLATFORM_MACOS)
    # Beide aktivieren: OBJCXX für bgfx (.mm), OBJC für SDL2 (.m).
    # Nur OBJCXX → CMake kompiliert SDLs .m-Dateien als C++ und es kracht.
    enable_language(OBJC OBJCXX)
elseif(UNIX)
    message(STATUS "Platform: Linux → bgfx will use Vulkan")
    add_compile_definitions(WG_PLATFORM_LINUX)
endif()

# ─────────────────────────────────────────────
#  FetchContent
# ─────────────────────────────────────────────
include(FetchContent)
set(FETCHCONTENT_QUIET OFF)

# ── bgfx.cmake ───────────────────────────────
# WICHTIG: Name "bgfx_cmake", NICHT "bgfx"!
# bgfx.cmake deklariert intern selbst FetchContent-Pakete namens
# bx, bimg und bgfx (die echten Quell-Repos). Hiesse unser Paket
# ebenfalls "bgfx", gewinnt unsere Deklaration und bgfx.cmake sucht
# bgfx-Quellen (src/version.h, scripts/bgfx.idl) im falschen Ordner.
# Fest gepinnt (getestet) — bgfx ändert seine API auf master häufig.
FetchContent_Declare(bgfx_cmake
    GIT_REPOSITORY https://github.com/bkaradzic/bgfx.cmake.git
    GIT_TAG        95ae2c22a596a2e097a286d62aa732b8f00699bd
)
# Shader: standardmäßig vorübersetzt aus shaders/compiled/ (schneller Build).
# Mit -DWG_COMPILE_SHADERS=ON wird shaderc mitgebaut und alles neu übersetzt
# (nötig unter Windows und zum Erzeugen von shaders/compiled, siehe
# tools/compile_shaders.sh).
if(WIN32)
    set(_wg_compile_default ON)    # DirectX-Shader lassen sich nur unter Windows übersetzen
else()
    set(_wg_compile_default OFF)
endif()
option(WG_COMPILE_SHADERS "Shader beim Build übersetzen (baut shaderc mit)" ${_wg_compile_default})

# Werkzeuge: nur shaderc (Shader-Übersetzer) und bin2c (zum Einbetten)
set(BGFX_BUILD_TOOLS          ${WG_COMPILE_SHADERS} CACHE BOOL "" FORCE)
set(BGFX_BUILD_TOOLS_SHADER   ${WG_COMPILE_SHADERS} CACHE BOOL "" FORCE)
set(BGFX_BUILD_TOOLS_BIN2C    ${WG_COMPILE_SHADERS} CACHE BOOL "" FORCE)
set(BGFX_BUILD_TOOLS_GEOMETRY OFF CACHE BOOL "" FORCE)
set(BGFX_BUILD_TOOLS_TEXTURE  OFF CACHE BOOL "" FORCE)
set(BGFX_BUILD_EXAMPLES       OFF CACHE BOOL "" FORCE)
set(BGFX_INSTALL              OFF CACHE BOOL "" FORCE)
set(BGFX_CUSTOM_TARGETS       OFF CACHE BOOL "" FORCE)

# ── zstd (entpackt die Welt-Datei) ───────────
FetchContent_Declare(zstd
    GIT_REPOSITORY https://github.com/facebook/zstd.git
    GIT_TAG        v1.5.6
    GIT_SHALLOW    TRUE
    SOURCE_SUBDIR  build/cmake
)
set(ZSTD_BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_TESTS    OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_SHARED   OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_STATIC   ON  CACHE BOOL "" FORCE)

# ── SDL2 ─────────────────────────────────────
FetchContent_Declare(SDL2
    GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
    GIT_TAG        release-2.30.9
    GIT_SHALLOW    TRUE
)
set(SDL_SHARED  OFF CACHE BOOL "" FORCE)
set(SDL_STATIC  ON  CACHE BOOL "" FORCE)
set(SDL_TEST    OFF CACHE BOOL "" FORCE)

# ── GLM ──────────────────────────────────────
FetchContent_Declare(glm
    GIT_REPOSITORY https://github.com/g-truc/glm.git
    GIT_TAG        1.0.1
    GIT_SHALLOW    TRUE
)

# ── stb ──────────────────────────────────────
FetchContent_Declare(stb
    GIT_REPOSITORY https://github.com/nothings/stb.git
    GIT_TAG        master
    GIT_SHALLOW    TRUE
)

# ── curl ─────────────────────────────────────
FetchContent_Declare(curl
    GIT_REPOSITORY https://github.com/curl/curl.git
    GIT_TAG        curl-8_11_0
    GIT_SHALLOW    TRUE
)
set(BUILD_CURL_EXE     OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS  OFF CACHE BOOL "" FORCE)
set(BUILD_LIBCURL_DOCS OFF CACHE BOOL "" FORCE)
set(BUILD_MISC_DOCS    OFF CACHE BOOL "" FORCE)
set(ENABLE_CURL_MANUAL OFF CACHE BOOL "" FORCE)
set(HTTP_ONLY          ON  CACHE BOOL "" FORCE)  # nur HTTP/HTTPS
set(CURL_DISABLE_TESTS ON  CACHE BOOL "" FORCE)
set(CURL_DISABLE_LDAP  ON  CACHE BOOL "" FORCE)

# Keine optionalen System-Bibliotheken einbinden: macht den Build
# reproduzierbar und verhindert Arch-Konflikte (Homebrew-Libs auf dem
# Mac gibt es oft nur für eine Architektur → Universal-Link scheitert)
set(CURL_USE_LIBPSL    OFF CACHE BOOL "" FORCE)
set(CURL_USE_LIBSSH2   OFF CACHE BOOL "" FORCE)
set(CURL_USE_LIBSSH    OFF CACHE BOOL "" FORCE)
set(USE_NGHTTP2        OFF CACHE BOOL "" FORCE)
set(USE_LIBIDN2        OFF CACHE BOOL "" FORCE)
set(CURL_ZSTD          OFF CACHE BOOL "" FORCE)
set(CURL_BROTLI        OFF CACHE BOOL "" FORCE)
set(CURL_USE_GSSAPI    OFF CACHE BOOL "" FORCE)

# HTTPS über die jeweils eingebaute TLS-Bibliothek des Betriebssystems
set(CURL_ENABLE_SSL    ON  CACHE BOOL "" FORCE)
if(WIN32)
    set(CURL_USE_SCHANNEL  ON  CACHE BOOL "" FORCE)
    set(CURL_USE_OPENSSL   OFF CACHE BOOL "" FORCE)
elseif(APPLE)
    set(CURL_USE_SECTRANSP ON  CACHE BOOL "" FORCE)
    set(CURL_USE_OPENSSL   OFF CACHE BOOL "" FORCE)
    set(USE_APPLE_IDN      OFF CACHE BOOL "" FORCE)
else()
    set(CURL_USE_OPENSSL   ON  CACHE BOOL "" FORCE)
endif()

FetchContent_MakeAvailable(bgfx_cmake SDL2 glm stb curl zstd)

# ─────────────────────────────────────────────
#  Shader: beim Build übersetzen und als Header einbetten
#  (pro Plattform nur das nötige Profil → schneller Build)
# ─────────────────────────────────────────────
if(APPLE)
    set(WG_SHADER_PROFILE metal)
    set(WG_SHADER_DIR metal)
elseif(WIN32)
    set(WG_SHADER_PROFILE s_5_0)
    set(WG_SHADER_DIR dxbc)
else()
    set(WG_SHADER_PROFILE spirv)
    set(WG_SHADER_DIR spirv)
endif()
set(WG_SHADER_SRC ${CMAKE_SOURCE_DIR}/shaders/cel)

if(WG_COMPILE_SHADERS)
    FetchContent_GetProperties(bgfx SOURCE_DIR WG_BGFX_SRC)
    set(BGFX_SHADER_INCLUDE_PATH ${WG_BGFX_SRC}/src)
    include(${bgfx_cmake_SOURCE_DIR}/cmake/bgfxToolUtils.cmake)
    set(WG_SHADER_OUT ${CMAKE_BINARY_DIR}/shaders_gen)
    bgfx_compile_shaders(TYPE VERTEX
        SHADERS ${WG_SHADER_SRC}/vs_terrain.sc ${WG_SHADER_SRC}/vs_char.sc ${WG_SHADER_SRC}/vs_grass.sc ${WG_SHADER_SRC}/vs_ui.sc ${WG_SHADER_SRC}/vs_water.sc ${WG_SHADER_SRC}/vs_rock.sc ${WG_SHADER_SRC}/vs_cloud.sc ${WG_SHADER_SRC}/vs_skin.sc ${WG_SHADER_SRC}/vs_sky.sc ${WG_SHADER_SRC}/vs_tree.sc ${WG_SHADER_SRC}/vs_plant.sc ${WG_SHADER_SRC}/vs_post.sc ${WG_SHADER_SRC}/vs_block.sc ${WG_SHADER_SRC}/vs_figure.sc
        VARYING_DEF ${WG_SHADER_SRC}/varying.def.sc
        INCLUDE_DIRS ${WG_SHADER_SRC}
        OUTPUT_DIR ${WG_SHADER_OUT}
        PROFILES ${WG_SHADER_PROFILE}
        OUT_FILES_VAR WG_VS_FILES
        AS_HEADERS)
    bgfx_compile_shaders(TYPE FRAGMENT
        SHADERS ${WG_SHADER_SRC}/fs_terrain.sc ${WG_SHADER_SRC}/fs_char.sc ${WG_SHADER_SRC}/fs_grass.sc ${WG_SHADER_SRC}/fs_ui.sc ${WG_SHADER_SRC}/fs_water.sc ${WG_SHADER_SRC}/fs_cloud.sc ${WG_SHADER_SRC}/fs_map.sc ${WG_SHADER_SRC}/fs_skin.sc ${WG_SHADER_SRC}/fs_rock.sc ${WG_SHADER_SRC}/fs_text.sc ${WG_SHADER_SRC}/fs_sky.sc ${WG_SHADER_SRC}/fs_shadow_rock.sc ${WG_SHADER_SRC}/fs_shadow_skin.sc ${WG_SHADER_SRC}/fs_tree.sc ${WG_SHADER_SRC}/fs_shadow_tree.sc ${WG_SHADER_SRC}/fs_plant.sc ${WG_SHADER_SRC}/fs_post.sc ${WG_SHADER_SRC}/fs_down.sc ${WG_SHADER_SRC}/fs_blur.sc ${WG_SHADER_SRC}/fs_block.sc ${WG_SHADER_SRC}/fs_bwater.sc ${WG_SHADER_SRC}/fs_shadow_block.sc ${WG_SHADER_SRC}/fs_figure.sc ${WG_SHADER_SRC}/fs_shadow_figure.sc
        VARYING_DEF ${WG_SHADER_SRC}/varying.def.sc
        INCLUDE_DIRS ${WG_SHADER_SRC}
        OUTPUT_DIR ${WG_SHADER_OUT}
        PROFILES ${WG_SHADER_PROFILE}
        OUT_FILES_VAR WG_FS_FILES
        AS_HEADERS)
    set(WG_SHADER_INCLUDE ${WG_SHADER_OUT}/${WG_SHADER_DIR})
else()
    set(WG_SHADER_INCLUDE ${CMAKE_SOURCE_DIR}/shaders/compiled/${WG_SHADER_DIR})
    message(STATUS "Shader: vorübersetzt aus ${WG_SHADER_INCLUDE}")
endif()

# stb ist header-only
add_library(stb INTERFACE)
target_include_directories(stb INTERFACE ${stb_SOURCE_DIR})

# ─────────────────────────────────────────────
#  WorldGame sources
# ─────────────────────────────────────────────
file(GLOB_RECURSE WG_SOURCES
    "src/*.cpp"
    "src/*.mm"
)

add_executable(WorldGame ${WG_SOURCES} ${WG_VS_FILES} ${WG_FS_FILES})

# macOS: richtige App (WorldGame.app) – startet per Doppelklick ohne Terminal
if(APPLE)
    set_target_properties(WorldGame PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_INFO_PLIST ${CMAKE_SOURCE_DIR}/cmake/Info.plist.in
        MACOSX_BUNDLE_BUNDLE_NAME "WorldGame"
        MACOSX_BUNDLE_GUI_IDENTIFIER "com.simplemusic.worldgame"
        MACOSX_BUNDLE_BUNDLE_VERSION "0.1"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "0.1")
endif()
# Windows: Fensteranwendung ohne Konsolenfenster
if(WIN32)
    set_target_properties(WorldGame PROPERTIES WIN32_EXECUTABLE TRUE)
endif()

# bgfx/bx/bimg Include-Pfade kommen automatisch über die Targets
target_include_directories(WorldGame PRIVATE src ${WG_SHADER_INCLUDE})

# Eigenes main() statt SDL2main (sonst fehlt unter Windows der Einstiegspunkt)
target_compile_definitions(WorldGame PRIVATE SDL_MAIN_HANDLED)
if(MSVC)
    target_compile_definitions(WorldGame PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

target_link_libraries(WorldGame PRIVATE
    bgfx
    bx
    bimg
    SDL2-static
    glm::glm
    stb
    libcurl
    libzstd_static
)

# ─────────────────────────────────────────────
#  Platform-specific linker flags
# ─────────────────────────────────────────────
if(WIN32)
    target_link_libraries(WorldGame PRIVATE d3d11 d3d12 dxgi dxguid)
elseif(APPLE)
    target_link_libraries(WorldGame PRIVATE
        "-framework Metal"
        "-framework MetalKit"
        "-framework Cocoa"
        "-framework IOKit"
        "-framework CoreVideo"
        "-framework QuartzCore"
    )
elseif(UNIX)
    target_link_libraries(WorldGame PRIVATE
        vulkan
        pthread
        dl
        X11
        Xrandr
        Xi
    )
endif()

# ─────────────────────────────────────────────
#  Copy shaders/assets to build dir
# ─────────────────────────────────────────────
if(APPLE)
    # Shader sind eingebaut; Assets kommen in WorldGame.app/Contents/Resources
    add_custom_command(TARGET WorldGame POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${CMAKE_SOURCE_DIR}/assets
            $<TARGET_FILE_DIR:WorldGame>/../Resources/assets
        COMMENT "Copying assets into the app bundle..."
    )
else()
    add_custom_command(TARGET WorldGame POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${CMAKE_SOURCE_DIR}/assets
            $<TARGET_FILE_DIR:WorldGame>/assets
        COMMENT "Copying assets..."
    )
endif()
