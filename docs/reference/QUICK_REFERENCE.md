# DemiEngine Instruction Set Quick Reference

## Overview

**Currently dispatchable**: 222 opcodes of 256 defined
(measured at runtime; `--version` prints the same number; see
[OPCODE_STATUS.md](OPCODE_STATUS.md) for the categorized table)

- Core opcodes: arithmetic, memory, control flow, stack, bitwise, I/O
- 16 64-bit opcodes (ADD64 through MOD64, all dispatch)
- 10 extended register opcodes (MOVEX through POPEX)
- 26 SSE opcodes (128-bit packed float operations)
- 23 FPU opcodes (floating-point arithmetic and control)
- 8 custom SIMD vector opcodes
- 3 CPU mode control opcodes (MODE32, MODE64, MODECMP)
- SETcc family, CMOV family, BT/BTS/BTR/BTC, CMPXCHG, XADD, string ops
  (MOVSB/W/D, STOS*, LODS*), MOVSX/MOVZX, XCHG, BSWAP

**Not dispatchable**: 34 opcodes — raising "Invalid opcode" when executed in
the VM:

- 20 AVX packed opcodes (VADDPS through VSQRTPD class, 0xC0-0xDD excluding
  INT/IRET/custom SIMD) - no handler behind the dispatch slot
- 11 MMX opcodes (MOVQ, PADDB..PCMPEQD, EMMS)
- ENTER (0x2E), REP (0x2F), MODEFLAG (0x73)

None are reachable from the Demi language, and native compilation (`-o`)
emits real x86 for the corresponding mnemonics.

**For comprehensive opcode status, see [OPCODE_STATUS.md](OPCODE_STATUS.md)**

## Basic Syntax

- Instructions are written in hexadecimal
- Comments start with `#`
- Registers: R0-R7 in legacy encodings (R0=EAX, R1=ECX, R2=EDX, R3=EBX,
  R4=RSP, R5=RBP, R6=ESI, R7=EDI), extended registers through dedicated opcodes
- LOAD_IMM uses a 6-byte format: opcode + register + immediate_value (32-bit little-endian)

## Implemented Instruction Categories

### Basic Operations

```hex
00                    # NOP - No operation
FF                    # HALT - Stop execution
01 <reg> <imm32>      # LOAD_IMM - Load immediate value (32-bit LE)
04 <dst> <src>        # MOV - Copy register
```

### Arithmetic

```hex
02 <dst> <src>        # ADD - Add registers
03 <dst> <src>        # SUB - Subtract registers
10 <dst> <src>        # MUL - Multiply registers
11 <dst> <src>        # DIV - Divide registers
29 <dst> <src>        # MOD - Modulo
12 <reg>              # INC - Increment register
13 <reg>              # DEC - Decrement register
```

### Memory Operations

```hex
06 <dst> <addr32/64>  # LOAD - Load 1 byte from memory (zero-extend)
07 <src> <addr32/64>  # STORE - Store low byte of register to memory
20 <reg> <addr>       # LEA - Load Effective Address
21 <reg> <addr>       # SWAP - Swap register with memory (6-byte form: opcode+reg+imm32)
41 <dst> <addr_reg>   # LOADR - Load indirect (1 byte) via address register
43 <addr_reg> <src>   # STORER - Store indirect (low byte) via address register
DF (prefix)           # WIDE - next LOAD/STORE/SWAP accesses a 4-byte LE dword
```

**STORER operand order**: address register FIRST, source register second —
`STORER ESI, EAX` stores EAX's low byte at `[ESI]`. Writing it AT&T-style
(`STORER EAX, ESI`) silently stores the wrong register at a wild address;
large values fault (native) or hit the bounds checker (VM).

### Control Flow

