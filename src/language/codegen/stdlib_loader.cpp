#include "stdlib_loader.hpp"
#include <iostream>

namespace DemiLanguage {

void stdlib_emit_stdout(const void* data, uint64_t len) {
    std::cout.write(static_cast<const char*>(data), static_cast<std::streamsize>(len));
    std::cout.flush();
}

void* stdlib_abi_block() {
    static void* abi_out = reinterpret_cast<void*>(&stdlib_emit_stdout);
    return &abi_out;
}

} // namespace DemiLanguage
