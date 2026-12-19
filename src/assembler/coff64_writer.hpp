#pragma once

#include "ir.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace Assembler {

// Relocatable COFF x64 (AMD64) object writer. Pairs with the X86_64 backend
// mode the same way ELF64ObjectWriter does — same IRProgram input, same
// section payloads, same error reporting. Relocatable objects only: the PE
// image is produced by handing the .obj to the platform linker.
class COFF64ObjectWriter {
public:
    std::vector<uint8_t> write_object(
        const IRProgram& program,
        std::vector<std::string>& errors,
        const std::vector<uint8_t>* text_bytes = nullptr,
        const std::vector<IRRelocation>* text_relocations = nullptr);
};

} // namespace Assembler
