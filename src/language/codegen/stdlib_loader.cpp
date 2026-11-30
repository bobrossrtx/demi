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

void* stdlib_abi_block() {
    // [0] = stdout emitter, [1] = f32 bits formatter. The layout must stay
    // in sync with the stdlib .asm blobs, which index the block from r14.
    static void* abi_entries[2] = {
        reinterpret_cast<void*>(&stdlib_emit_stdout),
        reinterpret_cast<void*>(&stdlib_format_f32_bits),
    };
    return abi_entries;
}

} // namespace DemiLanguage
