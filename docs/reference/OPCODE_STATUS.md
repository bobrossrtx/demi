# Demi Opcode Implementation Status

**Last Updated:** December 19, 2026
**Total Opcodes Defined:** 256 (every byte value 0x00-0xFF is assigned; 0xDE = LEA_RODATA, 0xDF = WIDE)
**Total Opcodes Dispatchable:** 222 - measured two ways with identical results: static analysis of the dispatch table in `opcode_dispatcher_inlined.cpp`, and a live census executing every byte value via `--hex` under the sandbox. Anything that raises "Invalid opcode" does not dispatch.
**Re-measure:** `python3 scripts/opcode_census.py` prints the count and the ready-to-paste constant.
**Not Dispatchable:** 34 (see "Non-Dispatching Opcodes" below)
**Test Coverage:** 459 unit tests passing; 588 assembly tests (17 skip without `--sandbox`). Run the runners for live counts.

## Dispatch Summary

| Family | Range | Dispatchable | Notes |
|---|---|---|---|
| Basic operations, jumps, stack | 0x00-0x2F | all except ENTER (0x2E), REP (0x2F) | core ISA, fully covered by unit + asm tests |
| Memory/IO + data | 0x30-0x44 | all except MODEFLAG (0x73) | |
| 64-bit ops (ADD64..MOD64) | 0x50-0x5F | all | |
| Extended register ops | 0x60-0x6F | all | MOVEX..POPEX |
| Mode control | 0x70-0x7F | all except MODEFLAG (0x73) | |
| SSE packed single/double | 0x80-0x99 | all | dispatch to handlers; XMM operands are VM register indices |
| String ops | 0x9A-0x9F | all | MOVSB..STOSD |
| FPU | 0xA0-0xB6 | all | FLD..FUCOMPP |
| String + bit ops | 0xB7-0xBF | all | LODSB..LODSD, BT family, CMPXCHG, XADD |
| AVX packed (VADDPS-class) | 0xC0-0xDD (excl. INT/IRET/VADD-class) | 0 of 20 | dead dispatch slots - no handler behind them |
| Custom SIMD vector ops | 0xD4-0xDB | all | VADD, VMUL, VDOT, VMAX, VBROADCAST, VCMPGT, PACKB, UNPACKB |
| Native-image support | 0xDE-0xDF | all | LEA_RODATA (VM: zeroes reg + skip; native: rodata blob), WIDE prefix; all four assembler-encoded since 2026-12-19 |
| MMX | 0xE0-0xEA | 0 of 11 | dead dispatch slots |
| SETcc + x86 fill-ins | 0xEB-0xFE | all | SETZ..SETLE, XCHG, BSWAP, MOVSX, MOVZX, CMOVA/BE |
| HALT | 0xFF | yes | |

The 34 non-dispatching values: ENTER (0x2E), REP (0x2F), MODEFLAG (0x73), the
AVX packed family (0xC0-0xCC, 0xCE, 0xD0-0xD3, 0xDC, 0xDD), and MMX
(0xE0-0xEA). Their dispatch slots route to the generic handler, but no
switch case or consolidated-dispatcher case exists behind them, so they end
as "Invalid opcode". None of them is reachable from the Demi language (the
frontend emits only the 32-bit integer family, strings, and arrays), and
native compilation (`-o`) emits real x86 for the corresponding mnemonics.

## Architecture Note

There is exactly one active dispatcher: the inlined computed-goto dispatcher
in `opcode_dispatcher_inlined.cpp` (`CPU::execute` and `CPU::step` both route
through it; the predictive, threaded, and unified dispatchers were removed in
December 2026). Slots assigned `&&op_handler` fall through to the per-opcode
switch and then to the consolidated dispatcher in
`opcodes_consolidated.cpp`; a slot whose opcode appears in neither raises
"Invalid opcode". The former OpcodeRegistry was deleted with the dispatchers
that consumed it.

## Implemented Opcodes by Category

### Basic Operations (34/34) - 100% Complete ✅

