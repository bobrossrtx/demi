# DemiEngine Documentation

## Quick Navigation

| Category | Document | Description |
|----------|----------|-------------|
| **Getting Started** | [Main README](../README.md) | Project overview and quick start |
| | [Quick Reference](reference/QUICK_REFERENCE.md) | Fast command and instruction lookup |
| | [Usage Guide](usage/README.md) | Programming guide and tutorials |
| | [DASM Assembler](usage/DASM.md) | x86/x64 native output, operand forms, directives |
| **Development** | [Roadmap](../roadmap.md) | Development roadmap |
| | [Future Opcodes](development/FUTURE_OPCODES.md) | Planned opcodes |
| | [Demi Language Plan](development/DEMI_LANGUAGE_PLAN.md) | High-level language spec |
| | [Native Compiler Plan](development/NATIVE_COMPILER_PLAN.md) | x86-64 code generation |
| **Testing** | [Test Framework Design](testing/TEST_FRAMEWORK_DESIGN.md) | Testing architecture |
| | [Test Quick Reference](testing/TEST_QUICK_REFERENCE.md) | Running and writing tests |
| | [Test Flags](testing/TEST_FLAGS.md) | CPU flags testing |
| **Codebase** | [Architecture](codebase/README.md) | Core system design |
| | [API Reference](codebase/API_REFERENCE.md) | API documentation |
| | [CPU Module](codebase/modules/cpu.md) | CPU implementation |
| | [Assembler Module](codebase/modules/assembler.md) | Assembler architecture |
| | [Device Manager](codebase/modules/device_manager.md) | Device I/O system |
| **Support** | [Troubleshooting](usage/TROUBLESHOOTING.md) | Common issues and solutions |
| | [Archive](archive/README.md) | Superseded plans and historical records |
| | [Networking](usage/NETWORKING.md) | Socket access from compiled programs |
| | [Real Syscalls](usage/REAL_SYSCALLS.md) | INT 0x80 host syscall bridge |
| | [Syscalls & Interrupts Status](usage/SYSCALLS_AND_INTERRUPTS_STATUS.md) | Syscall/interrupt coverage |
| | [Embedding API](usage/EMBEDDING_API.md) | Hosting the engine in other applications |
| | [Diagnostic Codes](reference/ERROR_CODES.md) | Demi language error/warning codes |
| | [Contributing](../CONTRIBUTING.md) | Development guidelines |

## Directory Structure

```
docs/
├── README.md                    # This file
├── reference/
│   ├── QUICK_REFERENCE.md       # Fast lookup reference
│   ├── FPU_REFERENCE.md         # FPU instruction reference
│   ├── SIMD_REFERENCE.md        # SIMD instruction reference
│   ├── SIMD_COMPARISON.md       # SIMD comparison guide
│   └── OPCODE_STATUS.md         # Opcode implementation status
├── development/
│   ├── FUTURE_OPCODES.md
│   ├── DEMI_LANGUAGE_PLAN.md
│   ├── DEMI_LANGUAGE_ARCHITECTURE.md
│   ├── NATIVE_COMPILER_PLAN.md
│   ├── STDLIB_ROADMAP.md
│   ├── ERROR_HANDLING_IMPLEMENTATION.md
│   ├── MISSING_CURRENTLY.md
│   └── ... (plus banner-marked historical references)
├── testing/
│   ├── TEST_FRAMEWORK_DESIGN.md
│   ├── TEST_QUICK_REFERENCE.md
│   ├── TEST_FLAGS.md
│   └── ...
├── codebase/
│   ├── README.md
│   ├── API_REFERENCE.md
│   └── modules/
│       ├── cpu.md
│       ├── assembler.md
│       ├── device_manager.md
│       └── testing.md
├── usage/
│   ├── README.md
│   ├── FEATURES.md
│   ├── NETWORKING.md
│   ├── REAL_SYSCALLS.md
│   ├── EMBEDDING_API.md
│   └── TROUBLESHOOTING.md
└── archive/
    ├── development/              # superseded plans and session records
    ├── testing/                  # historical test-status reports
    └── ... (other historical docs)
```

## Task-Based Guides

**Learn DemiEngine**: [Main README](../README.md) → [Quick Reference](reference/QUICK_REFERENCE.md) → [Usage Guide](usage/README.md) → [Examples](../examples/README.md)

**Write Assembly**: [Usage Guide](usage/README.md) → [Quick Reference](reference/QUICK_REFERENCE.md) → [Example Programs](../examples/README.md) → [Test Programs](../tests/)

**Understand the Codebase**: [Architecture Overview](codebase/README.md) → [API Reference](codebase/API_REFERENCE.md) → [Module Docs](codebase/modules/)

**Write Tests**: [Test Framework Design](testing/TEST_FRAMEWORK_DESIGN.md) → [Test Quick Reference](testing/TEST_QUICK_REFERENCE.md) → [Test Flags](testing/TEST_FLAGS.md)

**Future Plans**: [Roadmap](../roadmap.md) → [Future Opcodes](development/FUTURE_OPCODES.md) → [Demi Language Plan](development/DEMI_LANGUAGE_PLAN.md) → [Native Compiler](development/NATIVE_COMPILER_PLAN.md)

> **About `docs/development/`**: many documents there are point-in-time
> session records with a "Historical document" banner at the top. They are
> kept as design history and are not maintained - check the banner before
> trusting a number in one. The maintained sources for current facts are
> [OPCODE_STATUS.md](reference/OPCODE_STATUS.md), [QUICK_REFERENCE.md](reference/QUICK_REFERENCE.md),
> the test runners (`-t`, `-at`), and the main [README](../README.md).

**Troubleshoot**: [Troubleshooting Guide](usage/TROUBLESHOOTING.md) → [Test Status](testing/TEST_FRAMEWORK_STATUS.md)

**Contribute**: [Contributing Guide](../CONTRIBUTING.md) → [Architecture Overview](codebase/README.md) → [Test Framework](testing/TEST_FRAMEWORK_DESIGN.md)

## Current Status

**Phase**: Native code generation and language frontend
**Test results**: Run `./bin/demi-engine-debug -t` (unit) and `./bin/demi-engine-debug -at` (assembly) for current counts; both report 0 failures

- Backend: 138 registers, 222 dispatchable opcodes (256 defined), SSE, FPU, and custom SIMD dispatched; AVX-packed and MMX families defined but not yet dispatched
- Native codegen: x86/x64 ELF output functional for arithmetic, control flow, memory, INT 0x80 I/O bridging, and x87 FPU operations
- Demi language: Frontend working (native compilation; the interactive REPL is unavailable in v0.1.0), under active development

## External Resources

- Repository: https://github.com/bobrossrtx/demi
- Issues: https://github.com/bobrossrtx/demi/issues
- License: MIT

---
Last updated: December 2026
