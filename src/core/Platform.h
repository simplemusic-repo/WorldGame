#pragma once

// ─────────────────────────────────────────────────────────────
//  Platform.h  –  compile-time platform detection & helpers
// ─────────────────────────────────────────────────────────────

#if defined(_WIN32) || defined(_WIN64)
    #define WG_WINDOWS 1
#elif defined(__APPLE__)
    #include <TargetConditionals.h>
    #if TARGET_OS_MAC
        #define WG_MACOS 1
    #endif
#elif defined(__linux__)
    #define WG_LINUX 1
#else
    #error "Unsupported platform"
#endif

// Convenience
#if WG_WINDOWS
    #define WG_PLATFORM_NAME "Windows"
#elif WG_MACOS
    #define WG_PLATFORM_NAME "macOS"
#elif WG_LINUX
    #define WG_PLATFORM_NAME "Linux"
#endif