| Opcode | Hex | Name | Description |
|--------|-----|------|-------------|
| NOP | 0x00 | No Operation | Does nothing, advances PC |
| LOAD_IMM | 0x01 | Load Immediate | Load 32-bit immediate into register |
| ADD | 0x02 | Add | Add two registers |
| SUB | 0x03 | Subtract | Subtract two registers |
| MOV | 0x04 | Move | Copy register value |
| JMP | 0x05 | Jump | Unconditional jump |
| LOAD | 0x06 | Load from Memory | Load byte from memory address |
| STORE | 0x07 | Store to Memory | Store byte to memory address |
| PUSH | 0x08 | Push to Stack | Push register onto stack |
| POP | 0x09 | Pop from Stack | Pop from stack to register |
| CMP | 0x0A | Compare | Compare two registers, set flags |
| JZ | 0x0B | Jump if Zero | Conditional jump (ZF=1) |
| JNZ | 0x0C | Jump if Not Zero | Conditional jump (ZF=0) |
| JS | 0x0D | Jump if Sign | Conditional jump (SF=1) |
| JNS | 0x0E | Jump if Not Sign | Conditional jump (SF=0) |
| JC | 0x0F | Jump if Carry | Conditional jump (CF=1) |
| MUL | 0x10 | Multiply | Multiply two registers |
| DIV | 0x11 | Divide | Divide two registers |
| INC | 0x12 | Increment | Increment register by 1 |
| DEC | 0x13 | Decrement | Decrement register by 1 |
| AND | 0x14 | Bitwise AND | Logical AND of two registers |
| OR | 0x15 | Bitwise OR | Logical OR of two registers |
| XOR | 0x16 | Bitwise XOR | Logical XOR of two registers |
| NOT | 0x17 | Bitwise NOT | Logical NOT of register |
| SHL | 0x18 | Shift Left | Shift register left by N bits |
| SHR | 0x19 | Shift Right | Shift register right by N bits |
| CALL | 0x1A | Call Subroutine | Call function, push return address |
| RET | 0x1B | Return | Return from subroutine |
| PUSH_ARG | 0x1C | Push Argument | Push argument onto stack |
| POP_ARG | 0x1D | Pop Argument | Pop argument from stack |
| PUSH_FLAG | 0x1E | Push Flags | Push flags register onto stack |
| POP_FLAG | 0x1F | Pop Flags | Pop flags from stack |

Stack notes (updated 2026-12-19): VM PUSH/POP move 32-bit values through
the VM stack in VM memory (RSP in register 4, SP -=/+= 4). The native
x64 translator matches this — pushed values live in VM memory and are
readable through VM stack addresses (the pre-fix translation used the
native machine stack, which the VM RSP never observed, so reads through
VM addresses returned zeros). Native CALL/RET keep return addresses on
the native stack, so the VM SP is authoritative within a function; the
VM moves its own stack across calls, native does not. The 32-bit native
target (x86-elf32) keeps native-stack push/pop pairs.
| LEA | 0x20 | Load Effective Address | Load address into register |
| SWAP | 0x21 | Swap | Swap register with memory |
| JNC | 0x22 | Jump if Not Carry | Conditional jump (CF=0) |
| JO | 0x23 | Jump if Overflow | Conditional jump (OF=1) |
| JNO | 0x24 | Jump if Not Overflow | Conditional jump (OF=0) |
| JG | 0x25 | Jump if Greater | Signed greater than (SF=OF, ZF=0) |
| JL | 0x26 | Jump if Less | Signed less than (SF≠OF) |
| JGE | 0x27 | Jump if Greater/Equal | Signed >= (SF=OF) |
| JLE | 0x28 | Jump if Less/Equal | Signed <= (SF≠OF or ZF=1) |
| MOD | 0x29 | Modulo | Remainder of division |

### Memory & I/O Operations (10/10) - 100% Complete ✅

