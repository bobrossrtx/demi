# DemiEngine Examples

This directory contains working example programs for the DemiEngine virtual machine, organized by target.

## Quick Start

Run any example with:

```bash
./bin/demi-engine-debug -A examples/x64/basic/hello_world.asm
```

## Directory Layout

- **`x64/`** — 64-bit assembly examples (basic, control_flow, data, features, games, interrupts, io, network, syscalls, shared). See `x64/README.md`.
- **`x86/`** — 32-bit assembly examples, including the `ground-up/` series ported from *Programming from the Ground Up*. See `x86/README.md`.
- **`demi/`** — Demi language programs (`.dem`), runnable with `-A` and compilable with `-o`.
- **`embedding/`** — C and C++ programs that embed the engine through `libdemi`.
- **`bin/`** — Prebuilt example outputs.

## Highlighted Examples

### x64 basic/

- **`x64/basic/hello_world.asm`** - Classic "Hello, World!" program
  - Output: `Hello, World!`
  - Demonstrates: DB data, LOAD_IMM, INT 0x80 sys_write

- **`x64/basic/simple_addition.asm`** - Basic arithmetic
  - Output: `42 + 13 = 55`
  - Demonstrates: ADD, SUB, register operations

- **`x64/basic/simple_digit.asm`** - Outputs a single digit
  - Output: `Number output: 5`
  - Demonstrates: Number-to-ASCII conversion, basic arithmetic

### x86 series

- **`x86/advanced/readable_calculator.asm`** - Arithmetic with readable output
  - Output: `5 + 3 = 8`
  - Demonstrates: Arithmetic operations, formatted output

- **`x64/io/decimal_output.asm`** - Number-to-string conversion
  - Output: `Decimal output: 123`
  - Demonstrates: Multi-digit number display, division/modulo

- **`x64/control_flow/counting_loop.asm`** - Loop demonstration
  - Output: `1 2 3 4 5`
  - Demonstrates: Loops, conditional jumps, counters

- **`x86/features/core_instructions.asm`** - Comprehensive instruction showcase
  - Demonstrates: A broad range of CPU instructions with final register dump

- **`x86/features/fpu_showcase.asm`** - Self-checking x87 FPU exercise
  - Output: verification banner listing every exercised FPU opcode

### Demi language

- **`demi/hello.dem`** - Minimal Demi program
- **`demi/fib.dem`** - Fibonacci in Demi, compiled natively with `-o`
- **`demi/gfx_demo.dem`** - Virtual display demo: gradient, border, and
  8x8-font title in a 320x240 window (needs X11; see `docs/usage/GFX.md`)

## Instruction Set Coverage

These examples demonstrate:

- Arithmetic: ADD, SUB, MUL, DIV
- Logic: AND, OR, XOR, NOT
- Comparison: CMP with conditional jumps (JZ, JNZ, JG, JL, JGE, JLE)
- Memory: LOAD_IMM, MOV, STORE, LOAD
- I/O: OUT, OUTSTR (console output), INT 0x80 syscalls
- Control: JMP, CALL, RET, HALT
- Bit operations: SHL, SHR

## Assembly Language Format

- Instructions are **UPPERCASE** (`LOAD_IMM`, `ADD`, `OUT`)
- Register names use x86-style names (`RAX`, `EAX`) or numeric (`R0`, `R1`)
- Comments start with `;` or `#`
- Labels end with `:`
- Immediate values are decimal numbers

## Tips

- Most arithmetic instructions work with registers only (no immediate operands)
- To output readable numbers, convert to ASCII by adding 48 (`'0'`)
- For multi-digit numbers, use division to extract individual digits
- Use `OUTSTR reg, 1` for strings or `OUT reg, 1` for single characters on the console (port 1)
