#pragma once
#include "opcode_handler.hpp"

// Extended-register Multiply: MULEX reg1, reg2 (0x63)
// reg1 = reg1 * reg2 with 64-bit precision; upper half discarded.
// 3-byte encoding: opcode + reg1 + reg2. Sets ZF/SF/CF/OF like MUL.
void handle_mulex(CPU& cpu, const std::vector<uint8_t>& program, bool& running);
