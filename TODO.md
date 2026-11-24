# DEMI — Master Todolist

> Consolidated from: roadmap.md, docs/development/*, docs/reference/OPCODE_STATUS.md,
> docs/PROMOTION_PLAN.md, notes/*, scratch/FRAME_MODEL_NOTES.md, session library,
> inline code TODOs, and security-remediation commit messages.
> Status markers: 🔴 LIVE BUG · 🟠 TODO · 🟡 PARTIAL · 🔵 BACKLOG · ⚪ STALE DOC (verify/clean up)
> Last audited: 2026-11-22

---

## 0. IMMEDIATE: Uncommitted work + hygiene ⚠️ WORKING TREE IS DIRTY (78 files)

- [ ] 🔴 **Commit or stash the stdlib conversion work** — 78 modified/untracked files from
      session 0024 (stdlib DASM multi-module, .demh headers, stdlib_loader, benchmark
      executor, all examples converted). Nothing is committed yet.
- [ ] 🔴 **Debug leftovers before release** (from session 0024 notes):
  - [ ] Temp .o retention for `--shared` still uncommented in `src/main.cpp` (debug)
  - [ ] `DEMI_EXT_DEBUG` eprintln traces still in `src/engine/cpu.cpp` — remove both
- [ ] 🟠 Root junk to gitignore or remove: `demi` (40MB binary), `stdlib.so`,
      `stdlib.so.dasm.o`, `test` (ELF binary at root), `scratch/` trace files,
      `graphify-out/`, `virtual_storage/`
- [ ] 🟠 `scratch/` cleanup — diag/debug .dem files and trace txt left over

---

## 1. LIVE ENGINE BUGS 🔴 (documented, unresolved)

- [ ] 🔴 **Parser: identifier before `{` in if/while condition → struct-literal path**
  - `if p > q {`, `if m {` fail — parse_struct_literal fires
  - `src/language/parser/parser.cpp:706` — suppress_struct_literal_ only set for
    for-in context (line 573), not if/while conditions
  - Workaround: parenthesize. Source: session 0010, benchmarks
- [ ] 🔴 **Engine: two while loops + later 2-arg call with `let`-variable args corrupts execution**
  - Re-enters main / silent halt. Literal call args OK, single loop OK
  - Suspect: PUSH+PUSH+CALL fusion / CALL-RET frame-pointer handling
  - Source: session 0010 notes — fusion engine + parser struct-literal lookahead
- [ ] 🔴 **Instruction fusion corrupts memory-resident locals (LOAD_IMM+STORE fast path)**
  - Fusion fires on every local init when locals live in memory; same temp register
    reused across the fused pair boundary corrupts slots
  - Blocked the stack-frame locals model twice (fib computed `(fib(n-1)<<8|fib(n-2))`)
  - Fix options from `scratch/FRAME_MODEL_NOTES.md`: (a) disable fusion for locals
    region, (b) LOADR/STORER-only accessors + disable fusion for .dem, (c) fusion
    "don't-touch" address-range check
- [ ] 🔴 **Stack-frame locals model — needs 3rd attempt (recursion support)**
  - Register window model (current): 49 locals max, NO recursion (recursive calls
    clobber caller locals)
  - Frame model reverted twice; SP auto-scaling vs 32-bit SUB/ADD wrap, STACK_LIMIT
    interaction, fusion corruption (above) all documented in `scratch/FRAME_MODEL_NOTES.md`
  - Requirements list in the notes: SP-aware frame arithmetic, STACK_LIMIT decision,
    LOADR/STORER byte-composed accessors, per-invocation frames for recursion
- [ ] 🔴 **VM 32-bit vs native 64-bit MUL/promotion mismatch** (pre-existing)
  - alg_matrix checksum 11868 (VM) vs 11798 (native); lang_struct_field ck differs too
  - Verified identical on HEAD — session 0024 "known pre-existing"
- [ ] 🔴 **LOADR opcode (0x41) stubbed/unimplemented** — commented out in registry,
  stubbed in `opcode_dispatcher_threaded.cpp` (`docs/development/INSTRUCTION_FUSION_IMPLEMENTATION.md:194`)
- [ ] 🟡 **In-assembly test execution incomplete** (`src/test/in_assembly_test_executor.hpp`)
  - `:205` TODO — ASSERT_OUTPUT doesn't capture actual CPU output (always passes)
  - `:260` TODO — statement cloning missing, test body execution errors out
- [ ] 🟡 **Jump handlers: no valid-instruction-start validation on targets**
  - TODOs at `src/engine/opcodes/opcodes_consolidated.cpp:982, 1005` (JNS/JNZ) —
    jumping into the middle of an instruction is unvalidated
- [ ] ⚪ Session-0010-era engine bugs possibly fixed by later commits (54890b7, cef2a90,
      ea9f1ce touched codegen/locals) — re-run the repro cases before fixing blindly

---

## 2. SECURITY HARDENING 🟠 (P0–P3 mostly fixed; follow-ups documented)

- [ ] 🟠 **C API: enable watchdog by default** — `config.max_execution_ticks = 0`
      (unlimited) at `src/engine/engine_c_api.cpp:94`; pentest P1 fix: default 5M ticks
      (source: `notes/demi/pentest-c-engine-api.md`)
- [ ] 🟠 **C API: make debug-only bounds check unconditional** — `validate_memory_write`
      is `#ifndef NDEBUG` in cpu.cpp; make it release (cheap, defense-in-depth)
- [ ] 🟠 **C API: add `demi_engine_is_valid()` query** for host handle verification
- [ ] 🟠 **FZ-005/MEM-003: full lazy-commit memory buffer** (calloc-backed) — partial
      fix in commit 052ff8e; touches ~120 memory-access sites; documented follow-up
- [ ] 🟠 **SC-004: full sys_open flag support** (O_CREAT/O_TRUNC/O_APPEND) — currently
      rejects with -EINVAL; needs VFS-aware creat/trunc; documented follow-up
- [ ] 🟡 **Codacy web UI (2 min)**: raise Lizard_ccn threshold 8→12, nloc 50→80
      (`notes/codacy-before-after.md`)
- [ ] 🟡 **Codacy remaining ~80–100 issues**: 31× string::find→starts_with, ~20–30
      complexity hotspots, ~55 markdown/shell lint
- [ ] 🔵 Embedding API review per roadmap: unified C/C++ error reporting, callback
      lifetime ergonomics, richer syscall interception, granular quotas (memory/file
      handles/syscalls), async execution + cancellation

---

## 3. VM OPCODES — UNIMPLEMENTED 🟠 (from docs/reference/OPCODE_STATUS.md — authoritative)

### 3a. Phase 3 — Core completion (High, ~1–2 weeks, target was Q1 2026)
- [ ] OR64 (0x57), XOR64 (0x58), NOT64 (0x59), SHL64 (0x5A), SHR64 (0x5B)
- [ ] MULEX (0x63), DIVEX (0x64), CMPEX (0x65), PUSHEX (0x68), POPEX (0x69)

### 3b. Phase 4 — Defined but not dispatched (Low)
- [ ] AVX: VORPD (0xD2), VXORPD (0xD3) — enum'd, no handler
- [ ] MMX: PSUBD (0xE6), PCMPEQB (0xE7), PCMPEQW (0xE8), PCMPEQD (0xE9), EMMS (0xEA)
- [ ] DEBUG directive (0x42) — runtime print/break/dump
- [ ] MODEFLAG (0x73)

### 3c. SIMD enhancement gaps (`docs/development/MISSING_CURRENTLY.md`)
- [ ] P1: VMIN, VSUB, VAND, VOR, VXOR, VCMPEQ, VCMPLT; float32 support in basic SIMD
- [ ] P2: VDIV, VSQRT, VABS, VNEG, VNOT, VSHL, VSHR, VCMPLE, VCMPGE, VCMPNE, VSUM
- [ ] P3: VSAR, VHMIN, VHMAX, VSHUFFLE, VPERMUTE, VBLEND, VINSERT, VEXTRACT;
        8/16-bit element variants (VADDB/VADDW...)
- [ ] P4: VHAVG

### 3d. FPU — doc/impl conflicts to audit + fix (`MISSING_CURRENTLY.md`)
- [ ] FSIN assigned both 0xAA and 0xB1 — audit fsin.cpp, pick one, fix docs
- [ ] FCOS: 0xAB vs 0xB2 · FTAN: 0xAC vs 0xB3 · FSQRT: 0xAD vs 0xB0 — same
- [ ] FABS (0xAE), FCHS (0xAF) — verify impl matches docs
- [ ] FPU constant loaders: FLDZ (0xB4), FLD1 (0xB5), FLDPI (0xB6) [P2];
        FLDL2E (0xB7), FLDL2T (0xB8), FLDLG2 (0xB9), FLDLN2 (0xBA) [P3]

### 3e. DASM Stage 2 (roadmap.md:19)
- [ ] ~32 VM opcodes still unimplemented for the bytecode backend (81.7% → 100%)

---

## 4. STDLIB ROADMAP 🟠 (`docs/development/STDLIB_ROADMAP.md` — current architecture)

### Phase 2 — Next (starting point per doc: str.compare / str.to_int)
- [ ] `str.compare`, `str.copy`, `str.to_int`, `str.from_int`  ← biggest gap for real programs
- [ ] `math.pow`, `math.random_range`
- [ ] `console.read_i32`, `console.read_line`
- [ ] `mem.set`, `mem.compare`

### Phase 3 — Later
- [ ] `file.*` module (DASM wrappers over INT 0x80 file syscalls)
- [ ] `math.sqrt_f` / float support across the ABI (FPU regs in the shim)
- [ ] `sys.argc` / `sys.argv`

---

## 5. SYSCALLS — MISSING 🟡 (`docs/codebase/SYSCALLS_IMPLEMENTATION.md:162`)

- [ ] File creation/deletion (unlink, mkdir, rmdir)
- [ ] File seeking (lseek)
- [ ] File status (stat, fstat)
- [ ] Socket operations (socket, connect, send, recv)
- [ ] Process operations (fork, execve — complex)
- [ ] Signal handling

---

## 6. DEVELOPMENT TOOLS 🟡

### 6a. GDB-style CLI debugger — **P0 Critical** per MISSING_CURRENTLY §5.1
      (GUI debugger removed due to bugs; spec is full: breakpoints, watchpoints,
      step/next/finish, expression eval, display, disassembly, backtrace, source
      scripts). Location: `src/debug/cli_debugger.{cpp,hpp}`
- [ ] Execution control: run/continue/step/stepi/next/finish/until
- [ ] Breakpoints: break/delete/disable/enable/info/tbreak/condition
- [ ] Inspection: info registers/print/x/display/info flags
- [ ] Modification: set (registers, memory, flags)
- [ ] disassemble/backtrace/frame
- [ ] Watchpoints: watch/rwatch/awatch/info watchpoints
- [ ] help/quit/source/show + readline integration + tab completion

### 6b. REPL (exists: `src/repl.cpp` — RL-003 fixed in 1300699)
- [ ] Audit current REPL against MISSING_CURRENTLY §5.2 spec; implement gaps
      (.load, .save, tab completion, dot-command coverage)

### 6c. Hot reload / live code swapping — P3 (MISSING_CURRENTLY §5.3)
- [ ] File watching (inotify), incremental assembly, state preservation, rollback

### 6d. CLI test runner features (`docs/development/CLI_IMPROVEMENTS.md`,
      `docs/testing/TEST_FLAG_IMPLEMENTATION.md`)
- [ ] `--test-filter <regex>`, `--test-category`, `--test-parallel`,
      `--test-verbose`, `--test-junit` (JUnit XML for CI)
- [ ] JSON/XML/TAP output formats, parallel execution, test filtering/tags,
      performance regression detection, result caching, watch mode, coverage
      reports, cross-commit benchmark comparison

---

## 7. TESTING INFRASTRUCTURE 🟡 (MISSING_CURRENTLY §6.1)

- [ ] **Fix doc inconsistencies**: README claims 59/78/101 unit tests in different
      places; OPCODE_STATUS says 947 tests, roadmap says 811, IMPLEMENTATION_STATUS
      says 68+41 — audit actual suite, align ALL docs. Remove integration-test
      references (suite was removed).
- [ ] P1 test gaps: conditional jumps (all flag combos), FPU (NaN/Inf/denormals/
      stack over-underflow), SIMD (float, edge values), memory ops (boundaries/
      unaligned), assembler codegen (all addressing modes, byte-accurate)
- [ ] P2: arithmetic overflow/underflow edges, 64-bit range, stack over/underflow,
      assembler parser error recovery, device I/O error conditions
- [ ] P3: bitwise shift edges, lexer unicode/escapes/line-endings
- [ ] FUTURE_FEATURES_ROADMAP: "6 tests with logic errors" to fix
- [ ] Assembly test *execution* (currently only validates) — ties into 1e executor TODOs

---

## 8. INSTRUCTION FUSION — STUBBED PATTERNS 🟡 (`INSTRUCTION_FUSION_IMPLEMENTATION.md`)

- [ ] Complete LOAD_IMM + arithmetic fusion (`fuse_load_imm_arithmetic` — returns false)
- [ ] Complete arithmetic + STORE fusion (`fuse_arithmetic_store` — returns false)
  - ⚠️ Do NOT land before fixing bug 1.3 (fusion corrupts memory locals)
- [ ] More patterns: PUSH+CALL, MOV+MOV, INC/DEC+CMP
- [ ] Fusion performance benchmarking

---

## 9. DASM ASSEMBLER 🟡 (notes/dasm-next-steps.md — mostly STALE, verify first)

- [ ] ⚪ Verify R8–R15 support status (note says "IN PROGRESS"; session 0022 +
      FRAME_MODEL_NOTES suggest done — update the stale note)
- [ ] ⚪ Verify PUSH imm/PUSH mem + ELF64 executable output (likely done per
      session 0022 — `.dd/.dq` relocs, ELF output exist)
- [ ] 🟠 `.macro` / `.endm` preprocessor (roadmap Stage 2 remaining + notes #5)
- [ ] 🟠 Stage 3: 59 gaps to production assembler quality (roadmap.md:19, research note)
- [ ] Stage 3 feature list (roadmap §1919): D-ISA assembler core, macro system,
      structured output, linker integration

---

## 10. NATIVE CODEGEN / COMPILER 🟡 (`docs/development/NATIVE_COMPILER_PLAN.md` — older plan, partially done)

- [ ] ⚪ Reconcile plan doc with reality: native_compiler.cpp + ELF64 emission exist
      (session 0024) — rewrite the stale plan
- [ ] Register allocator for VM→x86 mapping (plan Phase 1)
- [ ] 30+ arithmetic opcodes with native translations (roadmap Priority 1)
- [ ] Device I/O translation (plan Week 8)
- [ ] Optimization passes + integration testing (plan Weeks 9–10)
- [ ] Performance targets from plan: check VM-vs-native gap against targets

---

## 11. DEMI LANGUAGE — REMAINING 🟡 (`docs/development/DEMI_LANGUAGE_PLAN.md`)

- [ ] 🟠 **demi.toml project configuration** (Phase 4 of roadmap — the language's
      flagship feature): TOML parser, syntax profiles (C-like/Python-like), language
      feature toggles, custom keyword/operator definitions, project dialects,
      custom core API sets, execution-model config (strict/lazy/mixed, memory
      strategy, concurrency), `--init-config`, config validation tools
- [ ] Enhanced error messages with suggestions (hints for common mistakes)
- [ ] Error recovery in parser (continue after errors, suppression categories,
      error aggregation report, colored output, stack traces, memory snapshot on
      critical errors) — ERROR_HANDLING_IMPLEMENTATION.md:425
- [ ] Custom standard library loading per project
- [ ] Language test suite + example projects showcasing customization + tutorials

---

## 12. FUTURE FEATURES ROADMAP 🟡 (`docs/development/FUTURE_FEATURES_ROADMAP.md`)

### HIGH priority
- [ ] Exception handling framework (8 skeleton tests waiting)
- [ ] Memory protection & bounds checking (2 tests waiting)
- [ ] ⚪ Signed comparisons (JG/JL/JGE/JLE) — likely DONE, doc stale; verify + update

### MEDIUM
- [ ] Software interrupt system
- [ ] Enhanced stack ops (PUSHALL/POPALL)
- [ ] Performance counters
- [ ] Debugging support
- [ ] Multi-core (bumped to MEDIUM — foundation for Demi language)

### LOW
- [ ] Hardware interrupts · Advanced SIMD · Packed data · MMU · FPU enhancements ·
      Cryptographic ops

---

## 13. VM PERFORMANCE 🟡 (`docs/development/VM_PERFORMANCE_ANALYSIS.md`)

- [ ] ⚪ Weeks 1–4 items (threaded code, fusion, inlining) — mostly done per roadmap
      Phase 1 "Complete"; verify boxes and close
- [ ] Register allocation optimization (weeks 5–6)
- [ ] Instruction prefetching / cache optimization (week 7)
- [ ] Branch prediction optimization (week 8)
- [ ] Profile optimized VM + make the strategic VM-vs-native decision (doc's endgame)

---

## 14. EMBEDDING API / FFI 🔵 (roadmap Embedding API section)

- [ ] Node.js bindings (N-API/FFI) + integration tests
- [ ] Rust bindings (bindgen + C API) + integration tests
- [ ] Python (ctypes) / Java (JNA) / C# (P/Invoke) — examples + usage notes
- [ ] Official package distribution (PyPI, npm, NuGet)
- [ ] Fuzzing/boundary tests for FFI, syscall, file-I/O boundaries (libFuzzer/AFL)
- [ ] Thread-safety/isolation tests for parallel engine instances

---

## 15. DOCUMENTATION ACCURACY 🟡 (conflicts found during this audit)

- [ ] OPCODE_STATUS.md vs IMPLEMENTATION_STATUS.md vs MISSING_CURRENTLY.md disagree:
      64-bit op counts (13/16 vs 7-partial vs 18-missing), test counts (947 vs 811),
      extended-register counts (7/10 vs 10) — pick OPCODE_STATUS as source of truth,
      align the rest
- [ ] FPU_REFERENCE.md: fix the FSIN/FCOS/FTAN/FSQRT dual-assignment conflicts (→ 3d)
- [ ] ROADMAP: "Recent Milestone" section stale (Stage 2/3 numbers, test counts 811);
      multiple "Current Status" sections contradict each other — prune to one
- [ ] docs/development/*: many docs last updated 2025/early-2026 — add a status banner
      or archive dead ones (DEMI_LANGUAGE_PLAN boxes predate the working language;
      NATIVE_COMPILER_PLAN predates native_compiler.cpp)
- [ ] README: unify test counts; remove removed-feature references (ImGui debugger?)

---

## 16. PROJECT PROMOTION 🟢 (`docs/PROMOTION_PLAN.md` — also printed by `make promote`)

### Phase 1 — Polish
- [ ] GitHub Discussions, repo topics, pinned good-first-issues, demo GIF, project
      board, social-preview.png, green CI badges
### Phase 2 — Launch (after docs are accurate!)
- [ ] Show HN · Reddit (r/cpp, r/compilers, r/ProgrammingLanguages) · X thread ·
      Lobsters · Dev.to article · Discord showcase
### Phase 3 — Content (ongoing)
- [ ] Blog posts (motivation, ISA design), 5-min demo video, tutorial series,
      Demi-vs-QBE/Cranelift comparison
### Phase 4/5 — Community
- [ ] CONTRIBUTORS.md/all-contributors, Hacktoberfest, monthly updates, conference
      talks, FUNDING.yml, WASM playground, website, arxiv paper

---

## SUGGESTED WORK ORDER

1. **§0** commit the working tree (lose nothing first) + strip debug leftovers
2. **§1** the three live engine bugs (parser `{`, loop+call corruption, fusion vs
   locals) — they block the frame model, recursion, and trust in VM==native
3. **§4** stdlib Phase 2 (str.*) — biggest user-facing gap, cheap wins
4. **§3a** 64-bit/extended opcodes (10 handlers, doc'd as 1–2 weeks)
5. **§2** security follow-ups (watchdog default + bounds checks are small)
6. **§7/§15** test + doc accuracy pass — then §16 promotion becomes safe
7. **§11** demi.toml — the flagship Phase 4 feature
