#pragma once
#include "opcode_handler.hpp"

// Extended-register Compare: CMPEX reg1, reg2 (0x65)
// Computes reg1 - reg2, updates ZF/SF/CF/OF, discards the result.
// 3-byte encoding: opcode + reg1 + reg2.
void handle_cmpex(CPU& cpu, const std::vector<uint8_t>& program, bool& running);
