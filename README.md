# DemiEngine

[![Build Status](https://github.com/bobrossrtx/demi/actions/workflows/build.yml/badge.svg)](https://github.com/bobrossrtx/demi/actions/workflows/build.yml)
[![License](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
[![Tests Passing](https://img.shields.io/badge/tests-0%20failing-brightgreen.svg)](#testing)

![C++](https://img.shields.io/badge/c%2B%2B-%2300599C.svg?style=for-the-badge&logo=c%2B%2B&logoColor=white)

A virtual machine, assembler, and native compiler platform for the **Demi** programming language - a complete custom toolchain built from scratch (no LLVM backend).

One toolchain binary runs Demi programs two ways: interpreted on a VM with 138 registers for development, or compiled to standalone x86-64 ELF executables for production. Both modes are fed by the same language frontend, assembler, and a self-hosted standard library written in Demi's own assembly.

## Measured performance

Native compilation runs the same Demi source **156-2164x faster than the VM** and within **1.07-2.4x of gcc -O2** on identical algorithms. Output is verified identical across VM, native, and a C baseline for every kernel - `benchmarks/run_comparison.py` fails the run on any mismatch.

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

Intel i7-8700, gcc 13.3. Methodology and reproducible results: [benchmarks/README.md](benchmarks/README.md).

## Quick Start

```bash
# Build (only build-essential required; fmt is fetched on first build)
sudo apt install build-essential
git clone https://github.com/bobrossrtx/demi.git
cd demi
make

# Run the test suite
make test

# Assemble and run a program
./bin/demi-engine-debug -A examples/x64/syscalls/hello_world.asm

# Compile a Demi program to a standalone native executable
./bin/demi-engine-debug -A examples/demi/fib.dem -o fib
./fib
```

### A taste of the language

```demi
// fib.dem
#include Console = <stdlib.io>;

fn fib(n: i32) -> i32 {
    if n <= 1 {
        return n;
    }
    return fib(n - 1) + fib(n - 2);
}

pub fn main() -> i32 {
    Console.print_int(fib(20));
    Console.print_i32(10);
    return 0;
}
```

Run it in the VM with `-A` or compile it natively with `-o`. `sys.*` and `array.*` intrinsics need no include; everything else comes from the stdlib via `#include` (console, file, fs, math, memory, text, net, crypto, gfx).

## What's inside

- **Virtual machine**: 138 registers, 256 defined opcodes (222 dispatchable - see `--version` and [OPCODE_STATUS.md](docs/reference/OPCODE_STATUS.md)), device I/O system, sandbox with VFS jail and virtual disk
- **Demi language frontend**: lexer, parser, semantic analysis, codegen, exceptions (`throw`/`try`/`catch`), namespaces and classes (the interactive REPL is unavailable in v0.1.0)
- **DASM cross-assembler**: one `.asm` source targets VM bytecode, x86-32 ELF, or x86-64 ELF - with DWARF debug info ([details](docs/usage/DASM.md))
- **Native codegen**: bytecode to standalone x86-64 ELF with the stdlib linked in directly
- **Standard library**: 8 namespaces (io, fs, math, memory, text, net, crypto, gfx), written in Demi's own assembly
- **Embedding C API**: versioned, opaque-handle API over the engine ([docs](docs/usage/EMBEDDING_API.md), 7 examples in `examples/embedding/`)
- **Test + benchmark harness**: 415 unit tests, 588 assembly tests, 132 asm benchmarks, 24 Demi kernel benchmarks

## Documentation

| | |
|---|---|
| [Usage Guide](docs/usage/README.md) | Programming guide, CLI flags, hex and assembly |
| [DASM Assembler](docs/usage/DASM.md) | x86/x64 native output, operand forms, directives |
| [Quick Reference](docs/reference/QUICK_REFERENCE.md) | VM instruction set reference |
| [Opcode Status](docs/reference/OPCODE_STATUS.md) | Dispatch status for all 256 opcodes |
| [Features](docs/usage/FEATURES.md) | Complete feature documentation |
| [Troubleshooting](docs/usage/TROUBLESHOOTING.md) | Common issues |
| [Embedding API](docs/usage/EMBEDDING_API.md) | Hosting the engine in C/C++ |
| [Roadmap](roadmap.md) | Development plan and vision |
| [Documentation Hub](docs/README.md) | Full documentation index |

## Status

| | |
|---|---|
| **Opcodes** | 222/256 dispatchable - the 34 remaining are the AVX-packed and MMX families plus ENTER/REP/MODEFLAG ([details](docs/reference/OPCODE_STATUS.md)) |
| **Tests** | 415 unit + 588 assembly, 0 failing (17 skip without `--sandbox`) |
| **Platform** | Linux/x86-64 primary, CI-verified; mingw toggle exists but is not CI-exercised |
| **Known gaps** | try/catch is VM-only (native compiles it to a graceful trap); debug directives misfire in VM mode pending an opcode migration; no JIT or custom linker yet ([roadmap](roadmap.md)) |

## Contributing

Read [CONTRIBUTING.md](CONTRIBUTING.md), pick something from the [roadmap](roadmap.md), and open a pull request. Good first surfaces: the stdlib namespaces (`stdlib/src/`), assembly tests, and documentation.

## License

MIT - see [LICENSE](LICENSE).