```hex
05 <addr>             # JMP - Unconditional jump
0A <reg1> <reg2>      # CMP - Compare registers
0B <addr>             # JZ - Jump if zero
0C <addr>             # JNZ - Jump if not zero
26 <addr>             # JL - Jump if less
25 <addr>             # JG - Jump if greater
28 <addr>             # JLE - Jump if less or equal
27 <addr>             # JGE - Jump if greater or equal
0D <addr>             # JS - Jump if sign
0E <addr>             # JNS - Jump if not sign
0F <addr>             # JC - Jump if carry
22 <addr>             # JNC - Jump if no carry
23 <addr>             # JO - Jump if overflow
24 <addr>             # JNO - Jump if no overflow
```

### Stack Operations

```hex
08 <reg>              # PUSH - Push register to stack
09 <reg>              # POP - Pop from stack
1A <addr>             # CALL - Call subroutine
1B                    # RET - Return from subroutine
1C <reg>              # PUSH_ARG - Push function argument
1D <reg>              # POP_ARG - Pop function argument
1E <reg>              # PUSH_FLAG - Push flags onto stack
1F <reg>              # POP_FLAG - Pop flags from stack
```

### Bitwise Operations

```hex
14 <dst> <src>        # AND - Bitwise AND
15 <dst> <src>        # OR - Bitwise OR
16 <dst> <src>        # XOR - Bitwise XOR
17 <reg>              # NOT - Bitwise NOT
18 <reg> <amount>     # SHL - Shift left (immediate amount)
19 <reg> <amount>     # SHR - Shift right (immediate amount)
```

### I/O Operations

All I/O instructions encode as `opcode, register, port` (3 bytes):

```hex
30 <reg> <port>       # IN - Read from port
31 <reg> <port>       # OUT - Write to port
32 <reg> <port>       # INB - Read byte from port
33 <reg> <port>       # OUTB - Write byte to port
34 <reg> <port>       # INW - Read word from port
35 <reg> <port>       # OUTW - Write word to port
36 <reg> <port>       # INL - Read long from port
37 <reg> <port>       # OUTL - Write long to port
38 <reg> <port>       # INSTR - Read string from port
39 <reg> <port>       # OUTSTR - Write string to port
```

### Data Definition

```hex
40 <byte>             # DB - Define byte in program
```

**Assembler data directives** (all accept labels as values where noted):

| Directive | Size | Label values | GNU alias |
|-----------|------|--------------|-----------|
| `DB` / `.byte` | 1 byte | no (byte range 0-255) | `.byte` |
| `.dw` | 2 bytes | yes (forward refs resolved) | `.word` |
| `.dd` | 4 bytes | yes (pointer relocations) | `.long` |
| `.dq` | 8 bytes | yes (pointer relocations) | `.quad` |
| `.string` / `.asciz` | len+1 | text only | — |

**Constants**: `NAME EQU value`, `NAME .equ value` (identifier first), or the
GNU form `.equ NAME, value`. Forward use is allowed — references resolve at
link time. Pointer tables use sized directives with label values
(`ptr: .dd table`); plain `DB label` is a byte-range error by design.

## Common Patterns

All addresses and immediates are 32-bit little-endian, so encodings below are
shown in full.

### Hello World

```hex
01 00 0A 00 00 00     # LOAD_IMM R0, 0x0A (string address, after 10 instruction bytes)
39 00 01              # OUTSTR R0, port 1
FF                    # HALT

# String data at 0x0A
48 65 6C 6C 6F 00     # "Hello\0"
```

### Simple Loop

```hex
01 00 0A 00 00 00     # LOAD_IMM R0, 10 (counter)
01 01 00 00 00 00     # LOAD_IMM R1, 0 (comparison value)
# Loop start (0x0C):
13 00                 # DEC R0
0A 00 01              # CMP R0, R1
0C 0C 00 00 00        # JNZ 0x0C (loop back)
FF                    # HALT
```

### Function Call

```hex
01 00 05 00 00 00     # LOAD_IMM R0, 5
1A 20 00 00 00        # CALL 0x20 (function address)
FF                    # HALT

# Function at 0x20 (pad with NOPs up to 0x20):
12 00                 # INC R0 (increment parameter)
1B                    # RET
```

