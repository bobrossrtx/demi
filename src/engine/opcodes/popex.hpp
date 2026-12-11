#pragma once
#include "opcode_handler.hpp"

// Extended-register Pop: POPEX reg (0x69)
// Pops a 4-byte dword off the VM stack into an extended register
// (zero-extended to 64 bits), matching POP semantics.
// 2-byte encoding: opcode + reg.
void handle_popex(CPU& cpu, const std::vector<uint8_t>& program, bool& running);
