# Demi

[![Build Status](https://github.com/bobrossrtx/demi/actions/workflows/build.yml/badge.svg)](https://github.com/bobrossrtx/demi/actions/workflows/build.yml)
[![License](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
[![Tests Passing](https://img.shields.io/badge/tests-0%20failing-brightgreen.svg)](#testing)

![C++](https://img.shields.io/badge/c%2B%2B-%2300599C.svg?style=for-the-badge&logo=c%2B%2B&logoColor=white)

A virtual machine, assembler, and native compiler platform for the **Demi** programming language - a complete custom toolchain built from scratch (no LLVM backend).

One toolchain binary runs Demi programs two ways: interpreted on a VM with 138 registers for development, or compiled to standalone x86-64 ELF executables for production. Both modes are fed by the same language frontend, assembler, and a self-hosted standard library written in Demi's own assembly.

## Measured performance

<!-- benchmarks:generated:start -->
Native compilation runs the same Demi source **350-693x faster than the VM** and within **5.93-97.91x of gcc -O2** on identical algorithms (floor-corrected kernel times; 6 of 8 kernels above the floor gate). Output is verified identical across VM, native, and a C baseline for every kernel - `benchmarks/run_comparison.py` fails the run on any mismatch.

| kernel | VM | native | C (gcc -O2) | VM/native | native/C |
|---|---:|---:|---:|---:|---:|
| alg_fib_rec | 1861.41 ms | 5.31 ms | 0.23 ms | 350.5x | 23.55x |
| alg_matrix | 844.03 ms | 2.37 ms | 0.02 ms | 356.8x | 97.91x |
| alg_mandel_int | 2124.17 ms | 3.06 ms | 0.42 ms | 693.0x | 7.33x |
| alg_sort_bubble | 1442.80 ms | 4.36 ms | 0.00 ms | 331.3x | 1035.56x \* |
| alg_primes | 1177.82 ms | 2.98 ms | 0.50 ms | 394.9x | 5.93x |
| alg_collatz | 2477.53 ms | 6.99 ms | 0.94 ms | 354.6x | 7.46x |
| lang_while | 1530.34 ms | 2.81 ms | 0.00 ms | 544.4x | n/a \* |
| lang_calls | 2216.23 ms | 5.90 ms | 0.07 ms | 375.8x | 86.28x |

\* floor-gated: whole-process time within 5x of the toolchain's empty-binary startup; the ratio is not provable at this kernel size.

Measured 2026-12-11 on Intel(R) Core(TM) i7-8700 CPU @ 3.20GHz, gcc 13.3.0, median of 7 timed runs per binary; whole-process times minus each toolchain's empty-binary floor (C 0.484 ms, Demi native 0.51 ms). VM times are measured in-process by the release engine's -bd executor (demi-engine-release). Methodology and reproducible results: [benchmarks/README.md](benchmarks/README.md).
<!-- benchmarks:generated:end -->

## Quick Start

Install with one command (builds from source into your home directory,
no root required):

Linux x86-64:

```bash
curl -fsSL https://raw.githubusercontent.com/bobrossrtx/demi/main/install.sh | sh
```

Windows (PowerShell, installs to `%LOCALAPPDATA%\Demi`):

```powershell
irm https://raw.githubusercontent.com/bobrossrtx/demi/main/install.ps1 | iex
```

Then:

```bash
demi -A hello.asm                          # run on the VM
demi -A hello.dem -o hello && ./hello      # compile to a native executable
```

Or build manually:

```bash
# Linux (build-essential + libx11-dev required; fmt is fetched on first build)
sudo apt install build-essential libx11-dev

# Windows (MSYS2 UCRT64 shell; the Makefile auto-detects the OS, no X11 needed)
pacman -S mingw-w64-ucrt-x86_64-gcc make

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
- **Test + benchmark harness**: 453 unit tests, 588 assembly tests, 132 asm benchmarks, 24 Demi kernel benchmarks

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
| **Tests** | 453 unit + 588 assembly, 0 failing (17 skip without `--sandbox`) |
| **Platform** | Linux/x86-64 primary, CI-verified; Windows x86-64 supported via MSYS2/MinGW-w64 (VM, assembler, language frontend, unit/assembly tests, native ELF cross-compilation) |
| **Linux-only surfaces** | the stdlib X11/gfx module (excluded from Windows `.dll` builds), the gfx/X11 device, `tests/regression_*.sh`, `install.sh` (Windows uses `install.ps1`) |
| **Known gaps** | try/catch is VM-only (native compiles it to a graceful trap); debug directives misfire in VM mode pending an opcode migration; no JIT or custom linker yet ([roadmap](roadmap.md)) |

## Contributing

Read [CONTRIBUTING.md](CONTRIBUTING.md), pick something from the [roadmap](roadmap.md), and open a pull request. Good first surfaces: the stdlib namespaces (`stdlib/src/`), assembly tests, and documentation.

## License

MIT - see [LICENSE](LICENSE).