| Opcode | Hex | Name | Description |
|--------|-----|------|-------------|
| IN | 0x30 | Input | Read from I/O port to register |
| OUT | 0x31 | Output | Write from register to I/O port |
| INB | 0x32 | Input Byte | Read byte from I/O port |
| OUTB | 0x33 | Output Byte | Write byte to I/O port |
| INW | 0x34 | Input Word | Read word from I/O port |
| OUTW | 0x35 | Output Word | Write word to I/O port |
| INL | 0x36 | Input Long | Read 32-bit from I/O port |
| OUTL | 0x37 | Output Long | Write 32-bit to I/O port |
| INSTR | 0x38 | Input String | Read string from I/O port |
| OUTSTR | 0x39 | Output String | Write string to I/O port |

Semantics (corrected 2026-12-19): the IN* handlers write results through
`set_register_mode_aware` (the live register file). The pre-fix handlers
stored into the legacy 32-bit shadow (`get_registers()`), which nothing
reads back during execution, so port values silently vanished; OUTW/OUTL
had the mirrored defect reading their source registers. INW/INL split
the value into bytes across reg..reg+N-1 (native translators match).
Unattached ports (no device registered): reads yield 0, writes are
ignored. Native codegen: console ports 0x00/0x01 map to stdin/stdout
syscalls; all other ports follow the VM's unattached-port behavior
(reads 0, writes ignored) — the pre-fix translation emitted `int3` and
crashed the process. Attached VM devices (counter 0x02, timer 0x08,
file 0x04, ramdisk 0x05/06, gfx 0x10) have no native counterpart.

### Data Definition & Special (3/3) - 100% Complete ✅

| Opcode | Hex | Name | Description |
|--------|-----|------|-------------|
| DB | 0x40 | Define Byte | Inline data bytes |
| LOADR | 0x41 | Load Register Indirect | Load via register address |
| STORER | 0x43 | Store Register Indirect | Store via register address |

### 64-bit Operations (16/16) - 100% Complete ✅

All sixteen 64-bit opcodes dispatch and are covered by `tests/64bit/`
and the inlined dispatcher (`opcode_dispatcher_inlined.cpp` casts 0x50-0x5F
to dedicated handlers).

| Opcode | Hex | Name | Status | Description |
|--------|-----|------|--------|-------------|
| ADD64 | 0x50 | 64-bit Add | ✅ | Add two 64-bit registers |
| SUB64 | 0x51 | 64-bit Subtract | ✅ | Subtract two 64-bit registers |
| MOV64 | 0x52 | 64-bit Move | ✅ | Copy 64-bit register value |
| LOAD_IMM64 | 0x53 | Load 64-bit Immediate | ✅ | Load 64-bit immediate |
| MUL64 | 0x54 | 64-bit Multiply | ✅ | Multiply two 64-bit registers |
| DIV64 | 0x55 | 64-bit Divide | ✅ | Divide two 64-bit registers |
| AND64 | 0x56 | 64-bit AND | ✅ | Logical AND of 64-bit registers |
| OR64 | 0x57 | 64-bit OR | ✅ | Logical OR of 64-bit registers |
| XOR64 | 0x58 | 64-bit XOR | ✅ | Logical XOR of 64-bit registers |
| NOT64 | 0x59 | 64-bit NOT | ✅ | Logical NOT of 64-bit register |
| SHL64 | 0x5A | 64-bit Shift Left | ✅ | Shift 64-bit left by N bits |
| SHR64 | 0x5B | 64-bit Shift Right | ✅ | Shift 64-bit right by N bits |
| CMP64 | 0x5C | 64-bit Compare | ✅ | Compare two 64-bit registers |
| INC64 | 0x5D | 64-bit Increment | ✅ | Increment 64-bit register |
| DEC64 | 0x5E | 64-bit Decrement | ✅ | Decrement 64-bit register |
| MOD64 | 0x5F | 64-bit Modulo | ✅ | Remainder of 64-bit division |

Note: OR64/XOR64/NOT64/SHL64/SHR64 use a 4-byte encoding (`opcode dst src1 src2`),
unlike the 3-byte form of the arithmetic 64-bit ops — see `src/engine/opcodes/or64.cpp`.

### Extended Register Operations (5/10) - 50% Complete ⚠️

