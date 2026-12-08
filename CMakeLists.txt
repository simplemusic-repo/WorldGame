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
set(BGFX_BUILD_TOOLS          OFF CACHE BOOL "" FORCE)
set(BGFX_BUILD_EXAMPLES       OFF CACHE BOOL "" FORCE)
set(BGFX_INSTALL              OFF CACHE BOOL "" FORCE)
set(BGFX_CUSTOM_TARGETS       OFF CACHE BOOL "" FORCE)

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

FetchContent_MakeAvailable(bgfx_cmake SDL2 glm stb curl)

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

add_executable(WorldGame ${WG_SOURCES})

# bgfx/bx/bimg Include-Pfade kommen automatisch über die Targets
target_include_directories(WorldGame PRIVATE src)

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
add_custom_command(TARGET WorldGame POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_SOURCE_DIR}/shaders
        $<TARGET_FILE_DIR:WorldGame>/shaders
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_SOURCE_DIR}/assets
        $<TARGET_FILE_DIR:WorldGame>/assets
    COMMENT "Copying shaders and assets..."
)
