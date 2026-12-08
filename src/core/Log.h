#pragma once
#include <cstdio>
#include <cstdarg>

// ─────────────────────────────────────────────────────────────
//  Log.h  –  simple coloured console logger
// ─────────────────────────────────────────────────────────────

#define WG_LOG_INFO(fmt, ...)  wg::Log::info ("[INFO]  " fmt "\n", ##__VA_ARGS__)
#define WG_LOG_WARN(fmt, ...)  wg::Log::warn ("[WARN]  " fmt "\n", ##__VA_ARGS__)
#define WG_LOG_ERROR(fmt, ...) wg::Log::error("[ERROR] " fmt "\n", ##__VA_ARGS__)

#ifdef NDEBUG
    #define WG_LOG_DEBUG(fmt, ...) (void)0
#else
    #define WG_LOG_DEBUG(fmt, ...) wg::Log::debug("[DEBUG] " fmt "\n", ##__VA_ARGS__)
#endif

namespace wg {

struct Log {
    static void info (const char* fmt, ...) {
        va_list a; va_start(a, fmt);
        fprintf(stdout, "\033[0;37m"); vfprintf(stdout, fmt, a);
        fprintf(stdout, "\033[0m");   va_end(a);
    }
    static void warn (const char* fmt, ...) {
        va_list a; va_start(a, fmt);
        fprintf(stdout, "\033[0;33m"); vfprintf(stdout, fmt, a);
        fprintf(stdout, "\033[0m");   va_end(a);
    }
    static void error(const char* fmt, ...) {
        va_list a; va_start(a, fmt);
        fprintf(stderr, "\033[0;31m"); vfprintf(stderr, fmt, a);
        fprintf(stderr, "\033[0m");   va_end(a);
    }
    static void debug(const char* fmt, ...) {
        va_list a; va_start(a, fmt);
        fprintf(stdout, "\033[0;36m"); vfprintf(stdout, fmt, a);
        fprintf(stdout, "\033[0m");   va_end(a);
    }
};

} // namespace wg
