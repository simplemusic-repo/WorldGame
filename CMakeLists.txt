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
elseif(APPLE)
    message(STATUS "Platform: macOS → bgfx will use Metal")
    add_compile_definitions(WG_PLATFORM_MACOS)
    enable_language(OBJCXX)
elseif(UNIX)
    message(STATUS "Platform: Linux → bgfx will use Vulkan")
    add_compile_definitions(WG_PLATFORM_LINUX)
endif()

# ─────────────────────────────────────────────
#  Third-party dependencies (Git Submodules)
# ─────────────────────────────────────────────

# bgfx (includes bx and bimg)
set(BGFX_BUILD_TOOLS        ON  CACHE BOOL "" FORCE)
set(BGFX_BUILD_EXAMPLES     OFF CACHE BOOL "" FORCE)
set(BGFX_INSTALL            OFF CACHE BOOL "" FORCE)
set(BGFX_CUSTOM_TARGETS     OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/bgfx.cmake)

# SDL2
set(SDL_SHARED  OFF CACHE BOOL "" FORCE)
set(SDL_STATIC  ON  CACHE BOOL "" FORCE)
set(SDL_TEST    OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/SDL)

# GLM (header-only)
add_subdirectory(third_party/glm)

# stb (header-only – single header, no CMake needed)
add_library(stb INTERFACE)
target_include_directories(stb INTERFACE third_party/stb)

# libcurl
set(BUILD_CURL_EXE     OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS  OFF CACHE BOOL "" FORCE)
set(HTTP_ONLY          ON  CACHE BOOL "" FORCE)
set(CURL_DISABLE_TESTS ON  CACHE BOOL "" FORCE)
add_subdirectory(third_party/curl)

# ─────────────────────────────────────────────
#  WorldGame sources
# ─────────────────────────────────────────────
file(GLOB_RECURSE WG_SOURCES
    "src/*.cpp"
    "src/*.mm"   # Objective-C++ for macOS Metal helpers
)

add_executable(WorldGame ${WG_SOURCES})

target_include_directories(WorldGame PRIVATE
    src
    third_party/bgfx.cmake/bgfx/include
    third_party/bgfx.cmake/bx/include
    third_party/bgfx.cmake/bimg/include
)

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
