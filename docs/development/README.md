# Development & Planning Documentation

This directory contains development plans, roadmaps, and future feature specifications for DemiEngine.

## Contents

### Core Planning Documents

- **[DEMI_LANGUAGE_ARCHITECTURE.md](DEMI_LANGUAGE_ARCHITECTURE.md)** - Design of the working Demi language frontend
- **[STDLIB_ROADMAP.md](STDLIB_ROADMAP.md)** - Standard library architecture and module status
- **[FUTURE_OPCODES.md](FUTURE_OPCODES.md)** - Historical opcode plan (superseded by `docs/reference/OPCODE_STATUS.md`)
- **[DEMI_LANGUAGE_PLAN.md](DEMI_LANGUAGE_PLAN.md)** - Original language specification (historical)
- **[NATIVE_COMPILER_PLAN.md](NATIVE_COMPILER_PLAN.md)** - Native x86-64 code generation plan (largely implemented)

### Implementation Notes

- **[ERROR_HANDLING_IMPLEMENTATION.md](ERROR_HANDLING_IMPLEMENTATION.md)** - Structured error codes and reporting
- **[VERSION_MANAGEMENT.md](VERSION_MANAGEMENT.md)** - Release/changelog tooling
- **[MAKEFILE_FEATURES.md](MAKEFILE_FEATURES.md)** - Build system reference
- **[HEXDUMP_USAGE_GUIDE.md](HEXDUMP_USAGE_GUIDE.md)** - Bytecode hexdump usage

Superseded design notes (register implementation, instruction fusion,
system-call plans, VM performance analysis) moved to
[../archive/development/](../archive/development/).

### Historical Documents

Session records and status snapshots live in this directory with a
"Historical document" banner: `DEVELOPMENT_PLAN_UPDATE.md`,
`IMPLEMENTATION_STATUS.md`, `SESSION_SUMMARY_TEST_DEVELOPMENT.md`,
`COMMIT_SUMMARY.md`, `VM_PERFORMANCE_ANALYSIS.md`, and others.

## Development Phases

### Current Phase: Demi language expansion

**Status**: Active  
**Focus**: Stdlib, exceptions, classes/namespaces, and native codegen coverage
on top of the working language frontend  
**Primary Documents**: [DEMI_LANGUAGE_ARCHITECTURE.md](DEMI_LANGUAGE_ARCHITECTURE.md),
[STDLIB_ROADMAP.md](STDLIB_ROADMAP.md)

### Completed Stages

1. Core VM backend (opcodes, registers, devices)
2. Assembly language expansion (SIMD, FPU, SSE)
3. DASM x86/x64 cross-assembler with ELF output
4. Native code generation (VM bytecode → x86-64 executables)
5. Demi language frontend: native compilation (`-o`; the REPL (`-i`) is unavailable in v0.1.0)

### Remaining

- Wiring registered-but-unreachable opcode handlers onto the dispatch path
  (AVX, MMX, x86 fill-ins — see `docs/reference/OPCODE_STATUS.md`)
- demi.toml project configuration (the flagship customization feature)
- Custom linker and unified `demi` toolchain (see `roadmap.md`)

## Related Documentation

- **Main Roadmap**: `/roadmap.md` (project root)
- **Quick Reference**: `/docs/reference/QUICK_REFERENCE.md`
- **Codebase Documentation**: `/docs/codebase/`
- **Testing Documentation**: `/docs/testing/`

## Contributing

See `/CONTRIBUTING.md` for development guidelines and contribution process.