## Device Ports

- **Port 1**: Console (text I/O)
- **Port 2**: Counter device
- **Port 3**: Serial port
- **Port 4**: File device (disk-backed)
- **Ports 5 and 6**: RAM disk (data and control)
- **Port 8**: Timer device

## Register Usage Conventions

- **R0-R3**: General purpose, function parameters/return values
- **R4-R6**: General purpose, local variables
- **R7**: Often used as temporary or frame pointer
- **PC**: Program counter (automatic)
- **SP**: Stack pointer (automatic)
- **FP**: Frame pointer (manual management)

## Memory Layout

```
High Memory ┌─────────┐
            │  Stack  │ ← SP
            ├─────────┤
            │  Free   │
            ├─────────┤
            │  Heap   │
            ├─────────┤
            │  Data   │
            ├─────────┤
Low Memory  │  Code   │ ← PC starts here
            └─────────┘
```

## Common Gotchas

1. **Immediates are 32-bit**: LOAD_IMM encodes `01 <reg> <imm32 LE>` (6 bytes total)
2. **Stack direction**: Stack grows downward (SP decreases on push)
3. **String termination**: Strings must be null-terminated for OUTSTR
4. **Register encoding**: Legacy instructions use single-byte registers 0x00-0x07
5. **Address sizes**: Jump and memory addresses are 32-bit (4 bytes), not 8-bit
6. **I/O operand order**: All I/O opcodes encode as `opcode, register, port`

## Testing Quick Reference

### Run Tests

```bash
./bin/demi-engine-debug -ut                         # Built-in unit tests
./bin/demi-engine-debug -at                         # All assembly tests
```

Counts change as tests are added; the runner prints the current totals.

### Test Specific Files

```bash
./bin/demi-engine-debug -at tests/arithmetic.test.asm   # Test single file
./bin/demi-engine-debug -at tests/stack.test.asm        # Another example
```

### In-Assembly Test Format

```assembly
.test "addition test" {
    .description "Add two registers"
    .author "Your Name"
    .category "Arithmetic"
    .tag "add"

    LOAD_IMM R0, 5
    LOAD_IMM R1, 10
    ADD R0, R1
    .assert_reg R0, 15
}
```

### Test Metadata Directives

- `.description` - Brief test description (recommended)
- `.author` - Test author/team (optional)
- `.category` - Test category/group (optional)
- `.tag` - Comma-separated tags (optional)
- `.maxsteps` - Maximum execution steps (default: 10,000)
- `.maxcalldepth` - Maximum call stack depth (default: 64 for tests, 256 for production)
- `.timeout` - Maximum execution time in milliseconds (default: no timeout)
- `.skip` - Skip this test (no value needed)
- `.skip N[, fill]` - Data directive (inside test body): reserve N bytes,
  each set to `fill` (default 0). The argument form is a data directive;
  only the bare form skips the test.

### Benchmark Directives

- `.benchmark` - Mark this test as a benchmark (measures performance)
- `.warmup` - Number of warmup iterations before measurement
- `.iterations` - Number of benchmark iterations (default: 1)
- `.measure` - What to measure: "time", "cycles", or "instructions"

### Test Commands

- `.assert_reg <reg>, <value>` - Assert register equals value
- `.assert_mem <addr>, <value>` - Assert memory equals value
- `.assert_output <text>` - Assert program output

See [TEST_FLAGS.md](../testing/TEST_FLAGS.md) and the tests directory for complete documentation.

---

### Floating Point Unit (FPU)

