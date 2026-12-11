#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace DemiLanguage {

// Stdout emitter installed in the library's ABI block: [r14] points here in
// VM mode, so DASM stdlib output flows through std::cout (and VM console
// capture). Native builds pass r14 = NULL instead and the library writes
// directly to fd 1.
void stdlib_emit_stdout(const void* data, uint64_t len);

// ABI block holding the emitter pointer, suitable for cpu.set_abi_block().
// The static storage keeps the pointer valid for the process lifetime.
void* stdlib_abi_block();

} // namespace DemiLanguage
