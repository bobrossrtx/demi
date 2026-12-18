#include "stdlib_loader.hpp"
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <iostream>

namespace DemiLanguage {

void stdlib_emit_stdout(const void* data, uint64_t len) {
    std::cout.write(static_cast<const char*>(data), static_cast<std::streamsize>(len));
    std::cout.flush();
}

// Formats an IEEE-754 binary32 bit pattern as decimal text (%g of the
// widened double) into buf; returns the byte count written (without the
// terminator). Slot 1 of the stdlib ABI block — stdlib blobs call it
// through [r14+8] to reuse the engine's libc formatting.
int64_t stdlib_format_f32_bits(uint32_t bits, char* buf, uint64_t capacity) {
    if (!buf || capacity == 0) return 0;
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    const int written = std::snprintf(buf, static_cast<size_t>(capacity), "%g",
        static_cast<double>(value));
    return written < 0 ? 0 : static_cast<int64_t>(written);
}

#if defined(_WIN32) && defined(__x86_64__)
// MS x64 host, SysV stdlib blob: the blob invokes the ABI-block entries with
// SysV argument placement (rdi/rsi/rdx), but the engine functions are MS
// x64. The entries are therefore naked SysV-entry thunks that shuffle
// registers and call MS-convention wrappers. Naked = no prologue, so the
// tail-call stack contract of stdlib_emit (common.asm: POP RBP + JMP R10)
// survives: the thunk's RET returns to the blob's caller, and sub/add 0x28
// keeps rsp 16-byte aligned at the call (32-byte MS shadow space + 8).
extern "C" void demi_emit_stdout_ms(const void* data, uint64_t len) {
    stdlib_emit_stdout(data, len);
}

extern "C" int64_t demi_format_f32_ms(uint32_t bits, char* buf, uint64_t capacity) {
    return stdlib_format_f32_bits(bits, buf, capacity);
}

__attribute__((naked)) static void stdlib_emit_entry_sysv() {
    __asm__ volatile(
        "mov %rdi, %rcx\n\t"
        "mov %rsi, %rdx\n\t"
        "sub $40, %rsp\n\t"
        "call demi_emit_stdout_ms\n\t"
        "add $40, %rsp\n\t"
        "ret\n\t");
}

__attribute__((naked)) static void stdlib_format_f32_entry_sysv() {
    __asm__ volatile(
        "mov %rdx, %r8\n\t"
        "mov %rsi, %rdx\n\t"
        "mov %rdi, %rcx\n\t"
        "sub $40, %rsp\n\t"
        "call demi_format_f32_ms\n\t"
        "add $40, %rsp\n\t"
        "ret\n\t");
}
#endif

void* stdlib_abi_block() {
    // [0] = stdout emitter, [1] = f32 bits formatter. The layout must stay
    // in sync with the stdlib .asm blobs, which index the block from r14.
#if defined(_WIN32) && defined(__x86_64__)
    static void* abi_entries[2] = {
        reinterpret_cast<void*>(&stdlib_emit_entry_sysv),
        reinterpret_cast<void*>(&stdlib_format_f32_entry_sysv),
    };
#else
    static void* abi_entries[2] = {
        reinterpret_cast<void*>(&stdlib_emit_stdout),
        reinterpret_cast<void*>(&stdlib_format_f32_bits),
    };
#endif
    return abi_entries;
}

} // namespace DemiLanguage
