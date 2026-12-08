cmake_minimum_required(VERSION 3.20)
project(WorldBaker VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)

# ── curl ─────────────────────────────────────────────────────────
FetchContent_Declare(curl
    GIT_REPOSITORY https://github.com/curl/curl.git
    GIT_TAG        curl-8_11_0
    GIT_SHALLOW    TRUE
)
set(BUILD_CURL_EXE     OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS  OFF CACHE BOOL "" FORCE)
set(HTTP_ONLY          ON  CACHE BOOL "" FORCE)
set(CURL_DISABLE_TESTS ON  CACHE BOOL "" FORCE)
set(CURL_USE_OPENSSL   OFF CACHE BOOL "" FORCE)

# ── zstd ─────────────────────────────────────────────────────────
FetchContent_Declare(zstd
    GIT_REPOSITORY https://github.com/facebook/zstd.git
    GIT_TAG        v1.5.6
    GIT_SHALLOW    TRUE
    SOURCE_SUBDIR  build/cmake
)
set(ZSTD_BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_TESTS    OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_SHARED   OFF CACHE BOOL "" FORCE)

FetchContent_MakeAvailable(curl zstd)

add_executable(WorldBaker
    src/main.cpp
)

target_include_directories(WorldBaker PRIVATE src)

target_link_libraries(WorldBaker PRIVATE
    libcurl
    libzstd_static
)

# Plattform-spezifisch
if(WIN32)
    target_link_libraries(WorldBaker PRIVATE ws2_32)
elseif(APPLE)
    target_link_libraries(WorldBaker PRIVATE "-framework Security")
endif()
