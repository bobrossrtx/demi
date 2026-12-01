# DemiEngine Test Suite

This directory contains the organized test suite for DemiEngine, structured for maintainability and clarity.

## Test Organization

All test files follow the naming convention: `testname.test.asm`

### Core Test Files

| Test File               | Description                      | Tests | Focus Area                                         |
| ----------------------- | -------------------------------- | ----- | -------------------------------------------------- |
| `arithmetic.test.asm`   | Basic arithmetic operations      | 8     | ADD, SUB, MUL, DIV, MOD, INC, DEC, overflow        |
| `memory.test.asm`       | Memory operations and addressing | 6     | LOAD, STORE, LOADR indirect addressing, boundaries |
| `control_flow.test.asm` | Jumps and conditionals           | 7     | JMP, conditional jumps, loops, comparisons         |
| `logical.test.asm`      | Bitwise and logical operations   | 7     | AND, OR, XOR, NOT, shifts, XOR swap                |
| `registers.test.asm`    | Register operations              | 6     | MOV, LOAD_IMM, independence, extended registers    |
| `stack.test.asm`        | Stack operations                 | 9     | PUSH, POP, LIFO order, flag operations             |
| `simd.test.asm`         | SIMD and SSE operations          | 7     | VADD, VMUL, VDOT, VMAX, VBROADCAST, ADDPS          |
| `fpu.test.asm`          | Floating-point arithmetic        | 7     | FLD, FST, FADD, FSUB, FMUL, FDIV, trigonometry     |
| `errors.test.asm`       | Error handling and exceptions    | 5     | Division by zero, invalid opcodes, stack overflow  |
| `algorithms.test.asm`   | Complex algorithmic operations   | 5     | Fibonacci, factorial, max finding, binary search   |
| `benchmarks.test.asm`   | Performance benchmarks           | 4     | Algorithm performance testing                      |
| `loadr.test.asm`        | LOADR indirect addressing        | 2     | Specialized LOADR instruction tests                |
| `structure.test.asm`    | Assembler structure              | 3     | Sections, `.org`, entry points, interleaving       |
| `extended_ops.test.asm` | Extended-register ops            | 6     | MULEX/DIVEX/CMPEX/PUSHEX/POPEX (R8-R15 class)      |
| `exceptions.test.asm`   | Exception framework              | 2     | THROW/TRY landing pads (Demi language runtime)     |

Counts above reflect the `.test` blocks in each file; the runner prints
authoritative totals when executed.

## Running Tests

### Run All Assembly Tests

```bash
./bin/demi-engine-debug -at
```

### Run Specific Test File

```bash
./bin/demi-engine-debug -at tests/arithmetic.test.asm
```

### Run a Test Folder

```bash
./bin/demi-engine-debug -at tests/opcodes/
```

### Run with Detailed Output

```bash
./bin/demi-engine-debug -at tests/simd.test.asm -td
```

## Test Categories

- **Arithmetic**: Basic math operations and overflow handling
- **Memory**: Load/store operations and memory addressing modes
- **Control Flow**: Program flow control and conditional execution
- **Logical Operations**: Bitwise operations and shift instructions
- **Registers**: Register manipulation and data movement
- **Stack**: Stack-based operations and LIFO behavior
- **SIMD**: Foundation vector processing operations
- **FPU**: Floating-point arithmetic and mathematical functions
- **Error Handling**: Exception and error condition testing
- **Algorithms**: Complex algorithmic implementations
- **Benchmarks**: Performance measurement and optimization testing

Performance benchmarks live in `benchmarks/suite/` (132 benchmarks, 13 category
files) and run with `./bin/demi-engine-debug -b` — see `benchmarks/README.md`.
The `benchmarks.test.asm` file here contains algorithm benchmarks that also run
as regular tests under `-at`.

## Test Coverage

- **Total Tests**: 582 assembly tests (579 passed, 3 intentionally skipped as
  of December 2026 — sandbox/vdisk tests skip without `--sandbox`; run the
  runner for live counts)
- **Core Instructions**: Coverage of fundamental operations
- **SIMD**: Vector operations with validation
- **FPU Operations**: Floating-point instructions tested
- **Error Conditions**: Error handling validation
- **Memory Operations**: Addressing modes including indirect (LOADR)

## Implementation Status

- **SIMD Foundation**: 8 vector operations implemented and tested
- **FPU Arithmetic**: Floating-point mathematics support
- **Core Instructions**: Basic operations functional
- **Error Handling**: Exception management
- **LOADR Indirect**: Memory addressing implemented

Run `./bin/demi-engine-debug -at` to confirm the current state.
