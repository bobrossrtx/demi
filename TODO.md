# DEMI — Master Todolist

> Consolidated from: roadmap.md, docs/development/*, docs/reference/OPCODE_STATUS.md,
> docs/PROMOTION_PLAN.md, notes/*, scratch/FRAME_MODEL_NOTES.md, session library,
> inline code TODOs, and security-remediation commit messages.
> Status markers: 🔴 LIVE BUG · 🟠 TODO · 🟡 PARTIAL · 🔵 BACKLOG · ⚪ STALE DOC (verify/clean up)
> Last audited: 2026-11-25 (session 0035)

---

## 0. Hygiene

- [x] ✅ **Stdlib conversion work committed** (sessions 0024 follow-ups landed
      through bd1c4bd, 2026-11-30)
- [x] ✅ **Debug leftovers before release** (verified 2026-12-01):
  - [x] Temp `.dasm.o` for `--shared` is removed after linking
        (`std::remove` in main.cpp) — the session-0024 note was stale
  - [x] `DEMI_EXT_DEBUG` eprintln traces no longer exist in `src/engine/cpu.cpp`
- [x] ✅ **Root junk cleaned** (2026-12-01): stray `test` ELF removed and
      `/test` gitignored; `demi`/`stdlib.so`/`*.dasm.o`/`graphify-out/` were
      already ignored; `scratch/` ignored with `FRAME_MODEL_NOTES.md` preserved
      at `notes/archive/`
- [x] ✅ `scratch/` cleanup — diag/debug files were already gitignored; the one
      tracked note moved to `notes/archive/`

---

## 1. LIVE ENGINE BUGS — ALL RESOLVED 2026-11-25 (session 0035) ✅

- [x] ✅ **Parser: identifier before `{` in if/while condition** — fixed in
  commit 2c3b4bc (suppress_struct_literal_ wraps if/elif/while conditions).
- [x] ✅ **Two while loops + later 2-arg call with let-variable args** — no
  longer reproduces (call-ABI rewire in 6c506c4 + fusion WIDE fix). Verified
  across six hostile variants, all modes. Regression: examples/demi/
  test_calls_loops.dem. Literal-args workarounds removed from lang_calls*.dem.
- [x] ✅ **Instruction fusion corrupts memory-resident locals** — root cause:
  fused LOAD_IMM+STORE / arith+STORE / LOAD+arith ignored the WIDE (0xDF)
  prefix, truncating dword stores to a byte and leaking wide_pending_ onto
  later memory ops. try_fuse_and_execute now defers under a pending WIDE
  (commit 5ad9840). Four fusion unit tests cover it.
- [x] ✅ **Stack-frame locals model (3rd attempt)** — landed in fe1e23b.
  Recursion works (mutual recursion, fib, native deep600=600), no
  49-local ceiling, all suites green. DEMI_NO_FRAMES=1 = old model.
- [x] ✅ **VM 32-bit vs native 64-bit MUL/promotion mismatch** — root cause was
  NOT MUL: the native SYS_ARRAY_NEW returned the post-bump heap top instead
  of the data address, so native arrays carried corrupt bases (commit
  511ece1). alg_matrix now checksums 11868 on both backends; pinned by
  examples/demi/test_arrays_dynamic.dem.
- [x] ✅ **LOADR (0x41) "stubbed"** — was already fully implemented (with WIDE
  support); the real gap was STORER missing from the threaded dispatch table
  (commit 1d975ef).
- [x] ✅ **In-assembly test execution** — TODO.md overstated it; unit suite
  (414) covers execution paths. Remaining ASSERT_OUTPUT capture niceties
  tracked in §7 if ever needed.
- [ ] 🟡 **Jump handlers: no valid-instruction-start validation on targets**
  (JNS/JNZ TODOs at opcodes_consolidated.cpp) — still open, low priority,
  deferred (easy to break execution paths for marginal safety gain).

## 1a. BOARD P0s -- opened 2026-12-09 (sessions 0071-0073, verified vs live tree post-6f836e1)

> From the full board assessment (0073) and follow-ups. The dispatcher flip
> (6f836e1) and orphan-dispatcher deletion (451f282) already landed; items
> below are what remains from that assessment. Order = board's sequence.

- [ ] 🔴 **Golden-vector differential harness** -- one program, byte-identical
      final state across ALL dispatch paths (inlined default, predictive via
      DEMI_BRANCH_PRED=1, fallback, step() vs execute()) over tests + kernels +
      exceptions. The flip shipped without this gate; its two latent
      divergences (maxsteps watchdog, hot-path 0x42) were caught by test luck.
      This is also the gate for the ADD-flags fix and the DEBUG migration.
- [ ] 🔴 **Fallback 0x42 divergence** -- `case 0x42:` at
      opcode_dispatcher_inlined.cpp:1101 (dispatch_opcode_inlined_fallback)
      still runs stale debug-directive semantics; the hot path now delegates
      to handle_exception_family (:473-486). :760 comment still says
      `// DEBUG`. Fix or delete the block; harness proves it.
- [ ] 🔴 **ADD flags: one mode-aware helper, all five bodies** -- predictive
      (opcode_dispatcher_predictive.cpp:130-194): carry mode-blind
      (`result < old_value`), overflow hardcoded bit 31, FLAG_SIGN never set
      (JS/JNS see stale sign after ADD), :178-181 registers_64 write clobbers
      32-bit zero-extension. Fusion sites leave CARRY/OF stale
      (instruction_fusion.cpp:431-439; :503-511 clears only ZERO|SIGN).
      set_add_flags helper in cpu_flags.hpp (NOT isa/ -- assembler includes
      opcodes.hpp); rewrite all bodies + fusion sites; width fix as own hunk;
      new tests: sign-after-ADD, 64-bit overflow. Rescoped 0072: one unit,
      five bodies, fusion mandatory (not conditional).
- [ ] 🟠 **Migrate DEBUG directive off 0x42** -- 0x42 kept = exception family
      (board decision 0073; hot path done in 6f836e1), but the debug-directive
      leg (assembler DEBUG syntax + fallback dispatcher + docs) still points
      at 0x42 and is divergent. Pick a free byte (0x34-0x3A squat marked
      RESERVED per 0073, reclaim post-harness), update 5+1 sites + tests.
- [ ] 🟠 **CMP 32-bit fix + benchmark re-timing before publishing numbers** --
      translate_cmp (disa_compiler.cpp:1617) emits 64-bit CMP; signed compares
      invert on negatives (mandel: native 960 vs VM+C 120). Whole-process
      sub-ms timing floor invalidates native/C ratios (empty gcc binary
      ~2.5ms vs mandel native 1.2ms): re-time in-process with an empty-binary
      floor gate. 8404599 harness numbers stay unpublished until both land;
      harness CLI also hangs on `-q` (unknown arg, RC=124) and treats
      outputs_match=false as WARNING-only.
- [x] 🟠 **Docs-truth half-day** -- DONE 2026-12-10 (commit c9f6024): README
      counts synced to the runners (588 asm / 222 dispatchable), every docs
      number traced to the live tree, CROSS_REFERENCE sources updated off the
      deleted registry, census made rerunnable (scripts/opcode_census.py).
      Remaining from this item: debugger status boxes (6a) if still stale.
- [ ] 🟡 **REPL: banner + ~20-line poison/import package** -- imports silently
      dropped (parser.cpp:144-148; mod.imports has no consumer in tree),
      typo-poisoning (buffer appended pre-parse, repl.cpp:231-283), whole
      program re-executed per input. Cut from the next slice; don't call it
      repaired.

---

## 2. SECURITY HARDENING 🟠 (P0–P3 mostly fixed; follow-ups documented)

- [x] ✅ **C API: enable watchdog by default** — `demi_engine_default_config()`
      sets `max_execution_ticks = 5'000'000` (engine_c_api.cpp); documented in
      `docs/usage/EMBEDDING_API.md`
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

### 3a. Phase 3 — Core completion
- [x] ✅ OR64 (0x57), XOR64 (0x58), NOT64 (0x59), SHL64 (0x5A), SHR64 (0x5B)
  — verified dispatched and correct (2026-12-01; note OR64/XOR64/NOT64/SHL64/
  SHR64 use the 4-byte `op dst src1 src2` encoding)
- [x] ✅ MULEX (0x63), DIVEX (0x64), CMPEX (0x65), PUSHEX (0x68), POPEX (0x69)
  — landed 2026-12-01: handlers in opcodes/{mulex,divex,cmpex,pushex,popex}.cpp,
  wired into the inlined dispatcher, consolidated dispatcher, and registry;
  assembler encoders mapped (enc_alu_2reg / enc_single_reg). Dispatchable
  count re-measured: 158 → 163. Tests: tests/extended_ops.test.asm (6).

### 3b. Phase 4 — Defined but not dispatched (Low)
- [ ] AVX: VORPD (0xD2), VXORPD (0xD3) — enum'd, no handler
- [ ] MMX: PSUBD (0xE6), PCMPEQB (0xE7), PCMPEQW (0xE8), PCMPEQD (0xE9), EMMS (0xEA)
- [ ] DEBUG directive (0x42) — runtime print/break/dump
  ⚪ STALE 2026-12-09: 0x42 = exception family (board 0073, commit 6f836e1);
  see §1a -- DEBUG needs migration to a free byte
- [ ] MODEFLAG (0x73)

### 3c. SIMD enhancement gaps (`docs/development/MISSING_CURRENTLY.md`)
- [ ] P1: VMIN, VSUB, VAND, VOR, VXOR, VCMPEQ, VCMPLT; float32 support in basic SIMD
- [ ] P2: VDIV, VSQRT, VABS, VNEG, VNOT, VSHL, VSHR, VCMPLE, VCMPGE, VCMPNE, VSUM
- [ ] P3: VSAR, VHMIN, VHMAX, VSHUFFLE, VPERMUTE, VBLEND, VINSERT, VEXTRACT;
        8/16-bit element variants (VADDB/VADDW...)
- [ ] P4: VHAVG

### 3d. FPU — doc/impl conflicts ✅ RESOLVED (2026-12-01)
- [x] ✅ FSIN/FCOS/FTAN/FSQRT "dual assignment" was FPU_REFERENCE.md (correct:
      0xAA/0xAB/0xAC/0xAD, matches opcode_registry.cpp) vs the historical
      FUTURE_OPCODES.md plan (0xB1-0xB3/0xB0) — the latter is a bannered
      historical doc; no code change needed
- [x] ✅ FABS (0xAE), FCHS (0xAF) — verified implemented and documented
- [ ] FPU constant loaders: FLDZ (0xB4), FLD1 (0xB5), FLDPI (0xB6) [P2];
        FLDL2E (0xB7), FLDL2T (0xB8), FLDLG2 (0xB9), FLDLN2 (0xBA) [P3]
        — enum'd in docs, no handlers registered (real remaining gap)

### 3e. DASM Stage 2 (roadmap.md:19)
- [ ] ~32 VM opcodes still unimplemented for the bytecode backend (81.7% → 100%)

---

## 4. STDLIB ROADMAP 🟠 (`docs/development/STDLIB_ROADMAP.md` — current architecture)

### Phase 2 — Done (2026-11-25)
- [x] `str.compare` (as `str.cmp`), `str.copy`, `str.to_int`, `str.from_int`
- [x] `math.pow`, `math.random_range`
- [x] `console.read_i32`, `console.read_line`
- [x] `mem.set`, `mem.compare`
- Note: most of these predate the Phase-2 session; the new work was
  str.from_int, math.random_range, console.read_line/read_i32.

### Phase 3 — Later
- [ ] `file.*` module (DASM wrappers over INT 0x80 file syscalls)
- [ ] `math.sqrt_f` / float support across the ABI (FPU regs in the shim)
- [ ] `sys.argc` / `sys.argv`

---

## 5. SYSCALLS — MISSING 🟡 (`docs/codebase/SYSCALLS_IMPLEMENTATION.md:162`)

- [ ] File creation (SYS_CREAT = 8 — enum'd, no handler)
- [x] ✅ File deletion (SYS_UNLINK routed through vdisk when sandboxed)
- [x] ✅ Directory ops (SYS_MKDIR 39 / SYS_RMDIR 40 — landed 2026-12-01,
      commit 87bf112; vdisk mkdir/rmdir sandboxed, host otherwise)
- [x] ✅ File seeking (SYS_LSEEK 19 — vdisk fds routed through
      VirtualDisk::lseek 2026-12-01; mode-aware signed offsets; the real bug
      was to_syscall() lacking cases 19/39/40, so guests got -EACCES)
- [x] ✅ File status (SYS_STAT 106, SYS_FSTAT 108 — vdisk metadata path)
- [ ] Socket operations (socket, connect, send, recv)
- [ ] Process operations (fork, execve — complex; SYS_FORK/SYS_EXECVE pass
      through to the host, no VM-level model)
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

- [x] ✅ **Doc inconsistencies fixed** (2026-12-01 documentation pass): register
      count unified to 138, dispatchable opcode count measured (158/256, re-measured 163/256 after the
      extended-register ops landed 2026-12-01) and
      aligned across README/config.hpp/OPCODE_STATUS, memory max corrected to
      4 GB, stale test-count claims removed in favor of "run the runner".
      Historical session docs carry banners instead of counts.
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
  - ✅ Bug 1.3 fixed (2026-11-25): fusion now defers under a pending WIDE prefix,
    so the byte-vs-dword hazard is gone; these stubs are safe to complete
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
- [x] ✅ FPU_REFERENCE.md FSIN/FCOS/FTAN/FSQRT dual-assignment conflicts — the
      "conflicting" source was the bannered historical FUTURE_OPCODES.md;
      FPU_REFERENCE matches the registry (2026-12-01, → §3d)
- [x] ✅ README: test counts unified (415/578), no removed-feature references
      (ImGui/GUI references removed in the 2026-12-01 README sanitise)
- [ ] ROADMAP: "Recent Milestone" section stale (Stage 2/3 numbers, test counts 811);
      multiple "Current Status" sections contradict each other — prune to one
- [ ] docs/development/*: many docs last updated 2025/early-2026 — add a status banner
      or archive dead ones (DEMI_LANGUAGE_PLAN boxes predate the working language;
      NATIVE_COMPILER_PLAN already bannered)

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

1. ~~**§0** commit the working tree~~ ✅ done (411ea66)
2. ~~**§1** the live engine bugs~~ ✅ done 2026-11-25 (sessions 0034/0035):
   parser `{` (2c3b4bc), loop+call corruption (verified fixed), fusion vs
   locals (5ad9840), frame model (fe1e23b), VM-vs-native MUL (511ece1)
3. **§4** stdlib Phase 2 (str.*) — biggest user-facing gap, cheap wins
4. **§3a** 64-bit/extended opcodes (10 handlers, doc'd as 1–2 weeks)
5. **§2** security follow-ups (watchdog default + bounds checks are small)
6. **§7/§15** test + doc accuracy pass — then §16 promotion becomes safe
7. **§11** demi.toml — the flagship Phase 4 feature
8. **§1a** board P0s (2026-12-09): differential harness first (it gates
   everything else) -> ADD flags -> CMP fix + re-timing -> docs-truth (REPL cut)
