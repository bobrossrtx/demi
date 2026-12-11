#pragma once
#include <vector>
#include <cstdint>

// Forward declaration
class CPU;

// High-performance dispatcher with inlined handlers for common operations

// Check if computed goto support is available at compile time.
// IMPORTANT: Disabled when AddressSanitizer is active (computed goto and
// ASan are incompatible). This is the same detection block the old
// threaded dispatcher used; it must stay in this header because
// cpu.cpp includes it before X11 headers (Xlib.h defines __has_feature(x)
// to 0, which would otherwise disable the computed-goto dispatcher).
// Note: GCC 14+ defines __has_feature (Clang compatibility), so the ASan
// probe must never be gated on the macro's existence — check __clang__
// and __SANITIZE_ADDRESS__ first.
#ifndef USE_THREADED_CODE
#if defined(__SANITIZE_ADDRESS__)
    #define USE_THREADED_CODE 0  // AddressSanitizer detected (GCC) - use fallback
#elif defined(__clang__)
    #if defined(__has_feature) && __has_feature(address_sanitizer)
        #define USE_THREADED_CODE 0  // AddressSanitizer detected (Clang) - use fallback
    #else
        #define USE_THREADED_CODE 1  // Clang with computed goto support
    #endif
#elif defined(__GNUC__) && (__GNUC__ > 2 || (__GNUC__ == 2 && __GNUC_MINOR__ >= 95))
    #define USE_THREADED_CODE 1  // GCC with computed goto support
#else
    #define USE_THREADED_CODE 0  // Fallback to switch-case for other compilers
#endif
#endif

// High-performance inlined dispatcher (uses computed goto if available)
void dispatch_opcode_inlined(CPU& cpu, const std::vector<uint8_t>& program, bool& running);

// Fallback inlined dispatcher (uses switch-case with inlined operations)
void dispatch_opcode_inlined_fallback(CPU& cpu, const std::vector<uint8_t>& program, bool& running);

// Main dispatcher function that selects the best inlined implementation
inline void dispatch_opcode_inlined_optimized(CPU& cpu, const std::vector<uint8_t>& program, bool& running) {
#if USE_THREADED_CODE
    dispatch_opcode_inlined(cpu, program, running);
#else
    dispatch_opcode_inlined_fallback(cpu, program, running);
#endif
}