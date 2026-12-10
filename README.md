# DemiEngine

[![Build Status](https://github.com/bobrossrtx/demi/actions/workflows/build.yml/badge.svg)](https://github.com/bobrossrtx/demi/actions/workflows/build.yml)
[![License](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
[![Tests Passing](https://img.shields.io/badge/tests-0%20failing-brightgreen.svg)](#testing)

![C++](https://img.shields.io/badge/c++-%2300599C.svg?style=for-the-badge&logo=c%2B%2B&logoColor=white)

## **Virtual Machine & Programming Language Platform**

_Complete custom toolchain for the Demi programming language - the Vim of programming languages_

Infinitely customizable: every aspect configurable to match your exact needs. Just as Vim lets you tailor your editor to perfection, Demi lets you customize syntax, semantics, behavior, and tooling on a per-project basis.

DemiEngine is the foundational backend for **Demi**, a programming language designed for deep customization. With a virtual machine featuring 138 registers, 256 defined opcodes (222 dispatchable at runtime — see `./bin/demi-engine-debug --version` and `docs/reference/OPCODE_STATUS.md`), and a combined suite of 415 unit tests and 588 assembly tests with 0 failures (17 intentionally skipped without `--sandbox`: 14 sandbox/vdisk tests + 3 `.skip` markers; 585/588 with `--sandbox`), DemiEngine provides the infrastructure for a dual-mode execution system: rapid interpretation for development and native compilation for production performance.

---

## 🎯 **Project Vision**

**Current Status:** Backend complete; Demi language frontend working (REPL + native compilation); stdlib, exceptions, and classes shipped

DemiEngine serves as the foundation for the **Demi programming language**. The project includes a working language frontend (lexer, parser, semantic analysis, native code generation, and a REPL), a DASM-implemented standard library, an exception framework (throw/try/catch), namespaces and classes, alongside the assembly toolchain. The language's headline customization features are designed and planned:

- 🎭 **Total Language Customization**: Project-specific syntax, keywords, and behaviors (planned, `demi.toml`)
- ⚡ **Dual-Mode Execution**: Interpretation for development + native compilation for production (shipped)
- 🌍 **Project-Specific Dialects**: Different language variants per project without touching core (planned)
- 🚀 **Performance**: Native x86-64 codegen instead of interpretation (shipped; measured below)

### 📊 **Measured performance** (benchmarks/run_comparison.py, i7-8700, gcc 13.3)

| kernel | VM | native | C (gcc -O2) | VM/native | native/C |
|---|---:|---:|---:|---:|---:|
| recursive fib(20) | 518 ms | 0.86 ms | 0.55 ms | 604x | 1.55x |
| 16x16 matmul | 211 ms | 1.35 ms | 0.56 ms | 156x | 2.42x |
| mandelbrot (fixed-point) | 3295 ms | 1.52 ms | 0.63 ms | 2164x | 2.42x |
| bubble sort 64 | 100 ms | 0.56 ms | 0.52 ms | 179x | 1.07x |
| primes < 2000 | 335 ms | 0.72 ms | 0.48 ms | 465x | 1.49x |
| collatz 1..500 | 465 ms | 0.82 ms | 0.54 ms | 569x | 1.51x |
| nested while loops | 499 ms | 0.78 ms | 0.50 ms | 644x | 1.55x |
| 7000 calls | 206 ms | 0.67 ms | 0.53 ms | 309x | 1.27x |

Native compilation runs the same Demi source **172-1964x faster than the
VM** and within **1.25-2.3x of gcc -O2** on identical algorithms. Native
output is verified equal to the C baseline for every kernel —
`benchmarks/run_comparison.py` fails the run on any mismatch. Full
methodology and reproducible results: `benchmarks/README.md`.

### 📈 **Development Roadmap**

| Stage       | Status        | Target  | Description                                  |
| ----------- | ------------- | ------- | -------------------------------------------- |
| **Stage 1** | ✅ Complete   | Q4 2025 | Core VM Backend (opcodes, 138 registers)     |
| **Stage 2** | ✅ Complete   | Q1 2026 | Assembly Language Expansion (SIMD, FPU, SSE) |
| **Stage 3** | ✅ Working    | Q2 2026 | DASM x86/x64 Cross-Assembler + ELF Output    |
| **Stage 4** | 🚧 Working    | Q3 2026 | Demi Language Frontend (REPL + native compilation) |
| **Stage 5** | 🔜 Planning   | Q4 2026 | D-ISA Assembler Integration                  |
| **Stage 6** | 🔜 Planning   | Q1 2027 | Custom Linker                                |
| **Stage 7** | 🔜 Planning   | Q2 2027 | Unified `demi` Toolchain                     |
| **Stage 8** | 🔜 Planning   | Q4 2027 | JIT Compilation                              |

---

## 🚀 **Quick Start**

### Prerequisites

```bash
# Only build tools required — make fetches fmt into extern/fmt on first build
sudo apt install build-essential
```

### Build and Run

```bash
# Clone and build (debug binary at bin/demi-engine-debug)
git clone https://github.com/bobrossrtx/demi.git
cd demi
make

# Run comprehensive test suite (unit tests)
make test

# Run assembly file (primary usage)
./bin/demi-engine-debug -A examples/x64/syscalls/hello_world.asm

# Enable debug mode with detailed logging
./bin/demi-engine-debug -A examples/x64/syscalls/hello_world.asm -dv

# Compile a Demi program to a standalone native executable
./bin/demi-engine-debug -A examples/demi/fib.dem -o fib
./fib

# Run specific test file
./bin/demi-engine-debug -at tests/arithmetic.test.asm

# Run unit tests
./bin/demi-engine-debug -ut
```

### Command Line Interface

```
General Options:
  --help                    -h      Shows help information
  --version                 -V      Shows version information
  --verbose                 -v      Verbose: informational messages + diagnostic excerpts/notes (repeat -vv, -vvv for more)
  -vv                               Verbose diagnostics: source excerpts, notes, suggestions
  -vvv                              More verbose: adds info-level diagnostics
  -vvvv                             Maximum verbosity: adds internal detail (offsets, tables)

Execution Options:
  --hex                     -H      Path to hex file (hex bytes, space or newline separated)
  --assembly                -A      Assembly mode: assemble and run .asm file
  --assembly-output         -ao     Output assembled bytecode to file (default: out.hex)
  --hex-out                 -hxo    Output assembled bytecode to file as formatted hex bytes
  --compile                 -o      Compile program into a standalone executable (optionally specify output name)
  --assembly-target                 Set assembler output target (demi-bytecode, x86-elf32, x86-elf64)
  --debug-info              -g      Include DWARF debug info in compiled binaries
  --listing                 -l      Generate assembly listing file (.lst)
  -W                        -w      Enable assembler warnings (default: on)
  --Werror                          Treat warnings as errors
  --shared                          Generate shared library (.so) instead of executable
  --interactive             -i      Start interactive REPL (Demi language)
  --entry-point             -e      Specify entry point symbol (default: _start)
  --architecture            -arch   Set CPU architecture (x86, x64, auto)
  --max-steps                       Set instruction budget for execution (0 = unlimited; default: 1000000000)
  -x86                              Force x86 (32-bit) mode
  -x64                              Force x64 (64-bit) mode
  --memory                  -mem    Set VM memory size (e.g. 1MB, 16M, 512KB, 50%, auto, max; default: 1MB, max 4GB)

Debugging Options:
  --debug                   -d      Enable debug mode
  --debug-level             -dl     Set debug level (trace, detail, info, important, critical, all). Supports comma-separated values.
  --debug-verbose           -dv     Enable debug with verbose output (TRACE level)
  --debug-quiet             -dq     Enable debug with minimal output (IMPORTANT level)
  --hexdump                         Enable bytecode hex dump output after assembly
  --extended-registers      -er     Show extended register output (50 registers)
  --debug-file              -f      Debug file path
  --memdump                 -m      Print memory dump after execution
  --debug-step              -ds     Run with step-through debugger

Testing Options:
  --test                    -t      Run built-in unit tests, or test specific files if paths provided (combine with -at to run both)
  --unit-test               -ut     Run built-in unit tests only, specific test by name, or test file
  --assembly-test           -at     Run in-assembly tests (supports files and folders; combine with -t to run both)
  --assembly-test-quiet     -atq    Run in-assembly tests in quiet mode (supports files and folders)
  --test-filter                     Filter test output (all|fails|success)
  --test-debug              -td     Enable verbose test debugging output (shows fusion engine, opcode dispatch, etc.)
  --test-select             -ts     Run specific test(s) by name (comma-separated, e.g. -ts fusion_inc_cmp,fusion_dec_cmp)
  --assembly-test-debug     -atd    Enable verbose assembly test debugging output
  --benchmark               -b      Run benchmarks (optionally specific files/folders; default: benchmarks/)
  --benchmark-iterations            Default iterations per benchmark (default 10)
  --benchmark-warmup                Default warmup iterations per benchmark (default 3)
  --benchmark-delay                 Microscopic delay between benchmark tests in ms (default 1.0; use e.g. 0.01)
  --benchmark-measure               Measure mode: time|instructions (default time)
  --benchmark-filter                Only run benchmarks whose name contains this substring
  --benchmark-max                   Maximum benchmarks to run in one invocation (default 50)
  --benchmark-dem           -bd     Benchmark .dem programs (optionally specific files/folders; default: benchmarks/demi/)
  --benchmark-compile               Also measure the compile pipeline per .dem benchmark (adds '<name> [compile]' rows)

Sandbox Options:
  --sandbox                         Enable sandbox mode (restricts file I/O, exec, network)
  --allow-read                      Allow host file reads when sandbox is enabled
  --allow-write                     Allow host file writes when sandbox is enabled
  --allow-exec                      Allow fork+execve when sandbox is enabled
  --allow-ioctl                     Allow raw ioctl in sandbox mode
  --vfs-container                   Path to VFS container file (default: /tmp/demi_sandbox.vfs)
```


Run `./bin/demi-engine-debug --help` for the complete, current flag list. Short
flags link (`-atq` = `-at` + quiet), `-t -at` runs both suites in one process,
and `-v`/`-vv`/`-vvv` control diagnostic verbosity.

---

## 🔧 **DASM Cross-Assembler — x86 & x64 Native Output**

DASM (Demi ASseMbler) preserves its own syntax while emitting native x86/x64 machine code. The same `.asm` source can target the Demi VM (bytecode), a runnable x86-32 Linux ELF, or a runnable x86-64 Linux ELF:

```bash
# Target the Demi VM (default) — assemble and run
./bin/demi-engine-debug -A program.asm

# Compile to a runnable x86-32 ELF executable
./bin/demi-engine-debug -A program.asm --assembly-target x86-elf32 -o program
chmod +x program && ./program

# Compile to a runnable x86-64 ELF executable
./bin/demi-engine-debug -A program.asm --assembly-target x86-elf64 -o program
```

### Instruction Coverage (x86/x64 native)

The native backends cover the core integer instruction set plus x86 system/privilege instructions, with comprehensive operand forms — enough to assemble everything in `examples/x86/ground-up/` (ported from *Programming from the Ground Up*):

| Category | Instructions |
|---|---|
| Data movement | MOV (reg, imm, mem, symbol, indexed), MOVSX, MOVZX, XCHG, BSWAP |
| Stack | PUSH, POP, PUSHF/POPF, PUSHA/POPA (and D forms) |
| Arithmetic | ADD, SUB, INC, DEC, NEG, MUL, IMUL, DIV, IDIV |
| Logic | AND, OR, XOR, NOT, TEST |
| Comparison | CMP |
| Shift/rotate | SHL/SAL, SHR, SAR (imm8 and CL), ROL, ROR, RCL, RCR |
| Flags | CLC, STC, CMC, CLD, STD, LAHF, ADC, SBB |
| Bit tests | BT, BTS, BTR, BTC, CMPXCHG, XADD |
| Address | LEA (base+disp, indexed, symbol) |
| Control flow | CALL, JMP (incl. register-indirect), Jcc, SETcc, RET |
| System/priv | INT, IRET, NOP, CLI/STI, LGDT, LIDT, LLDT, LTR, STR, VERR, VERW, JMPF, CALLF, segment-register MOV/PUSH/POP, CPUID, RDTSC |
| SIMD/FPU | SSE packed ops and x87 FPU opcodes |

**Operand forms:** reg-reg, reg-imm, [base+disp], [base+idx*scale+disp], [idx*scale+disp], [symbol±disp], mem→reg, reg→mem, mem+imm, register-indirect CALL/JMP, PC-relative branches.

**x86-64 backend:** instruction parity with REX.W prefix support. Avoid using reserved mnemonics as labels (e.g. `loop:` — `LOOP` is an instruction).

### ELF Output

- **ELF32 executables**: `.text`, `.data`, `.rodata`, `.bss` sections, entry stub, `chmod 0755` — run directly
- **ELF64 executables**: same sections with `RELA` relocations (`R_X86_64_64`, `R_X86_64_PC32`, `R_X86_64_32`)
- **DWARF debug info**: `--debug-info` / `-g` emits `.debug_line`/`.debug_info` sections
- **Verified**: the `examples/x86/ground-up/` series compiles with `-o` and runs correctly

### ABI-Aware Lowering

Use `.function` to declare a function — prologue (`PUSH EBP; MOV EBP,ESP`) and epilogue (`LEAVE`) are auto-emitted:

```asm
.function sum_to_n
sum_to_n:
    MOV ECX, [EBP+8]     ; parameter access
    MOV EAX, 0
next:
    CMP ECX, 0
    JLE done
    ADD EAX, ECX
    DEC ECX
    JMP next
done:
    RET                  ; LEAVE auto-inserted
```

### Preprocessor

`.include`, `.define`, `.undef`, `.ifdef`/`.ifndef`/`.elif`/`.else`/`.endif`, `.rept`/`.endr`; constants via `NAME EQU value` (the `NAME = value` GNU form is not supported)

### Data Directives

DB, `.dw`, `.dd`, `.dq`, `.string`/`.asciz`, `.resb`/`.zero`/`.bss`, `.align`

---

## ⭐ **Key Features**

### 🖥️ **Advanced Virtual Machine**

- **138-Register Architecture**: Comprehensive register set with x86-64 style registers
- **Opcode Instruction Set**: Arithmetic, logic, memory, I/O, control flow, SIMD, SSE, FPU, and 64-bit extensions (256 defined, 222 dispatchable; see `--version`)
- **Custom SIMD Operations**: 8 fundamental vector instructions for parallel computation (VADD, VMUL, VDOT, VMAX, etc.)
- **SSE/SSE2 Operations**: 26 packed single/double floating-point operations (MOVAPS-CMPPD)
- **FPU Arithmetic Operations**: 23 floating-point instructions (FADD, FSIN, FSQRT, etc.) with full mathematical support
- **64-bit Extensions**: 16 extended-width ALU and logic operations (ADD64-MOD64)
- **Dynamic Memory System**: 1MB default in the VM, up to 4GB per process (64-bit addressing); configurable via `--memory`
- **Device I/O System**: Modular devices (console, counter, serial port, file storage, RAM disk, timer, virtual display) with port-based communication
- **Step Debugger**: Interactive instruction-level stepping with register inspection

### 🔧 **Development Tools**

- **Assembly Language**: Complete lexer → parser → assembler → bytecode pipeline
- **Test Framework**: In-assembly tests with categories, tags, benchmarks, and assertions
- **Build System**: Automated compilation and testing with Make
- **Error Handling**: Structured error codes with categorized reporting
- **Demi Language**: Frontend with REPL (`-i`) and native compilation (`-o`)

### 🎯 **Production Ready**

- **Memory Safety**: Bounds checking and validation
- **Standalone Compilation**: Generate native x86/x64 executables
- **Cross-Platform**: Linux is the primary, CI-verified platform; the Makefile has a `PLATFORM=windows` cross-compile toggle (mingw-w64 required, not exercised by CI)
- **Extensibility**: Straightforward addition of new devices and instructions

---

## 📚 **Documentation**

### 📖 **Complete Guide**

- **[📋 Project Roadmap](roadmap.md)** – Complete development plan and vision
- **[📚 Documentation Hub](docs/README.md)** – Comprehensive technical documentation
- **[🎮 Usage Guide](docs/usage/README.md)** – Learn to write programs and use the system
- **[🔧 API Reference](docs/codebase/API_REFERENCE.md)** – Technical details for developers

### 🎓 **Learning Resources**

- **[📝 Examples](examples/README.md)** – Sample programs demonstrating features
- **[🧪 Test Cases](tests/)** – Real-world usage patterns
- **[⚠️ Troubleshooting](docs/usage/TROUBLESHOOTING.md)** – Common issues and solutions
- **[🤝 Contributing](CONTRIBUTING.md)** – How to contribute to the project

### 🚀 **Feature Documentation**

- **[🌟 Features Overview](docs/usage/FEATURES.md)** – Complete feature documentation
- **[⚡ Quick Reference](docs/reference/QUICK_REFERENCE.md)** – Instruction set quick reference
- **[🔢 FPU Reference](docs/reference/FPU_REFERENCE.md)** – Complete floating-point unit guide
- **[📊 SIMD Reference](docs/reference/SIMD_REFERENCE.md)** – Complete vector operations guide
- **[🧪 Test Framework](docs/testing/TEST_FRAMEWORK_DESIGN.md)** – Testing system documentation

---

## 🏗️ **Architecture Overview**

```
┌─────────────────────────────────────────────────────────────┐
│                    DemiEngine Architecture                  │
├─────────────────────────────────────────────────────────────┤
│  Demi Language Frontend (src/language/)                     │
│  ┌─────────────────┐  ┌─────────────────┐                   │
│  │ Lexer/Parser    │  │ AST Generation  │                   │
│  │ (.dem files)    │→ │ & Type Checking │                   │
│  └─────────────────┘  └─────────────────┘                   │
│                              ↓                              │
├─────────────────────────────────────────────────────────────┤
│  DemiEngine Backend                                         │
│  ┌─────────────────┐  ┌─────────────────┐  ┌─────────────┐  │
│  │ Assembly        │  │ Virtual Machine │  │ Device      │  │
│  │ Toolchain       │→ │ CPU (138 regs)  │↔ │ I/O System  │  │
│  │ (.asm → bytes)  │  │ 256 opcodes     │  │ (6 devices) │  │
│  └─────────────────┘  └─────────────────┘  └─────────────┘  │
│                              ↓                              │
│  ┌─────────────────┐  ┌─────────────────┐                   │
│  │ Native Codegen  │  │ Test Framework  │                   │
│  │ (DASM/ELF)      │  │ (unit + asm)    │                   │
│  └─────────────────┘  └─────────────────┘                   │
└─────────────────────────────────────────────────────────────┘
```

### 🎯 **Core Components**

| Component           | Status      | Description                                      |
| ------------------- | ----------- | ------------------------------------------------ |
| **CPU Engine**      | ✅ Complete | 138 registers, 256 defined opcodes (222 dispatchable) |
| **Memory System**   | ✅ Complete | 1MB default, up to 4GB per process (64-bit addressing) |
| **Device Manager**  | ✅ Complete | Console, Counter, Serial, File, RAM Disk, Timer, Gfx Display |
| **Assembly Tools**  | ✅ Complete | Full lexer → parser → assembler pipeline         |
| **Native Codegen**  | ✅ Working  | x86/x64 ELF output through DASM                  |
| **Demi Frontend**   | ✅ Working  | REPL (`-i`), native compilation (`-o`), stdlib, exceptions |
| **Test Framework**  | ✅ Complete | Unit tests plus in-assembly test suite           |

---

## 🧪 **Testing**

Testing is a first-class part of the project: every dispatchable opcode
category has both unit-level and in-assembly coverage, and the CI workflow
runs the full combined suite on every push.

### Test Coverage

```bash
# Run built-in unit tests
./bin/demi-engine-debug -t

# Run assembly tests only
./bin/demi-engine-debug -at

# Quiet mode for minimal output
./bin/demi-engine-debug -atq            # Assembly tests, quiet (-at + -q linked)

# Test specific files only
./bin/demi-engine-debug -at tests/algorithms.test.asm    # Test single file
./bin/demi-engine-debug -at tests/                       # Test a folder
```

The runners print current totals; counts change as tests are added.

### Test Suite Flags

- `--test` / `-t` - Run built-in unit tests, or test a specific file if a path is provided
- `--unit-test` / `-ut` - Run unit tests only, or test a specific file
- `--assembly-test` / `-at` - Run assembly tests (unit-test style grouped output), supports files and folders
- `--assembly-test-quiet` / `-atq` - Assembly tests in quiet mode (results + timing only)

**Argument Linking**: Combine flags for faster workflows:

- `-atq` - Assembly tests, quiet mode

**See [docs/development/CLI_IMPROVEMENTS.md](docs/development/CLI_IMPROVEMENTS.md) for detailed usage examples**

### Test Categories

- **Unit Tests** - Core VM, sandbox, VFS, fusion, codegen validation
- **Assembly Tests** - In-assembly test execution and validation
- **Memory Tests** - Bounds checking and safety validation
- **Device Tests** - I/O system functionality
- **Register Tests** - Extended register system (138 registers)
- **Performance Tests** - Benchmark directives and timing

### Test Output Features

- **Category Grouping**: Tests organized by category with timing
- **Performance Metrics**: Individual test timing and slowest test identification
- **Color-Coded Results**: Visual feedback with green (✓) and red (✗) indicators
- **Quiet Mode**: Minimal output showing only results and key statistics

### Test Organization

```bash
# Run unit tests (also the default `make test` target)
make test

# Run the full assembly suite
./bin/demi-engine-debug -at

# Sandbox-dependent tests skip without the flag; run them explicitly:
./bin/demi-engine-debug --sandbox -at tests/sandbox_e2e.test.asm
./bin/demi-engine-debug --sandbox -at tests/vdisk_integration.test.asm

# Test layout
tests/           # Core test files (arithmetic, memory, stack, ...)
tests/opcodes/   # Per-opcode instruction tests
tests/64bit/     # 64-bit instruction tests
tests/directives/ # Assembler directive tests
examples/        # Sample programs and learning examples
benchmarks/      # 132 .asm benchmarks + 24 .dem benchmarks
```

### Current Capabilities and Limitations

**Fully Implemented** (222 dispatchable opcodes per `--version`):

- ✅ Core arithmetic: ADD, SUB, MUL, DIV, INC, DEC, MOD
- ✅ Bitwise logic: AND, OR, XOR, NOT, SHL, SHR
- ✅ Control flow: JMP, JZ, JNZ, JS, JNS, JC, JNC, JO, JNO, JG, JL, JGE, JLE
- ✅ Memory: LOAD, STORE, LEA, SWAP, MOV, LOADR, STORER
- ✅ Stack: PUSH, POP, PUSH_FLAG, POP_FLAG, PUSH_ARG, POP_ARG, CALL, RET
- ✅ I/O: IN, OUT, INB, OUTB, INW, OUTW, INL, OUTL, INSTR, OUTSTR
- ✅ GFX syscalls: 218-221 (virtual display; see `docs/usage/GFX.md`)
- ✅ 64-bit ALU: ADD64, SUB64, MOV64, LOAD_IMM64, MUL64, DIV64, AND64, OR64, XOR64, NOT64, SHL64, SHR64, CMP64, INC64, DEC64, MOD64
- ✅ Extended Regs: MOVEX, ADDEX, SUBEX, LOADEX, STOREX, MULEX, DIVEX, CMPEX, PUSHEX, POPEX
- ✅ Modes: MODE32, MODE64, MODECMP
- ✅ SSE2 Float: 26 packed single/double ops (MOVAPS through CMPPD)
- ✅ FPU: 23 floating-point ops (FLD through FUCOMPP)
- ✅ Custom SIMD: VADD, VMUL, VDOT, VMAX, VBROADCAST, VCMPGT, PACKB, UNPACKB
- ✅ Interrupts: INT, IRET, CLI, STI
- ✅ DB, HALT, NOP

**Not Yet Dispatchable** (34 defined opcodes the VM rejects at runtime — see `docs/reference/OPCODE_STATUS.md`):

- ⚠️ AVX packed family (20): VADDPS-class two/three-operand vector ops (0xC0-0xDD range, excluding INT/IRET/custom SIMD)
- ⚠️ MMX family (11): MOVQ, PADDB..PCMPEQD, EMMS (0xE0-0xEA)
- ⚠️ ENTER (0x2E), REP (0x2F), MODEFLAG (0x73)

None are reachable from the Demi language, and native compilation (`-o`) emits real x86 for the corresponding mnemonics. The SETcc, CMOV, BT, and string-op families listed as missing in older documents dispatch since the December 2026 dispatcher consolidation.

---

## 💻 **Programming Examples**

### Assembly Language Programming

```assembly
# hello_world.asm - Complete assembly program
.section .data
    msg: .string "Hello, DemiEngine!\n"

.section .text
.global _start

_start:
    ; Write string to console device (port 1)
    LOAD_IMM R1, msg        ; message address
    OUTSTR R1, 1            ; output string at [R1] to console

    ; Exit cleanly
    HALT
```

### Demi Language (Current)

```demi
// example.dem - Demi language (see examples/demi/)
#include Console = <stdlib.io>;

pub fn main() -> i32 {
    Console.print_int(42);
    Console.print_char(10);   // newline
    return 0;
}
```

The language runs through the VM by default (`-A file.dem`) and compiles to
native x86-64 executables with `-o` (run from the repository root so the
dev-tree stdlib resolves). An interactive REPL is available with `-i`.
`sys.*` and `array.*` intrinsics (`sys.alloc`, `sys.time_ms`, `sys.random`,
`array.new/get/set/len`) need no include; everything else comes from the
stdlib via `#include`. See `docs/development/DEMI_LANGUAGE_ARCHITECTURE.md`
for the design.

---

## 🔧 **Development**

### Building from Source

```bash
# Default build (debug binary with debug symbols)
make

# Release build (optimized)
make release

# Clean build artifacts
make clean

# Run static analysis (if cppcheck is installed)
make lint
```

### Project Structure

```
demi/
├── src/                     # Source code
│   ├── engine/              # Virtual machine core
│   │   ├── cpu.cpp          # CPU implementation
│   │   ├── device_manager.* # I/O device system
│   │   └── opcodes/         # Instruction implementations
│   ├── assembler/           # Assembly toolchain
│   │   ├── lexer.cpp        # Token analysis
│   │   ├── parser.cpp       # Syntax parsing
│   │   └── assembler.cpp    # Code generation
│   ├── codegen/             # DASM x86/x64 native code generation
│   ├── language/            # Demi language frontend (lexer, parser, semantic, codegen)
│   ├── debug/               # Logging and error handling
│   └── test/                # C++ unit tests
├── stdlib/                  # Demi standard library (DASM .asm + .demh headers)
├── tests/                   # Assembly test programs (*.test.asm)
├── examples/                # Example programs (x86/, x64/, demi/, embedding/)
├── docs/                    # Documentation
├── bin/                     # Compiled executables
└── build/                   # Build artifacts
```

### Adding New Features

1. **New Instructions**: Add to `src/engine/opcodes/`
2. **New Devices**: Implement `Device` interface in `src/engine/devices/`
3. **Assembly Features**: Extend lexer/parser in `src/assembler/`
4. **Tests**: Add `.test.asm` files to `tests/`

---

## 🌟 **Demi Language Customization (Planned)**

The language works today; the customization layer below is the next flagship feature (see `TODO.md` §11). The `demi.toml` project configuration does **not** exist yet — the block shows the planned design:

### 🎭 **Total Language Customization**

```toml
# demi.toml - Project-specific language configuration
[language]
syntax_profile = "c_like"          # c_like, python_like, rust_like, custom
custom_keywords = ["async", "await", "match"]
operator_overrides = { "??" = "null_coalesce" }
statement_terminators = "optional"  # required, optional, forbidden

[language.features]
memory_management = "automatic"     # automatic, manual, hybrid
null_safety = true                 # Rust-like null safety
pattern_matching = true            # Advanced pattern matching
async_await = true                 # Async/await support

[runtime]
optimization_level = "balanced"    # none, speed, size, balanced
gc_strategy = "generational"       # mark_sweep, generational, incremental
```

### ⚡ **Dual-Mode Execution (Shipped)**

```bash
./bin/demi-engine-debug -A program.dem            # Interpret via the VM (development)
./bin/demi-engine-debug -A program.dem -o program # Native compilation (production)
./bin/demi-engine-debug -i                        # Interactive REPL
```

### 🔧 **What Ships Today**

- **Standard library**: console, file, math, memory, strings, sockets, hashing — real DASM, linked into both VM and native builds
- **Exceptions**: `throw`/`try`/`catch` with landing pads and failsafes
- **Namespaces & classes**: visibility control, `[dynamic]`/`[override]` dispatch, shared-object externs
- **Native compilation**: bytecode → x86-64 ELF, stdlib blob linked in directly

**Planned**: project-specific dialects, `demi.toml` configuration, runtime syntax switching (see `TODO.md` §11).

---

## 🤝 **Contributing**

DemiEngine welcomes contributors at all levels! Whether you're interested in:

### 🎯 **Contribution Areas**

- **🖥️ Systems Programming**: CPU architecture, instruction implementation
- **🔧 Compiler Development**: Code generation, optimization passes
- **🎮 Tooling**: IDE integration, debugging interfaces
- **📚 Documentation**: Tutorials, examples, guides
- **🧪 Testing**: Test coverage, validation frameworks

### 📋 **Getting Started**

1. **Fork** the repository
2. **Read** [CONTRIBUTING.md](CONTRIBUTING.md) for guidelines
3. **Choose** an area from our [roadmap](roadmap.md)
4. **Create** a feature branch
5. **Submit** a pull request

### 🏆 **Why Contribute?**

- ✅ **Custom toolchain end to end**: own assembler, VM, and native code generator (no LLVM backend)
- ✅ **Educational value**: compiler construction from scratch, in a compact C++17 codebase
- ✅ **Open surface**: opcodes, devices, language features, and docs all need hands

---

## 📄 **License**

This project is licensed under the MIT License. See the [LICENSE](LICENSE) file for details.

---

## 🎯 **Project Status Summary**

| Metric                 | Current Status       | Target                |
| ---------------------- | -------------------- | --------------------- |
| **Core Backend**       | ✅ Complete          | ✅ Complete           |
| **Opcode Implementation** | 🚧 222/256 (87%)  | 256/256               |
| **Tests**              | ✅ 0 failing (415 unit + 588 asm) | Full coverage  |
| **Native Codegen**     | ✅ Working (x86/x64 ELF) | Broader coverage  |
| **Demi Language**      | 🚧 Frontend working  | Full language         |
| **AVX/MMX Ops**        | 🔜 Registered, not dispatched | VM dispatch        |

**Current Focus**: Wiring registered-but-unreachable opcode handlers (AVX/MMX/x86 fill-ins) onto the active dispatch path + Demi language expansion (stdlib, more native codegen coverage)

---

_DemiEngine — a virtual machine, assembler, and compiler platform built from scratch._
