# DemiEngine Feature Overview

Overview of features implemented in DemiEngine.

## Table of Contents

1. [Core Instruction Set](#core-instruction-set)
2. [Floating Point Unit (FPU)](#floating-point-unit-fpu)
3. [SIMD Vector Operations](#simd-vector-operations)
4. [Testing Framework](#testing-framework)
5. [I/O Subsystem](#io-subsystem)
6. [Assembly Language](#assembly-language)
7. [Debugging Tools](#debugging-tools)

---

## Core Instruction Set

### Basic Operations

DemiEngine implements a core set of CPU instructions modeled after x86 architecture:

#### Arithmetic

- **Integer Operations**: ADD, SUB, MUL, DIV, INC, DEC
- **64-bit Support**: ADD64, SUB64, MOV64, LOAD_IMM64
- **Comparison**: CMP (sets flags for conditional jumps)

#### Memory Operations

- **Load/Store**: LOAD, STORE (byte access at a direct address)
- **Register-Indirect**: LOADR, STORER (address taken from a register)
- **Immediate Loading**: LOAD_IMM (32-bit immediates), LOAD_IMM64 (64-bit)
- **Address Operations**: LEA (Load Effective Address), SWAP

#### Control Flow

- **Unconditional**: JMP, CALL, RET
- **Conditional Jumps**:
  - JZ/JNZ (zero flag)
  - JS/JNS (sign flag)
  - JC/JNC (carry flag)
  - JO/JNO (overflow flag)
  - JG/JGE/JL/JLE (signed comparisons)

#### Stack Operations

- **Basic**: PUSH, POP
- **Function Support**: PUSH_ARG, POP_ARG, CALL, RET
- **Flags**: PUSH_FLAG, POP_FLAG (save/restore flags)

#### Bitwise Operations

- **Logical**: AND, OR, XOR, NOT
- **Shift**: SHL, SHR (with immediate amounts)

#### I/O Operations

- **Port Access**: IN, OUT (various sizes: byte, word, long)
- **String I/O**: INSTR, OUTSTR (null-terminated strings)

**Documentation**: See [QUICK_REFERENCE.md](../reference/QUICK_REFERENCE.md) for complete opcode listing

---

## Floating Point Unit (FPU)

### Overview

DemiEngine includes a complete x87-style FPU with 23 instructions supporting both 32-bit float and 64-bit double precision arithmetic.

**Current Status**: ✅ 23 FPU opcodes implemented (0xA0-0xB6)  
**Roadmap**: Additional FPU instructions and features planned before moving to SSE/AVX/MMX

### Architecture

- **Stack-Based**: 8-level register stack (ST(0) through ST(7))
- **Data Types**: 32-bit float, 64-bit double
- **Precision**: Full IEEE 754 floating-point support
- **Control**: Full status and control word management

### Instruction Categories

#### Arithmetic (4 opcodes)

```assembly
FADD    ; ST(0) = ST(0) + operand
FSUB    ; ST(0) = ST(0) - operand
FMUL    ; ST(0) = ST(0) * operand
FDIV    ; ST(0) = ST(0) / operand
```

#### Transcendental Functions (4 opcodes)

```assembly
FSIN    ; ST(0) = sin(ST(0))
FCOS    ; ST(0) = cos(ST(0))
FTAN    ; ST(0) = tan(ST(0))
FSQRT   ; ST(0) = sqrt(ST(0))
```

#### Sign Operations (2 opcodes)

```assembly
FABS    ; ST(0) = |ST(0)|
FCHS    ; ST(0) = -ST(0)
```

#### Load/Store - Floating Point (3 opcodes)

```assembly
FLD     ; Load float/double to ST(0)
FST     ; Store ST(0) without popping
FSTP    ; Store ST(0) and pop stack
```

#### Load/Store - Integer (3 opcodes)

```assembly
FILD    ; Load integer, convert to float
FIST    ; Store as integer without popping
FISTP   ; Store as integer and pop
```

#### Comparison (2 opcodes)

```assembly
FCOMPP  ; Compare ST(0) and ST(1), pop twice
FUCOMPP ; Unordered compare, pop twice
```

#### Control (5 opcodes)

```assembly
FINIT   ; Initialize FPU
FCLEX   ; Clear exceptions
FLDCW   ; Load control word
FSTCW   ; Store control word
FSTSW   ; Store status word
```

### Operand Format System

FPU opcodes carry a format byte after the opcode that selects the operand
form. For FLD (0xA0) the VM interprets it as (see `src/engine/opcodes/fld.hpp`):

```
0x00 = 32-bit float from memory
0x01 = 64-bit double from memory
0x02 = 64-bit double immediate (encoded in the instruction)
0x03 = ST(i) register copy
```

The assembler picks the format byte automatically: `FLD 10` assembles as an
immediate load, `FLD addr` as a memory load. Note that the assembler requires
one operand for arithmetic forms (`FADD 3`), does not accept float literals
(use integer immediates or memory operands), and does not expose the no-operand
stack forms at assembly level.

### Example Usage

```assembly
; 2 + 3 via the FPU
FINIT
FLD 2                   ; Load 2.0
FADD 3                  ; ST(0) = 2.0 + 3.0
FSTP 1                  ; Store and pop
```

### FPU Status Word

```
Bit 15: Busy (B)
Bit 14: Condition Code 3 (C3)
Bit 11: Stack Top Pointer (bits 0-2)
Bit 10: Condition Code 2 (C2)
Bit 9:  Condition Code 1 (C1)
Bit 8:  Condition Code 0 (C0)
Bits 0-5: Exception flags (Invalid, Denormal, Zero Divide, Overflow, Underflow, Precision)
```

**Documentation**: See [FPU_REFERENCE.md](../reference/FPU_REFERENCE.md) for complete FPU guide

---

## SIMD Vector Operations

### Overview

DemiEngine provides 8 foundational SIMD instructions for parallel data processing using XMM registers.

**Current Status**: ✅ 8 SIMD opcodes implemented (0xD4-0xDB)  
**Roadmap**: Additional SIMD vector operations planned before implementing SSE/AVX/MMX instruction sets

### Architecture

- **Registers**: 16 XMM registers (XMM0-XMM15)
- **Width**: 128-bit per register (4 × 32-bit components)
- **Data Types**: Primarily 32-bit integers/floats
- **Register Mapping**: XMM0-XMM15 mapped to R96-R159

### Instruction Set

#### Vector Arithmetic (2 opcodes)

```assembly
VADD <xmm_dst>, <xmm_src>   ; Element-wise addition
VMUL <xmm_dst>, <xmm_src>   ; Element-wise multiplication
```

#### Vector Reduction (1 opcode)

```assembly
VDOT <xmm_dst>, <xmm_src>   ; Dot product (result in component 0)
```

#### Vector Comparison (1 opcode)

```assembly
VCMPGT <xmm_dst>, <xmm_src> ; Element-wise greater-than comparison
```

#### Vector Operations (2 opcodes)

```assembly
VMAX <xmm_dst>, <xmm_src>       ; Element-wise maximum
VBROADCAST <xmm_dst>, <scalar>  ; Broadcast scalar to all components
```

#### Data Manipulation (2 opcodes)

```assembly
PACKB                   ; Pack bytes with saturation
UNPACKB                 ; Unpack bytes
```

All eight vector instructions take **no operands**: they operate implicitly on
the general-purpose register banks (VADD/VMUL/VDOT/VMAX/VCMPGT/PACKB/UNPACKB
use R0-R3 and R4-R7; VBROADCAST spreads R0 to R4-R7). Operands such as
`VADD XMM0, XMM1` are rejected by the assembler.

### Register Access

```assembly
; XMM registers are accessed as low/high 64-bit halves
LOAD_IMM64 XMM0,      0x400000003F800000   ; XMM0 low 64 bits
LOAD_IMM64 XMM0_HIGH, 0x4080000040400000   ; XMM0 high 64 bits
ADDPS XMM0, XMM1                           ; SSE packed float add
```

### Example Usage

```assembly
; Element-wise addition via the custom vector unit
; R0-R3 = [1, 2, 3, 4], R4-R7 = [5, 6, 7, 8]
LOAD_IMM R0, 1
LOAD_IMM R1, 2
LOAD_IMM R2, 3
LOAD_IMM R3, 4
LOAD_IMM R4, 5
LOAD_IMM R5, 6
LOAD_IMM R6, 7
LOAD_IMM R7, 8

VADD
; Result: R0-R3 = [6, 8, 10, 12]
```

### Use Cases

- Graphics processing (vertices, normals, colors)
- Physics simulations (particles, forces)
- Signal processing (filters)
- Matrix operations
- Audio/image processing

**Documentation**: See [SIMD_REFERENCE.md](../reference/SIMD_REFERENCE.md) for complete SIMD guide

---

## Testing Framework

### Overview

DemiEngine includes a comprehensive testing framework supporting built-in C++
unit tests and in-assembly tests. Run `./bin/demi-engine-debug -t` to see
current counts; the suite is actively expanded, so printed numbers are the
authoritative source.

### Test Types

#### 1. Unit Tests

- C++ unit tests using a custom test framework
- Tests for individual components (assembler, CPU, devices, codegen)
- Located in `src/test/`
- Run with `--test` / `-t` or `--unit-test` / `-ut`

#### 2. Assembly Tests

- In-assembly test definitions with self-documenting syntax
- Category and tag organization for easy filtering
- Located in `tests/*.test.asm`
- Run with `--assembly-test` / `-at` (supports files and folders)

### Test Execution

```bash
# Run built-in unit tests
./bin/demi-engine-debug -t

# Run all assembly tests
./bin/demi-engine-debug -at

# Run one assembly test file
./bin/demi-engine-debug -at tests/arithmetic.test.asm
```

### In-Assembly Test Format

```assembly
.test "test_name" {
    .description "What this test validates"
    .author "DemiEngine Team"
    .category "Test Category"
    .tag "tag1", "tag2"

    ; Test code
    LOAD_IMM R0, 5
    LOAD_IMM R1, 10
    ADD R0, R1

    ; Assertions
    .assert_reg R0, 15
}
```

### Test Metadata

- **`.description`**: Brief explanation (recommended)
- **`.author`**: Test author/team (optional)
- **`.category`**: Group/category (optional)
- **`.tag`**: Comma-separated tags (optional)

### Assertion Commands

- **`.assert_reg <reg>, <value>`**: Register equals value
- **`.assert_mem <addr>, <value>`**: Memory address equals value
- **`.assert_output <text>`**: Program output matches text

### CLI Test Commands

```bash
# Run built-in unit tests
./bin/demi-engine-debug -t

# Run unit tests only
./bin/demi-engine-debug -ut

# Run assembly tests only
./bin/demi-engine-debug -at

# Quiet mode (summary only)
./bin/demi-engine-debug -atq          # Assembly tests quiet

# Select tests by name
./bin/demi-engine-debug -ts fusion_inc_cmp,fusion_dec_cmp
```

### Test Categories

Current test coverage includes:

- **Arithmetic**: Basic math operations
- **Bitwise**: Logical and shift operations
- **Control Flow**: Jumps and conditionals
- **Data Handling**: Memory and data operations
- **Devices**: I/O device functionality
- **FPU**: Floating-point operations
- **Functions**: Function calls and returns
- **Registers**: Register operations
- **SIMD**: Vector operations
- **Stack**: Stack management

### Test Output Features

- Category grouping
- Color-coded results (pass/fail)
- Timing information (per-test and total)
- Metadata display (description, author, tags)
- Pass/fail statistics

**Documentation**: See [TEST_FRAMEWORK_DESIGN.md](../testing/TEST_FRAMEWORK_DESIGN.md) for complete testing guide

---

## I/O Subsystem

### Device Architecture

DemiEngine uses a port-based I/O system with pluggable devices.

### Port Mapping

The devices registered by default (see `src/engine/init.cpp`):

- **Port 1**: Console Device (text I/O)
- **Port 2**: Counter Device (timing/counting)
- **Port 3**: Serial Port (serial communication)
- **Port 4**: File Device (disk-backed storage, `virtual_storage/vhd.dat`)
- **Ports 5 and 6**: RAM Disk (data and control ports, 8 KB)
- **Port 8**: Timer Device (wired to the interrupt controller)

### I/O Instructions

```assembly
IN <reg>, <port>        ; Read from port
OUT <reg>, <port>       ; Write to port
INB/OUTB               ; Byte operations
INW/OUTW               ; Word operations (16-bit)
INL/OUTL               ; Long operations (32-bit)
INSTR/OUTSTR           ; String operations
```

### Console Device (Port 1)

```assembly
; Output string
LOAD_IMM R0, string_addr
OUTSTR R0, 1

; Output character
LOAD_IMM R0, 65         ; ASCII 'A'
OUT R0, 1
```

### File Device (Port 4)

The file device is backed by a disk image. For real host filesystem access,
use Linux syscalls through `INT 0x80`; see [REAL_SYSCALLS.md](REAL_SYSCALLS.md).

### Counter Device (Port 2)

```assembly
; Read counter value
IN R0, 2                ; Get current count

; Reset counter
LOAD_IMM R1, 0
OUT R1, 2               ; Reset to zero
```

### Device Manager

- Dynamic device registration
- Port mapping and routing
- Error handling for invalid ports
- Hot-swappable device support

**Documentation**: See module documentation in `docs/codebase/modules/`

---

## Sandbox & Security

### Overview

DemiEngine includes an opt-in sandbox mode that restricts guest program access
to the host system. By default, programs run with full user permissions. The
`--sandbox` flag enables a VirtualFileSystem (VFS) jail.

### Sandbox Modes

```bash
# Default: full host access (developer mode)
demi-engine -A program.asm

# VFS jail: all file I/O goes through virtual filesystem
demi-engine --sandbox -A untrusted.asm

# VFS jail + real file writes
demi-engine --sandbox --allow-write -A tool.asm

# VFS jail + process execution
demi-engine --sandbox --allow-exec -A build.asm

# Full access (all capabilities granted)
demi-engine --sandbox --allow-read --allow-write --allow-exec -A app.asm
```

### Capability Flags

| Flag | Effect in sandbox |
|------|------------------|
| (none) | VFS jail only — stdout always works, SYS_EXIT always works |
| `--allow-read` | Real filesystem reads bypass VFS |
| `--allow-write` | Real filesystem writes bypass VFS |
| `--allow-exec` | fork+execve permitted |

### What's Always Blocked in Sandbox

- Network operations (SYS_SOCKET)
- Unknown/unmapped syscalls (default deny)
- Raw ioctl (SYS_IOCTL)

### Test Coverage

- SyscallDispatcher policy unit tests (category `sandbox`)
- VirtualFileSystem + VirtualDisk integration unit tests (category `vfs`)
- 4 end-to-end sandbox assembly tests (`tests/sandbox_e2e.test.asm`) and
  2 VirtualDisk integration tests (`tests/vdisk_integration.test.asm`);
  they skip unless run with `--sandbox`:
  `./bin/demi-engine-debug --sandbox -at tests/sandbox_e2e.test.asm`
  `./bin/demi-engine-debug --sandbox -at tests/vdisk_integration.test.asm`

---

## Assembly Language

### Syntax Overview

DemiEngine assembly supports both hex and mnemonic formats with modern features.

### Entry Point Behavior

**Important**: DemiEngine assembly does NOT require a `main:` label or specific entry point. Execution begins at the first instruction in the file (address 0x00).

- The `main:` label in example files is purely for readability and convention
- You can start with any instruction - the CPU begins executing from the top
- Test files (`.test` blocks) have special handling and don't need entry labels

**Examples**:

```assembly
; This works - starts immediately
LOAD_IMM R0, 42
ADD R0, R1
HALT

; This also works - 'main:' is just a label
main:
    LOAD_IMM R0, 42
    ADD R0, R1
    HALT
```

### Basic Syntax

```assembly
; Comments start with semicolon
LOAD_IMM R0, 42         ; Load immediate value
ADD R1, R0              ; Add registers
STORE 0x100, R1         ; Store to memory
```

### Data Directives

```assembly
.data
    message: .string "Hello, World!"
    value: .byte 42
    buffer: .space 64

.bss
    uninitialized: .space 256
```

### Labels and Jumps

```assembly
start:
    LOAD_IMM R0, 10

loop:
    DEC R0
    JNZ loop            ; Jump to label

    JMP end

end:
    HALT
```

### String Definitions

```assembly
; Null-terminated strings
.string "Hello"         ; Automatically adds \0

; Manual byte definition
.byte 'H', 'e', 'l', 'l', 'o', 0
```

### In-Assembly Tests

```assembly
.test "addition test" {
    .description "Test basic addition"

    LOAD_IMM R0, 5
    LOAD_IMM R1, 10
    ADD R0, R1

    .assert_reg R0, 15
}
```

### Comments and Documentation

```assembly
; Single-line comment

# Alternative comment style

/*
 * Multi-line comments
 * (if supported by assembler)
 */
```

### Assembler Features

- Two-pass assembly
- Label resolution
- Macro support (planned)
- Error reporting with line numbers
- Symbol table generation

**Documentation**: See assembler docs in `docs/codebase/modules/assembler.md`

---

## Debugging Tools

### Step Debugger

DemiEngine includes an interactive step-through debugger.

#### Usage

```bash
# Step through an assembly program
./bin/demi-engine-debug -A program.asm -ds
```

At the `debug>` prompt: press Enter to execute one instruction, `c` to run to
completion, `r` to print registers, `q` to quit.

### Structured Error Handling

DemiEngine provides comprehensive error handling with categorized error codes:

- **Error Codes**: Structured system (0x001-0x5FF) for precise error identification
- **Debug Categories**: CPU, Memory, Assembler, I/O, Tests, and Device debugging
- **Context Information**: Register states, memory contents, program counter values
- **Error Recovery**: Graceful error handling with detailed diagnostics

**Documentation**: See [Error Handling Implementation](../development/ERROR_HANDLING_IMPLEMENTATION.md) for complete reference

### Command-Line Debugging

```bash
# Verbose execution with structured output
./bin/demi-engine-debug -A program.asm -d

# Trace-level output
./bin/demi-engine-debug -A program.asm -dv

# Filter debug level (comma-separated values supported)
./bin/demi-engine-debug -A program.asm -dl info,critical
```

### Logging System

- **Structured Levels**: ERROR, WARNING, INFO, DEBUG with error codes
- **Colored Output**: Terminal colors for log levels and categories
- **Timestamps**: Optional timestamp prefixes
- **Module Tags**: Tag logs by component (CPU, Memory, etc.)
- **Context Preservation**: Register dumps and memory states in error messages

**Documentation**: See `docs/codebase/modules/` for component-specific debugging

---

## Feature Roadmap

### Implemented

- Core instruction set with x86-style registers
- FPU (23 opcodes)
- Custom SIMD foundation (8 opcodes) plus SSE/SSE2 packed operations
- 64-bit ALU operations (ADD64 through MOD64)
- Comprehensive testing framework
- I/O subsystem with multiple devices
- Assembly toolchain (lexer, parser, assembler) with test support
- Step debugger
- DASM native x86/x64 code generation with ELF output
- Demi language frontend with native compilation (the interactive REPL is unavailable in v0.1.0)

### Planned

- VM dispatch for the registered-but-unreachable handlers: AVX (0xC0-0xDD), MMX (0xE0-0xEA), extended-register MULEX/DIVEX/CMPEX/PUSHEX/POPEX, MODEFLAG, and the x86 fill-ins (BT family, CMOV, string ops, SETcc)
- Debug directives in VM mode (opcode 0x42 is now the exception family; directives need a new opcode)
- Macro system (beyond the existing `.irp`/`.rept` support)
- Virtual memory system
- DMA controller

---

## Memory Characteristics

- Default VM memory: 1 MB (`DEMI_DEFAULT_MEMORY_SIZE` in `src/config.hpp`)
- Maximum: 4 GB (`DEMI_MAX_MEMORY_SIZE`, 64-bit addressing; `--memory` accepts
  sizes up to the 4 GB ceiling)
- Test programs run with a 256-byte memory to exercise bounds checks
- The embedding C API defaults to 16 MB (`demi_engine_default_config`)

---

## Integration Examples

### FPU + Vector Unit Integration

```assembly
; Compute 5 squared via the vector unit and square-root it via the FPU
; VDOT computes the dot product of R0-R3 and R4-R7 into R0

LOAD_IMM R0, 3
LOAD_IMM R1, 4
LOAD_IMM R2, 0
LOAD_IMM R3, 0
LOAD_IMM R4, 3
LOAD_IMM R5, 4
LOAD_IMM R6, 0
LOAD_IMM R7, 0

VDOT                    ; R0 = 9 + 16 = 25

; Transfer to FPU for square root
STORE R0, temp_addr
FLD temp_addr           ; Load value from memory as double
FSQRT                   ; sqrt(25) = 5
FSTP 1                  ; Store and pop
```

---

## See Also

- [QUICK_REFERENCE.md](../reference/QUICK_REFERENCE.md) - Instruction reference
- [FPU_REFERENCE.md](../reference/FPU_REFERENCE.md) - Complete FPU guide
- [SIMD_REFERENCE.md](../reference/SIMD_REFERENCE.md) - Complete SIMD guide
- [TEST_FRAMEWORK_DESIGN.md](../testing/TEST_FRAMEWORK_DESIGN.md) - Testing guide
- [API_REFERENCE.md](../codebase/API_REFERENCE.md) - C++ API documentation
- [README.md](../README.md) - Main project documentation
- [roadmap.md](../../roadmap.md) - Future development plans