| Opcode | Hex | Name | Status | Description |
|--------|-----|------|--------|-------------|
| MOVEX | 0x60 | Move Extended | ✅ | Move between R8-R15 registers |
| ADDEX | 0x61 | Add Extended | ✅ | Add with R8-R15 registers |
| SUBEX | 0x62 | Subtract Extended | ✅ | Subtract with R8-R15 registers |
| MULEX | 0x63 | Multiply Extended | ✅ | Multiply with R8-R15 registers |
| DIVEX | 0x64 | Divide Extended | ✅ | Divide with R8-R15 registers (remainder in RDX) |
| CMPEX | 0x65 | Compare Extended | ✅ | Compare R8-R15 registers (flags only) |
| LOADEX | 0x66 | Load Extended | ✅ | Load to R8-R15 from memory |
| STOREX | 0x67 | Store Extended | ✅ | Store R8-R15 to memory |
| PUSHEX | 0x68 | Push Extended | ✅ | Push R8-R15 to stack |
| POPEX | 0x69 | Pop Extended | ✅ | Pop from stack to R8-R15 |

### CPU Mode Control (3/4) - 75% Complete ⚠️

| Opcode | Hex | Name | Status | Description |
|--------|-----|------|--------|-------------|
| MODE32 | 0x70 | Switch to 32-bit | ✅ | Enable 32-bit mode |
| MODE64 | 0x71 | Switch to 64-bit | ✅ | Enable 64-bit mode |
| MODECMP | 0x72 | Mode Compare | ✅ | Compare current CPU mode |
| MODEFLAG | 0x73 | Mode Flag | ❌ No handler behind the dispatch slot | Set mode flag in RFLAGS |

### SSE Operations (26/26) - 100% Complete ✅

**Packed Single-Precision (128-bit)**

| Opcode | Hex | Name | Description |
|--------|-----|------|-------------|
| MOVAPS | 0x80 | Move Aligned PS | Move 128-bit aligned packed single |
| MOVUPS | 0x81 | Move Unaligned PS | Move 128-bit unaligned packed single |
| ADDPS | 0x82 | Add Packed Single | Add four 32-bit floats |
| SUBPS | 0x83 | Subtract Packed Single | Subtract four 32-bit floats |
| MULPS | 0x84 | Multiply Packed Single | Multiply four 32-bit floats |
| DIVPS | 0x85 | Divide Packed Single | Divide four 32-bit floats |
| SQRTPS | 0x86 | Square Root PS | Square root of four floats |
| MAXPS | 0x87 | Maximum PS | Maximum of four floats |
| MINPS | 0x88 | Minimum PS | Minimum of four floats |
| ANDPS | 0x89 | Bitwise AND PS | Logical AND of packed singles |
| ORPS | 0x8A | Bitwise OR PS | Logical OR of packed singles |
| XORPS | 0x8B | Bitwise XOR PS | Logical XOR of packed singles |
| CMPPS | 0x8C | Compare PS | Compare packed singles, set mask |

**Packed Double-Precision (128-bit)**

| Opcode | Hex | Name | Description |
|--------|-----|------|-------------|
| MOVAPD | 0x8D | Move Aligned PD | Move 128-bit aligned packed double |
| MOVUPD | 0x8E | Move Unaligned PD | Move 128-bit unaligned packed double |
| ADDPD | 0x8F | Add Packed Double | Add two 64-bit doubles |
| SUBPD | 0x90 | Subtract Packed Double | Subtract two 64-bit doubles |
| MULPD | 0x91 | Multiply Packed Double | Multiply two 64-bit doubles |
| DIVPD | 0x92 | Divide Packed Double | Divide two 64-bit doubles |
| SQRTPD | 0x93 | Square Root PD | Square root of two doubles |
| MAXPD | 0x94 | Maximum PD | Maximum of two doubles |
| MINPD | 0x95 | Minimum PD | Minimum of two doubles |
| ANDPD | 0x96 | Bitwise AND PD | Logical AND of packed doubles |
| ORPD | 0x97 | Bitwise OR PD | Logical OR of packed doubles |
| XORPD | 0x98 | Bitwise XOR PD | Logical XOR of packed doubles |
| CMPPD | 0x99 | Compare PD | Compare packed doubles, set mask |

