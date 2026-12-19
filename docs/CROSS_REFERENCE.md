# Documentation Cross-Reference & Verification

This document tracks the relationship between documentation and the codebase, ensuring that documented features, opcodes, and APIs exist in the source code.

## Legend

- ✅ **Verified**: Symbol/Feature found in codebase.
- ⚠️ **Discrepancy**: Documentation differs from code (Fixed).
- ❌ **Missing**: Documented feature not found in code.

## Cross-Reference Table

| Document                                            | Section/Feature    | Code Location                            | Status      | Notes                                                                            |
| --------------------------------------------------- | ------------------ | ---------------------------------------- | ----------- | -------------------------------------------------------------------------------- |
| `docs/reference/QUICK_REFERENCE.md`                 | Opcode Hex Codes   | `src/isa/opcodes.hpp` (single ISA table)  | ✅ Verified | Fixed discrepancies in hex codes (MUL, DIV, Jumps, etc.) to match code.          |
| `docs/testing/TEST_FLAGS.md`                        | CLI Flags          | `src/main.cpp`                           | ✅ Verified | Removed non-existent `-it` flag. Fixed formatting.                               |
| `docs/codebase/API_REFERENCE.md`                    | CPU Class Methods  | `src/engine/cpu.hpp`                     | ✅ Verified | Updated methods (`read_mem32`, `write_mem32`) and `Register` enum to match code. |
| `docs/reference/SIMD_REFERENCE.md`                  | Register Mapping   | `src/engine/cpu_registers.hpp`           | ✅ Verified | Fixed XMM register mapping (XMM0=R96).                                           |
| `docs/reference/FPU_REFERENCE.md`                   | Instruction Format | `src/assembler/assembler.cpp`            | ✅ Verified | Corrected bytecode format description.                                           |
| `docs/development/FUTURE_OPCODES.md`                | FPU/SIMD Status    | `src/isa/opcodes.hpp` + `docs/reference/OPCODE_STATUS.md` | ✅ Verified | Corrected FPU hex codes and updated SIMD implementation status.                  |
| `docs/usage/FEATURES.md`                            | FPU/SIMD Features  | `src/isa/opcodes.hpp` + `docs/reference/OPCODE_STATUS.md` | ✅ Verified | Verified FPU and SIMD feature descriptions and opcode lists.                     |
| `docs/usage/TROUBLESHOOTING.md`                     | Error Codes        | `src/debug/error_handler.hpp`            | ✅ Verified | Verified error codes match `ErrorCode` enum.                                     |
| `docs/development/ERROR_HANDLING_IMPLEMENTATION.md` | Error/Debug System | `src/debug/error_handler.hpp`            | ✅ Verified | Verified error codes and debug categories.                                       |
| `docs/archive/development/IMPLEMENTATION_STATUS.md` | Opcode Status      | `docs/reference/OPCODE_STATUS.md`         | ✅ Verified | Historical snapshot (Nov 2025); archive. Opcode lists superseded by OPCODE_STATUS. |
| `docs/reference/SIMD_COMPARISON.md`                 | SIMD Opcodes       | `src/isa/opcodes.hpp`                     | ✅ Verified | Matches implemented opcodes.                                                     |
| `docs/DOCUMENTATION_INDEX.md`                       | Structure          | File System                              | ✅ Verified | Verified links and file structure.                                               |
| `docs/reference/OPCODE_STATUS.md`                   | Dispatchable count | Runtime census (all 256 byte values)     | ✅ Verified | 2026-12-10: 222 dispatchable measured (static table analysis + live byte census agree); `--version` + `config.hpp` aligned.       |
| `docs/usage/FEATURES.md`                            | Memory limits      | `src/config.hpp`                         | ✅ Verified | 2026-12-01: max is 4 GB (`DEMI_MAX_MEMORY_SIZE`), not 64 MB.                     |
| `docs/codebase/modules/debug.md`                    | GUI debugger       | `src/debug/`                             | ✅ Verified | 2026-12-01: GUI removed; step debugger documented instead.                       |
| `stdlib/README.md`                                  | Module table       | `stdlib/**/*.demh`                       | ✅ Verified | 2026-12-01: table matched to shipped headers (io.file, slice, math, crypto).     |
| `docs/development/WINDOWS_PLATFORM_PLAN.md`         | Stdlib loader / EXTCALL | `src/language/codegen/library_manager.cpp` + `stdlib_loader.cpp` | ✅ Verified | 2026-12-19: manifest roots (`;`/`:` split, `./stdlib`, `~/.local`, `%LOCALAPPDATA%\Demi`), `.dll` preferred over stale `.so` on Windows, ABI-block stdout emitter; gated by `language_stdlib_vm_end_to_end`. |
| `docs/reference/OPCODE_STATUS.md`                   | I/O + PUSH/POP semantics | `src/engine/opcodes/opcodes_consolidated.cpp` + `src/codegen/disa_compiler.cpp` | ✅ Verified | 2026-12-19: IN* handlers write the live register file (was: legacy shadow, values vanished); OUTW/OUTL read live regs. Native: non-console I/O ports follow the VM unattached-port contract (read 0 / write ignored; was int3 SIGTRAP); x64 PUSH/POP move 32-bit values through VM memory with SP in R4's slot. Pinned by `io_port_register_semantics` and `examples/x64/io/unattached_ports.asm`. |
| `docs/codebase/SYSCALLS_IMPLEMENTATION.md`          | sys_creat support   | `src/engine/cpu.cpp` (SYS_CREAT case) + `sandbox_policy.hpp` | ✅ Verified | 2026-12-19: syscall 8 mapped and handled (was enum-only, -ENOSYS); vdisk-jail + host-fd posture matches MKDIR/RMDIR; UCRT mode translation; vdisk synthetic-fd ids recycled lowest-free. Pinned by `syscall_creat`. |
| `docs/reference/FPU_REFERENCE.md`                   | FPU constant loads  | `src/assembler/lexer.cpp` + `assembler.cpp` (enc_fpu_const) + `src/codegen/disa_compiler.cpp` (FIST/FISTP truncation bracket, LOADEX/STOREX) | ✅ Verified | 2026-12-19: float literals (`FLD 3.5`) and FLDZ/FLD1/FLDPI lower to the FLD-imm64 form (0xA0 0x02 + IEEE-754 double; ISA table full, no new opcodes); FISTP truncates toward zero on both targets (native saves/sets/restores x87 RC); LOADEX/STOREX natively honor their imm64 address (was: byte access at [rsi+0]). Pinned by `assembler_fpu_constant_loads` and `examples/x64/fpu/constants.asm`. |
| `docs/reference/OPCODE_STATUS.md`                   | DASM Stage 2 encoders + PUSH_ARG/POP_ARG VM fix | `src/assembler/assembler.cpp` + `lexer.cpp`, `src/engine/opcodes/opcodes_consolidated.cpp` | ✅ Verified | 2026-12-19: the 4 routable mnemonics that lacked encoders now assemble (PUSH_ARG 0x1C/POP_ARG 0x1D 2 bytes, WIDE 0xDF 1 byte, LEA_RODATA 0xDE 6 bytes; pass-1 sizes match); the 32 remaining gaps are unroutable-by-design (no dispatch case; validator rejects reachable bytes). VM fix: handle_push_arg/handle_pop_arg set PC = pc+2 explicitly (fetch_operand's half-advance mis-decoded the following stream) and use the live register file, not the 8-entry legacy shadow. Pinned by `assembler_stage2_mnemonics` and `examples/x64/features/stage2_ops.asm`. |

## Verification Process

1. **Source of Truth Identification**: Identify the C++ files that define the actual behavior (opcodes: `src/isa/opcodes.hpp` + the dispatch chain in `opcode_dispatcher_inlined.cpp` / `opcodes_consolidated.cpp`; CLI flags: `src/main.cpp`).
2. **Cross-Check**: Compared documentation claims against the source code.
3. **Correction**: Updated documentation where discrepancies were found.
4. **Verification**: Re-checked to ensure accuracy.
