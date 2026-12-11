#pragma once
#include "opcode_handler.hpp"

// Extended-register Push: PUSHEX reg (0x68)
// Pushes the 64-bit value of an extended register (R8-R15 class) onto the
// VM stack as a 4-byte dword (lower 32 bits), matching PUSH semantics.
// 2-byte encoding: opcode + reg.
void handle_pushex(CPU& cpu, const std::vector<uint8_t>& program, bool& running);