### FPU Operations (23/23) - 100% Complete ✅

**Data Transfer**

| Opcode | Hex | Name | Description |
|--------|-----|------|-------------|
| FLD | 0xA0 | Load Float | Push float onto FPU stack |
| FST | 0xA1 | Store Float | Store ST(0) to memory |
| FSTP | 0xA2 | Store Float & Pop | Store ST(0) and pop stack |
| FILD | 0xA3 | Load Integer as Float | Convert integer to float, push |
| FIST | 0xA4 | Store Float as Integer | Convert float to integer, store |
| FISTP | 0xA5 | Store as Integer & Pop | Convert, store, and pop |

**Arithmetic**

| Opcode | Hex | Name | Description |
|--------|-----|------|-------------|
| FADD | 0xA6 | Float Add | ST(0) = ST(0) + operand |
| FSUB | 0xA7 | Float Subtract | ST(0) = ST(0) - operand |
| FMUL | 0xA8 | Float Multiply | ST(0) = ST(0) * operand |
| FDIV | 0xA9 | Float Divide | ST(0) = ST(0) / operand |

**Transcendental**

| Opcode | Hex | Name | Description |
|--------|-----|------|-------------|
| FSIN | 0xAA | Float Sine | ST(0) = sin(ST(0)) |
| FCOS | 0xAB | Float Cosine | ST(0) = cos(ST(0)) |
| FTAN | 0xAC | Float Tangent | ST(0) = tan(ST(0)) |
| FSQRT | 0xAD | Float Square Root | ST(0) = sqrt(ST(0)) |

**Manipulation**

| Opcode | Hex | Name | Description |
|--------|-----|------|-------------|
| FABS | 0xAE | Float Absolute Value | ST(0) = abs(ST(0)) |
| FCHS | 0xAF | Float Change Sign | ST(0) = -ST(0) |

**Control**

| Opcode | Hex | Name | Description |
|--------|-----|------|-------------|
| FINIT | 0xB0 | Initialize FPU | Reset FPU to default state |
| FCLEX | 0xB1 | Clear Exceptions | Clear FPU exception flags |
| FSTCW | 0xB2 | Store Control Word | Store FPU control word |
| FLDCW | 0xB3 | Load Control Word | Load FPU control word |
| FSTSW | 0xB4 | Store Status Word | Store FPU status word |
| FCOMPP | 0xB5 | Compare & Pop Twice | Compare ST(0) vs ST(1), pop both |
| FUCOMPP | 0xB6 | Unordered Compare & Pop | Unordered compare, pop both |

### SIMD Vector Operations (8/8) - 100% Complete ✅

| Opcode | Hex | Name | Description |
|--------|-----|------|-------------|
| VADD | 0xD4 | Vector Add | R0-R3 + R4-R7 → R0-R3 |
| VMUL | 0xD5 | Vector Multiply | R0-R3 * R4-R7 → R0-R3 |
| VDOT | 0xD6 | Vector Dot Product | R0-R3 • R4-R7 → R0 |
| VMAX | 0xD7 | Vector Maximum | max(R0-R3) → R0 |
| VBROADCAST | 0xD8 | Vector Broadcast | R0 → R4-R7 (replicate) |
| VCMPGT | 0xD9 | Vector Compare GT | R0-R3 > R4-R7 → R0-R3 (mask) |
| PACKB | 0xDA | Pack Bytes | Pack R0-R3 into R4 as 32-bit |
| UNPACKB | 0xDB | Unpack Bytes | Unpack R4 into R0-R3 |

### System/Interrupt (2/2) - 100% Complete ✅

| Opcode | Hex | Name | Description |
|--------|-----|------|-------------|
| INT | 0xCD | Software Interrupt | Trigger syscall/interrupt |
| HALT | 0xFF | Halt Execution | Stop CPU execution |

---

## Non-Dispatching Opcodes (34)

