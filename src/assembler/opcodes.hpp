#pragma once
#include <cstdint>

#include "../isa/opcodes.hpp"

namespace Assembler {

// The opcode enum's canonical home is demi::isa (see ../isa/opcodes.hpp).
// This using-declaration keeps assembler call sites working under the
// historical name while the enum itself is defined exactly once.
using demi::isa::Opcode;

} // namespace Assembler