```hex
# FPU Load/Store (Floating-Point)
A0 <format> <src>     # FLD - Load floating-point value
A1 <format> <dst>     # FST - Store ST(0) (no pop)
A2 <format> <dst>     # FSTP - Store ST(0) and pop

# FPU Load/Store (Integer)
A3 <format> <src>     # FILD - Load integer to FPU stack
A4 <format> <dst>     # FIST - Store ST(0) as integer (no pop)
A5 <format> <dst>     # FISTP - Store ST(0) as integer and pop

# FPU Arithmetic
A6 <format> <src>     # FADD - Floating-point add
A7 <format> <src>     # FSUB - Floating-point subtract
A8 <format> <src>     # FMUL - Floating-point multiply
A9 <format> <src>     # FDIV - Floating-point divide

# FPU Transcendental Functions
AA                    # FSIN - Compute sine of ST(0)
AB                    # FCOS - Compute cosine of ST(0)
AC                    # FTAN - Compute tangent of ST(0)
AD                    # FSQRT - Square root of ST(0)

# FPU Sign Operations
AE                    # FABS - Absolute value of ST(0)
AF                    # FCHS - Change sign of ST(0)

# FPU Control
B0                    # FINIT - Initialize FPU
B1                    # FCLEX - Clear FPU exceptions
B2 <addr>             # FSTCW - Store FPU control word
B3 <addr>             # FLDCW - Load FPU control word
B4 <addr>             # FSTSW - Store FPU status word

# FPU Comparison
B5                    # FCOMPP - Compare ST(0) and ST(1), pop twice
B6                    # FUCOMPP - Unordered compare ST(0) and ST(1), pop twice
```

### SIMD Vector Operations

```hex
D4 <dst> <src>        # VADD - Vector addition (element-wise)
D5 <dst> <src>        # VMUL - Vector multiplication (element-wise)
D6 <dst> <src>        # VDOT - Vector dot product
D7 <dst> <src>        # VMAX - Vector maximum (element-wise)
D8 <dst> <src>        # VBROADCAST - Broadcast scalar to vector
D9 <dst> <src>        # VCMPGT - Vector compare greater than
DA <dst> <src>        # PACKB - Pack bytes with saturation
DB <dst> <src>        # UNPACKB - Unpack bytes
```

## Defined But Not Dispatchable

The following instruction categories are **defined** and (for most) have
registered handlers, but the VM dispatcher does not reach them — executing
their bytecode raises "Invalid opcode". See
[OPCODE_STATUS.md](OPCODE_STATUS.md) for the full list and rationale.

### AVX Operations ⚠️

```
VADDPS, VSUBPS, VMULPS, VDIVPS, VSQRTPS, VMAXPS, VMINPS,
VANDPS, VORPS, VXORPS,
VADDPD, VSUBPD, VMULPD, VDIVPD, VSQRTPD, VMAXPD, VMINPD,
VANDPD, VORPD, VXORPD (+ MOVQ and friends)
```

**Status**: Handlers registered; not on the active dispatch path
**Use Case**: 256-bit vector operations (AVX)

### MMX Operations ⚠️

```
MMX_ADD, MMX_SUB, MMX_MUL, MMX_AND, MMX_OR, MMX_XOR (0xE0-0xE5),
PSUBD, PCMPEQB, PCMPEQW, PCMPEQD, EMMS (0xE6-0xEA, no handlers)
```

**Status**: None dispatch
**Use Case**: Multimedia/integer SIMD operations

### Extended Register Operations - 5 opcodes ⚠️

```
MULEX, DIVEX, CMPEX, PUSHEX, POPEX
```

**Status**: All 10 dispatch (MOVEX through POPEX)

### AVX packed + MMX ⚠️

The AVX packed family (VADDPS through VSQRTPD class) and the MMX family
(MOVQ, PADDB..PCMPEQD, EMMS) have dispatch slots but no handler behind
them - they raise "Invalid opcode" in VM mode. Native compilation (`-o`)
emits real x86 for the corresponding mnemonics. The assembler rejects
most of these mnemonics outright; the only way to reach them is raw
`.byte` emission.

---

## See Also

- [README.md](../README.md) - Main project documentation
- [roadmap.md](../../roadmap.md) - Future development plans
- [TROUBLESHOOTING.md](../usage/TROUBLESHOOTING.md) - Common issues and solutions