These byte values have dispatch slots, but no handler exists behind them:
executing one raises "Invalid opcode". They are not reachable from the Demi
language frontend (which emits only the 32-bit integer family, strings, and
arrays), and native compilation (`-o`) emits real x86 instructions for the
corresponding mnemonics, so `-o` programs are unaffected.

### AVX packed family (20) - 0xC0-0xCC, 0xCE, 0xD0-0xD3, 0xDC, 0xDD

VADDPS, VSUBPS, VMULPS, VDIVPS, VSQRTPS, VMAXPS, VMINPS, VANDPS, VORPS,
VXORPS, VADDPD, VSUBPD, VMULPD, VDIVPD, VMINPD, VANDPD, VORPD, VXORPD,
VMAXPD, VSQRTPD. No handler exists behind their slots (the former registry
entries were deleted with the registry itself). The custom vector ops in the
same range (VADD/VMUL/VDOT/VMAX/VBROADCAST/VCMPGT/PACKB/UNPACKB, 0xD4-0xDB)
do dispatch, as do INT (0xCD) and IRET (0xCF).

### MMX family (11) - 0xE0-0xEA

MOVQ, PADDB, PADDW, PADDD, PSUBB, PSUBW, PSUBD, PCMPEQB, PCMPEQW, PCMPEQD,
EMMS. No handlers exist. The assembler rejects these mnemonics, so the only
way to reach them is raw `.byte` emission.

### Stragglers (3)

ENTER (0x2E), REP (0x2F), MODEFLAG (0x73). Slots exist in the inlined
dispatcher's table, but no handler was ever written for them.

### DEBUG (0x42) - repurposed ⚠️

Opcode 0x42 is the **exception family** (THROW/TRY_PUSH/TRY_POP) used by the
Demi language's throw/try/catch; both dispatch paths delegate it to
`handle_exception_family`. The assembler's debug directives (`.print`,
`.dump`, `.memdump`, ...) still encode to 0x42 with sub-opcode bytes, so
using them in VM mode raises the family's error instead of performing the
debug action. Avoid debug directives in VM-mode programs until the assembler
emits a different opcode for them; native compilation skips them entirely.

## Opcode Roadmap

1. Wire the three stragglers (ENTER, REP, MODEFLAG) - requires writing their
   handlers, not just dispatch cases. MODEFLAG is the smallest.
2. AVX packed family - implement the 20 handlers (256-bit vector semantics)
   and add assembler operand forms. No current consumer; schedule with the
   golden-vector differential harness so the new handlers are validated
   against the native backend.
3. MMX family - same shape as AVX; lower value (legacy target).

## Implementation Guidelines

### Adding New Opcodes

1. **Define in enum** (`src/isa/opcodes.hpp` - the single ISA table)
2. **Create opcode file** (`src/engine/opcodes/<name>.hpp` or `.cpp`)
3. **Add a dispatch-table entry** in
   `src/engine/opcodes/opcode_dispatcher_inlined.cpp` (the only active
   dispatcher) and a handler: either an inline label, a case in its
   `op_handler` switch, or a case in `src/engine/opcodes/opcodes_consolidated.cpp`
   (which `op_handler` falls through to). A table slot with no handler behind
   it raises "Invalid opcode" at runtime.
4. **Write unit tests** (`src/test/`)
5. **Write assembly tests** (`tests/<category>.test.asm`)
6. **Verify with raw bytecode** that the opcode no longer raises
   "Invalid opcode", then update documentation (this file,
   `QUICK_REFERENCE.md`, and `OPCODES_DISPATCHABLE` in `src/config.hpp`)

### Testing Requirements

Every new opcode must have:
- ✅ Basic functionality test
- ✅ Edge case tests (overflow, underflow, zero, max values)
- ✅ Error condition tests (invalid operands, bounds)
- ✅ Integration tests with related opcodes

---

**Last Updated:** December 10, 2026  
**Maintainer:** Demi Development Team  
**See Also:** [QUICK_REFERENCE.md](QUICK_REFERENCE.md), [opcode_edgecases.md](opcode_edgecases.md)
