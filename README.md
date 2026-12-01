# DemiEngine

[![Build Status](https://github.com/bobrossrtx/demi/actions/workflows/build.yml/badge.svg)](https://github.com/bobrossrtx/demi/actions/workflows/build.yml)
[![License](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
[![Tests Passing](https://img.shields.io/badge/tests-0%20failing-brightgreen.svg)](#testing)

![C++](https://img.shields.io/badge/c++-%2300599C.svg?style=for-the-badge&logo=c%2B%2B&logoColor=white)

## **Revolutionary Virtual Machine & Programming Language Platform**

_Complete custom toolchain for the future Demi programming language - the Vim of programming languages_

**Demi will be the Vim of programming languages** - infinitely customizable, with every aspect configurable to match your exact needs. Just as Vim lets you tailor your editor to perfection, Demi will let you customize syntax, semantics, behavior, and tooling on a per-project basis.

DemiEngine is the foundational backend for **Demi**, a programming language designed for deep customization. With a virtual machine featuring 138 registers, 256 defined opcodes (158 dispatchable at runtime — see `./bin/demi-engine-debug --version` and `docs/reference/OPCODE_STATUS.md`), and a combined suite of 414 unit tests and 569 assembly tests with 0 failures (9 intentionally skipped), DemiEngine provides the infrastructure for a dual-mode execution system: rapid interpretation for development and native compilation for production performance.

---

## 🎯 **Project Vision**

**Current Status:** Core Backend Complete - SIMD Foundation + FPU Arithmetic Implemented

DemiEngine serves as the foundation for the upcoming **Demi programming language**. With the SIMD foundation established and FPU floating-point arithmetic complete (23 instructions), the project now includes a working Demi language frontend (lexer, parser, semantic analysis, native code generation, and a REPL) alongside the assembly toolchain. The future Demi language will feature:

- 🎭 **Total Language Customization**: Project-specific syntax, keywords, and behaviors
- ⚡ **Dual-Mode Execution**: Interpretation for development + Native compilation for production
- 🔧 **Revolutionary Configuration**: `demi.toml` controls every aspect of language behavior
- 🌍 **Project-Specific Dialects**: Different language variants per project without touching core
- 🚀 **Performance**: 10-50x speedups through native x86-64 compilation

### 📈 **Development Roadmap**

| Stage       | Status        | Target  | Description                                  |
| ----------- | ------------- | ------- | -------------------------------------------- |
| **Stage 1** | ✅ Complete   | Q4 2025 | Core VM Backend (opcodes, 138 registers)     |
| **Stage 2** | ✅ Complete   | Q1 2026 | Assembly Language Expansion (SIMD, FPU, SSE) |
| **Stage 3** | ✅ Working    | Q2 2026 | DASM x86/x64 Cross-Assembler + ELF Output    |
| **Stage 4** | 🚧 Ongoing    | Q3 2026 | Demi Language Frontend (high-level syntax)   |
| **Stage 5** | 🔜 Planning   | Q4 2026 | D-ISA Assembler Integration                  |
| **Stage 6** | 🔜 Planning   | Q1 2027 | Custom Linker                                |
| **Stage 7** | 🔜 Planning   | Q2 2027 | Unified `demi` Toolchain                     |
| **Stage 8** | 🔜 Planning   | Q4 2027 | JIT Compilation                              |

---

## 🚀 **Quick Start**

### Prerequisites

```bash
# Required dependencies (fmt is vendored in extern/fmt; the GUI libs are
# only needed if you plan to work on the future debugger UI)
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
Demi Engine - Virtualized Compiler and Assembler

Usage: demi-engine [options] [files...]

General:
  --help                    -h      Shows help information
  --version                 -V      Shows version information

Input/Output:
  --hex                     -H      Path to hex file
  --assembly                -A      Assembly mode: assemble and run .asm file
  --assembly-output         -ao     Output assembled bytecode to file
  --hex-out                 -hxo    Output assembled bytecode as formatted hex bytes
  --compile                 -o      Compile program into a standalone executable
  --assembly-target                 Set assembler output target (demi-bytecode, x86-elf32, x86-elf64)
  --shared                          Generate shared library (.so) instead of executable
  --interactive             -i      Start interactive REPL (Demi language)
  --entry-point             -e      Specify entry point symbol (default: _start)

Architecture:
  --architecture            -arch   Set architecture (x86, x64, auto)
  -x86                              Shortcut for --architecture=x86
  -x64                              Shortcut for --architecture=x64

Memory:
  --memory                  -mem    Set VM memory size (e.g. 1MB, 16M, 512KB, 50%, auto, max; default: 1MB, max 4GB)

Testing:
  --test                    -t      Run built-in unit tests or test specific files (combine with -at to run both)
  --unit-test               -ut     Run built-in unit tests only or specific test by name
  --assembly-test           -at     Run in-assembly tests, unit-test style output (combine with -t to run both)
  --assembly-test-quiet     -atq    Run in-assembly tests in quiet mode
  --test-filter                     Filter test output (all|fails|success)
  --test-select             -ts     Run specific test(s) by name

Debugging:
  --debug                   -d      Enable debug mode
  --debug-level             -dl     Set debug level (trace, detail, info, important, critical, all)
  --debug-verbose           -dv     Enable debug with verbose output (TRACE level)
  --debug-quiet             -dq     Enable debug with minimal output (IMPORTANT level)
  --verbose                 -v      Show informational messages
  --debug-file              -f      Debug file path
  --debug-step              -ds     Run with step-through debugger
  --extended-registers      -er     Show extended register output
  --memdump                 -m      Print memory dump after execution

Sandbox:
  --sandbox                         Enable sandbox mode (restricts file I/O, exec, network)
  --allow-read                      Allow host file reads when sandbox is enabled
  --allow-write                     Allow host file writes when sandbox is enabled
  --allow-exec                      Allow fork+execve when sandbox is enabled
  --vfs-container                   Path to VFS container file
```

Run `./bin/demi-engine-debug --help` for the complete, current flag list.

**New Features:**

- **Argument Linking**: Combine short flags for faster workflows (e.g., `-atq` = `-at -q`)
- **Enhanced Test Output**: Category grouping, timing information, and performance metrics
- **Unified Test Command**: `--test` now runs both unit and assembly tests
- **Quiet Mode**: Suppresses logs while showing useful results and timing

---

## 🔧 **DASM Cross-Assembler — x86 & x64 Native Output**

> **New in v1.0:** DASM can now target real x86 and x64 processors, not just the Demi VM.

DASM (Demi ASseMbler) preserves its own syntax while emitting native x86/x64 machine code and ELF object files. The same `.asm` source can target the Demi VM, x86-32 Linux ELF, or x86-64 Linux ELF:

```bash
# Target the Demi VM (default)
./bin/demi-engine-debug -A program.asm

# Target x86-32 native code → linkable .o file
./bin/demi-engine-debug -A program.asm --assembly-target x86-elf32 -o program.o
ld -m elf_i386 -o program program.o

# Target x86-64 native code
./bin/demi-engine-debug -A program.asm --assembly-target x86-elf64 -o program.o
```

### Instruction Coverage (x86-32)

**23 instructions** with comprehensive operand forms — enough for all examples from *Programming from the Ground Up*:

| Category | Instructions |
|---|---|
| Data movement | MOV (reg, imm, mem, symbol, indexed) |
| Stack | PUSH, POP |
| Arithmetic | ADD, SUB, INC, DEC, NEG |
| Logic | AND, OR, XOR, NOT |
| Comparison | CMP, TEST |
| Shift | SHL, SHR (imm8 and ECX/CL) |
| Address | LEA (base+disp, indexed, symbol) |
| Control flow | CALL, JMP, Jcc (12 conditions), RET |
| System | INT, NOP |

**Operand forms:** reg-reg, reg-imm, [base+disp], [base+idx*scale+disp], [idx*scale+disp], [symbol±disp], mem→reg, reg→mem, mem+imm, register-indirect CALL/JMP, PC-relative branches.

**x86-64 backend:** Full instruction parity with REX.W prefix support.

### ELF Output

- **ELF32**: `.text`, `.data`, `.rodata`, `.bss` sections with `R_386_32` / `R_386_PC32` relocations
- **ELF64**: Same sections with `RELA` relocations (`R_X86_64_64`, `R_X86_64_PC32`, `R_X86_64_32`)
- **Verified**: hello world and sum_to_n functions assemble → link with GCC → run correctly

### ABI-Aware Lowering

Use `.function` to declare a function — prologue (`PUSH EBP; MOV EBP,ESP`) and epilogue (`LEAVE`) are auto-emitted:

```asm
.function sum_to_n
sum_to_n:
    MOV ECX, [EBP+8]     ; parameter access
    MOV EAX, 0
loop:
    CMP ECX, 0
    JLE done
    ADD EAX, ECX
    DEC ECX
    JMP loop
done:
    RET                  ; LEAVE auto-inserted
```

### Preprocessor

`.include`, `.define`, `.undef`, `.ifdef`/`.ifndef`/`.elif`/`.else`/`.endif`, `.rept`/`.endr`

### Data Directives

DB, `.dw`, `.dd`, `.dq`, `.string`/`.asciz`, `.resb`/`.zero`/`.bss`, `.align`

---

## ⭐ **Key Features**

### 🖥️ **Advanced Virtual Machine**

- **138-Register Architecture**: Comprehensive register set with x86-64 style registers
- **Opcode Instruction Set**: Arithmetic, logic, memory, I/O, control flow, SIMD, SSE, FPU, and 64-bit extensions (256 defined, 158 dispatchable; see `--version`)
- **Custom SIMD Operations**: 8 fundamental vector instructions for parallel computation (VADD, VMUL, VDOT, VMAX, etc.)
- **SSE/SSE2 Operations**: 26 packed single/double floating-point operations (MOVAPS-CMPPD)
- **FPU Arithmetic Operations**: 23 floating-point instructions (FADD, FSIN, FSQRT, etc.) with full mathematical support
- **64-bit Extensions**: 16 extended-width ALU and logic operations (ADD64-MOD64)
- **Dynamic Memory System**: 1MB default in the VM, up to 4GB per process (64-bit addressing); configurable via `--memory`
- **Device I/O System**: Modular devices (console, counter, serial port, file storage, RAM disk, timer) with port-based communication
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
- **Cross-Platform**: Linux CI-verified; Windows cross-compile supported through the Makefile (`PLATFORM=windows`)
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
| **CPU Engine**      | ✅ Complete | 138 registers, 256 defined opcodes (158 dispatchable) |
| **Memory System**   | ✅ Complete | 1MB default, up to 4GB per process (64-bit addressing) |
| **Device Manager**  | ✅ Complete | Console, Counter, Serial, File, RAM Disk, Timer  |
| **Assembly Tools**  | ✅ Complete | Full lexer → parser → assembler pipeline         |
| **Native Codegen**  | ✅ Working  | x86/x64 ELF output through DASM                  |
| **Demi Frontend**   | 🚧 Ongoing  | REPL and native compilation working; evolving    |
| **Test Framework**  | ✅ Complete | Unit tests plus in-assembly test suite           |

---

## 🧪 **Testing**

DemiEngine maintains exceptional quality through comprehensive testing with **99.7% test coverage**:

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
- `--quiet` / `-q` - Suppress logs, show only results and timing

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

# Category-specific test directories
tests/           # Core test files (arithmetic, memory, stack, ...)
tests/opcodes/   # Per-opcode instruction tests
tests/directives/ # Assembler directive tests
examples/        # Sample programs and learning examples
benchmarks/      # Performance testing and stress tests
```

### Current Capabilities and Limitations

**Fully Implemented** (158 dispatchable opcodes per `--version`):

- ✅ Core arithmetic: ADD, SUB, MUL, DIV, INC, DEC, MOD
- ✅ Bitwise logic: AND, OR, XOR, NOT, SHL, SHR
- ✅ Control flow: JMP, JZ, JNZ, JS, JNS, JC, JNC, JO, JNO, JG, JL, JGE, JLE
- ✅ Memory: LOAD, STORE, LEA, SWAP, MOV, LOADR, STORER
- ✅ Stack: PUSH, POP, PUSH_FLAG, POP_FLAG, PUSH_ARG, POP_ARG, CALL, RET
- ✅ I/O: IN, OUT, INB, OUTB, INW, OUTW, INL, OUTL, INSTR, OUTSTR
- ✅ 64-bit ALU: ADD64, SUB64, MOV64, LOAD_IMM64, MUL64, DIV64, AND64, OR64, XOR64, NOT64, SHL64, SHR64, CMP64, INC64, DEC64, MOD64
- ✅ Extended Regs: MOVEX, ADDEX, SUBEX, LOADEX, STOREX
- ✅ Modes: MODE32, MODE64, MODECMP
- ✅ SSE2 Float: 26 packed single/double ops (MOVAPS through CMPPD)
- ✅ FPU: 23 floating-point ops (FLD through FUCOMPP)
- ✅ Custom SIMD: VADD, VMUL, VDOT, VMAX, VBROADCAST, VCMPGT, PACKB, UNPACKB
- ✅ Interrupts: INT, IRET, CLI, STI
- ✅ DB, HALT, NOP

**Not Yet Dispatchable** (98 defined opcodes the VM rejects at runtime):

- ⚠️ All AVX (0xC0-0xDF range) and MMX (0xE0-0xEA) ops — handlers registered, dispatcher unreachable
- ⚠️ Extended register MULEX, DIVEX, CMPEX, PUSHEX, POPEX
- ⚠️ MODEFLAG (0x73)
- ⚠️ x86 fill-ins the assembler accepts but the VM rejects: BT family, CMPXCHG, XADD, SAL/SAR, SBB, IDIV/IMUL, MOVSX/MOVZX, XCHG, BSWAP, CMOV family, string ops, SETcc — native compilation (`-o`) supports these

---

## 💻 **Programming Examples**

### Assembly Language Programming

```assembly
# hello_world.asm - Complete assembly program
.section .data
    msg: .string "Hello, DemiEngine!\n"
    msg_len = 19

.section .text
.global _start

_start:
    # Write string to console device (port 1)
    LOAD_IMM R1, msg        # message address
    OUTSTR R1, 1            # output string at [R1] to console

    # Exit cleanly
    HALT
```

### Demi Language (Current)

```demi
// example.dem - Demi language (see examples/demi/)
pub fn main() -> i32 {
    console.print_i32(42);
    return 0;
}
```

The language runs through the VM by default (`-A file.dem`) and compiles to
native x86-64 executables with `-o`. An interactive REPL is available with
`-i`. See `docs/development/DEMI_LANGUAGE_ARCHITECTURE.md` for the design.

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
│   ├── language/            # Demi language frontend (lexer, parser, codegen)
│   ├── debug/               # Logging and error handling
│   └── test/                # C++ unit tests
├── stdlib/                  # Demi standard library (.dem sources)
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

## 🌟 **Future Demi Language**

DemiEngine is preparing for the revolutionary **Demi programming language** with unprecedented customization capabilities:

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

### ⚡ **Dual-Mode Execution**

```bash
# Current demi-engine-debug interface
./bin/demi-engine-debug -A program.dem            # Interpret via the VM (development)
./bin/demi-engine-debug -A program.dem -o program # Native compilation (production)
./bin/demi-engine-debug -i                        # Interactive REPL
```

### 🔧 **Revolutionary Capabilities**

- **Project-Specific Dialects**: Different language variants per project
- **Custom Standard Libraries**: Replace or extend built-in functionality
- **Runtime Syntax Switching**: Apply configuration dynamically
- **Native Performance**: 10-50x speedups through x86-64 compilation
- **Configuration-Driven Development**: Every aspect controlled by `demi.toml`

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

- ✅ **100% Custom Implementation**: No LLVM or GCC dependencies
- ✅ **Educational Value**: Learn compiler construction from scratch
- ✅ **Modern Architecture**: Built with contemporary best practices
- ✅ **Growing Community**: Be part of building something revolutionary
- ✅ **Real Impact**: Create a production-ready language platform

---

## 📄 **License**

This project is licensed under the MIT License. See the [LICENSE](LICENSE) file for details.

---

## 🎯 **Project Status Summary**

| Metric                 | Current Status       | Target                |
| ---------------------- | -------------------- | --------------------- |
| **Core Backend**       | ✅ Complete          | ✅ Complete           |
| **Opcode Implementation** | 🚧 158/256 (62%)  | 256/256               |
| **Tests**              | ✅ 0 failing         | Full coverage         |
| **Native Codegen**     | ✅ Working (x86/x64 ELF) | Broader coverage  |
| **Demi Language**      | 🚧 Frontend working  | Full language         |
| **AVX/MMX Ops**        | 🔜 Registered, not dispatched | VM dispatch        |

**Current Focus**: Wiring registered-but-unreachable opcode handlers (AVX/MMX/x86 fill-ins) onto the active dispatch path + Demi language expansion (stdlib, more native codegen coverage)

---

_Join us in building the future of customizable programming languages with DemiEngine! 🚀_
