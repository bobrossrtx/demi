#pragma once
#include "opcode_handler.hpp"

// Extended-register Divide: DIVEX reg1, reg2 (0x64)
// reg1 = reg1 / reg2 (unsigned, 64-bit); remainder lands in R2 (RDX),
// matching the x86 DIV convention used by handle_div.
// 3-byte encoding: opcode + reg1 + reg2. Divide-by-zero raises exception 0x00.
void handle_divex(CPU& cpu, const std::vector<uint8_t>& program, bool& running);
