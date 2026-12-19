# DEMI -- Master Todolist

> Consolidated from: roadmap.md, docs/development/*, docs/reference/OPCODE_STATUS.md,
> docs/PROMOTION_PLAN.md, notes/*, inline code TODOs, security-remediation commit
> messages, and the 2026-12-10 full architecture audit (session 0086).
> Status markers: 🔴 LIVE BUG · 🟠 TODO · 🟡 PARTIAL · 🔵 BACKLOG · ⚪ STALE DOC (verify/clean up)
> Last audited: 2026-12-10 (session 0086; suites verified live: 415/415 unit,
> 571+17skip/588 asm, 38/38 Demi regression VM+native, debug AND sanitize builds)

---

## 0. v0.1.0-ALPHA RELEASE GATE ✅ CLEARED (2026-12-10)

All gate items G1-G9 are done (see the per-item marks below); what remains
here is the deferred list.

- [x] ✅ **G1. Load-time bytecode validation** -- DONE 2026-12-10.
      demi::isa::validate_bytecode (src/isa/encoding.hpp) walks every
      instruction boundary reachable from the entry point (fallthrough,
      static jump/call targets, CALL return sites, TRY_PUSH landing pads,
      tracked MODE32/64 dimension) and rejects reachable instructions that
      are truncated, name register indexes >= 138, are unroutable (no
      dispatch case: ENTER/MODEFLAG/AVX/MMX/unknown DEBUG sub-ops), or
      jump outside the image. Unreachable bytes (data sections) are never
      decoded. Wired at all load sites: main.cpp (hex loader + .dem + .asm
      paths, error 0xE608), engine_api.cpp load_executable (C API ->
      INVALID_BINARY). Policy: reject by default; DEMI_BYTECODE_PERMISSIVE=1
      downgrades to a stderr warning for the one-release transition.
      Single-source encoding table also replaces CodeGen::get_instruction_length
      (fixes its AND64/OR64/XOR64=3, MULEX/DIVEX=4, MODECMP=2, PUSHEX/POPEX=3
      and default-1 errors -- ~20 opcode families). Assembler fixes so the
      toolchain only emits VM-decodable bytecode: LOAD_IMM now always emits
      the 6-byte imm32 form (the old imm8 variant was unreadable by the VM),
      and the pass-1 size estimator matches MULEX/DIVEX (3 bytes, was 4 --
      label skew). Tests: 11 new unit tests incl. a 20k-iteration
      deterministic fuzz over mutated payloads (bytecode_validation category;
      green in debug AND sanitize builds). Full suites re-verified: 426/426
      unit, 571+17skip/588 asm, 38/38 + 49+3skip + 8/8 + 8/8 regressions.
      Provenance: notes/isa-encoding-audit.md (per-opcode handler/emitter
      audit, 13 conflict classes).
      RESIDUAL (documented, accepted): a guest that RETs/IRETs to a garbage
      PC can still make the release-mode dispatcher read past the image
      (the inlined dispatcher's operand bounds checks stay `#ifndef NDEBUG`).
      Closing that needs unconditional hot-path bounds checks -- deferred;
      the C API watchdog caps the damage window.

- [x] ✅ **G2. 64-bit default + wire the DBC1 64-bit flag** -- DONE
      2026-12-10. Mode resolution (cpu.cpp ctor + reset): explicit
      -x86/-x64 win, then the DBC1 container's byte-5 flag, then the
      64-bit default (AUTO no longer means 32-bit). unpack_bytecode
      reports the flag via UnpackInfo {had_container, needs_64bit}; the
      hex loader feeds it into Config::dbc1_mode. Precedence and
      pack/unpack flag round-trip pinned by mode_resolution_precedence +
      dbc1_flag_pack_unpack_roundtrip unit tests. The stale
      "VM target is the 64-bit-mode ISA" comment (main.cpp -ao writer) is
      now true: DemiBytecode-target containers carry flag=1.
      ENCODINGS MADE MODE-INVARIANT (the enabler for the flip): the old
      64-bit handlers read 8-byte addresses from LOAD/STORE/SWAP/FPU/
      FSTCW/FLDCW forms that the assembler only ever emits as 6/5-byte
      imm32 forms (audit conflicts C4/C5), and memory is capped at 4 GB --
      the imm32 space. read_address_from_program and all 18 handler/
      fusion sites now decode the fixed imm32 form; LOADEX/STOREX remain
      the 64-bit-address opcodes. Consequence: an image decodes
      identically in both modes, the G1 validator needed no mode
      dimension at all, and the codegen length walk needs no mode
      parameter. Pinned by golden_vector_memory_in_64bit_mode (same
      final state from both initial modes, fusion on and off).
      Mode-coverage runs: unit 444/444 + asm 571+17skip/588 + all four
      regression suites in the DEFAULT (64-bit) config, debug AND
      sanitize builds; -x64 asm run identical; -x86 asm run differs only
      by inc64_in_loop, which fails identically on pre-G2 code (verified
      via stash build) -- pre-existing -x86 gap, not a G2 regression.
      32-bit-width unit tests pin MODE32 explicitly via
      TestContext::pin_cpu_mode (12 arithmetic/bitwise/setcc tests, the
      two interrupt-frame tests; 64-bit interrupt-frame coverage is
      mode-coverage follow-up). Known semantic gap documented: guest
      code relying on 32-bit wrap/flag idioms must carry MODE32 (the
      assembler's own artifacts are width-neutral or MODE32-pinned).

- [x] ✅ **G3. Fusion flag divergence + golden-vector harness** -- DONE
      2026-12-10. (a) One shared mode-aware flag family now lives in
      cpu_flags.hpp (set_add_flags / set_sub_flags / set_logic_flags /
      set_mul_flags) and replaces the flag bodies in the inlined hot-path
      ADD, the fallback-dispatcher ADD, consolidated handle_add/handle_sub/
      handle_cmp, and ALL SIX fusion sites (cmp_branch, load_imm_arithmetic
      incl. its CMP arm, arithmetic_store, inc_dec_cmp, load_arithmetic,
      mov_arithmetic). The fused CMP sites were 32-bit-only (raw legacy
      register reads); they are mode-aware now. Fused MUL/AND/OR/XOR
      replicate the unfused handlers' flag contract exactly (MUL: C/O =
      upper half, S stale; logic: C/O cleared, S stale).
      (b) Golden-vector differential harness (src/test/golden_vector_tests.cpp):
      14 focused programs, each ending right after the op under test so its
      flags survive to the compared state; {fusion off, fusion on} x
      {32-bit, 64-bit initial mode} with full-state comparison (both
      register arrays + RFLAGS + PC + entire memory); mode-neutral programs
      must also match across modes; per-pattern FusionTally assertion
      guarantees each program's intended fusion actually fires (guards
      against vacuous parity). Negative-tested: reintroducing the old
      fused-flag bug fails golden_vector_add_store. The sanitize build
      compiles the fallback switch dispatcher, so the same harness also
      gates threaded-vs-fallback parity. Suites: 441/441 unit (28 new),
      571+17skip/588 asm, all four regression suites, debug AND sanitize.
      DISPATCH QUIRK (documented, by design): DISPATCH_WITH_FUSION skips
      the fusion attempt for the instruction right after a successful
      fusion -- behavior is identical either way (the handler runs), but
      patterns cannot chain across that boundary.

- [x] ✅ **G4. CI runs the language regression suites** -- DONE 2026-12-10.
      All four scripts (regression_demi/x64/libraries/dynamics.sh) wired as
      test.yml steps after the unit+asm suites; a `make install-stdlib` step
      runs first (the suites resolve `#include <stdlib.*>` from the installed
      user library). run_comparison.py's fail-on-mismatch gate already landed
      (a59eb01). The -q hang fixed at the root: unknown CLI arguments now
      exit 1 instead of being silently dropped (src/main.cpp ArgParser), and
      the harness calls `-bd <file>` without the nonexistent `-q`.

- [x] ✅ **G5. Guest fd passthrough (read/write)** -- DONE 2026-12-10;
      see the section 2 entry above (shared fd classification across all
      seven fd-taking syscalls).

- [x] ✅ **G6. REPL: unavailable in v0.1.0** (maintainer decision) -- DONE
      2026-12-10. The `-i`/`--interactive` flag stays registered (help text
      says "unavailable in v0.1.0") but invoking it prints "The REPL is not
      available in v0.1.0." to stderr and exits 1 instead of reaching
      run_repl() (which is now unreachable; src/repl.cpp stays in the tree
      dormant). REPL mentions removed from README (quickstart + features
      list), docs/usage/FEATURES.md, docs/usage/README.md flag table,
      docs/README.md and docs/development/README.md status lines.
      Known REPL bugs deferred WITH the feature, not left as surprise
      bugs: (1) `import` statements dropped by Parser::parse_import
      (src/language/parser/parser.cpp:143-148 -- imports are recorded on
      the module but never resolved before execution); (2) typo-poisoning
      + whole-program re-execution in the REPL input loop
      (src/repl.cpp:231-283 -- every line is appended to one growing
      program and re-run from the top). Fixed when the REPL returns;
      section 6b stays deferred.

- [x] ✅ **G7. Provable performance numbers** -- DONE 2026-12-10.
      1. Harness (benchmarks/run_comparison.py): measures an empty-binary
         floor per toolchain (empty C binary + empty Demi program compiled
         natively, ~0.5 ms each) and reports floor-corrected kernel times;
         ratios are computed on corrected times; a kernel whose native
         measurement is < 5x its floor is flagged `floor_gated` and
         excluded from headline ranges. The C baselines recompute their
         kernel idempotently per an argv repeat count (default 1000 in the
         harness) with a noinline + opaque-argument + volatile-store fence,
         because gcc -O2 runs the old kernels in 0.02-1 ms -- below the
         startup floor -- and also proves the repeat loop idempotent and
         collapses it (primes/while/matrix all needed the fence; while_loop
         additionally gets closed-formed by -O2 and is permanently
         floor-gated: no kernel work survives optimization).
      2. Kernels scaled so native runs clear the gate: fib(26), matrix
         16x16 x20 reps with input rotation, mandel rewritten over a
         positive fixed-point region (the old kernel divided wrapped
         negatives -- width-dependent: 32/64-bit VM modes disagreed;
         lang_while/calls x8-16; sort 64 elements x64 reps. matrix and
         sort stay within the VM's dynamic-array envelope (grow-on-null
         breaks past ~450 interleaved entries -- see section 1).
      3. One results JSON -> benchmarks/stamp_results.py stamps README's
         Measured performance, benchmarks/README.md's headline, and the
         CHANGELOG performance line from marker-delimited generated blocks
         (the three can no longer drift). Machine spec + UTC date stamped
         in every view. Measured set (i7-8700, gcc 13.3, Dec 2026):
         VM/native 1574-2999x, native/C 6.03-97.42x over 6 provable
         kernels; sort_bubble + lang_while floor-gated and excluded.
      4. CI (benchmark.yml) fields unchanged (native_s_median/c_s_median
         stay raw measured); committed biotek.json regenerated as the
         regression baseline.

- [x] ✅ **G8. Release hygiene sweep (all small)** -- DONE 2026-12-10.
      - TODO.md truth pass: THIS file (done 2026-12-10; see resolved marks).
      - Linux-only wording (maintainer decision): README Status ("Linux/x86-64
        only for v0.1.0; mingw path in tree, unsupported"), CONTRIBUTING.md
        install notes, bug-report issue template. Mingw path stays in the
        tree, marked unsupported; not deleted.
      - UPDATE 2026-12-18: superseded - Windows (MSYS2/MinGW-w64, native
        g++) brought to full unit/assembly test parity; wording updated in
        README Status + CONTRIBUTING install notes. Linux-only surfaces
        (VM-mode stdlib .so, gfx/X11, regression scripts, install.sh)
        unchanged.
      - scripts/pentest_c_api.py: repo-relative engine path (bin/ next to
        scripts/), overridable via DEMI_ENGINE; was hardcoded ~/demi/bin.
      - main.cpp arg phases: the four duplicated per-phase name allowlists
        (including the always-true `allow_ioctl && name != "vfs_container"`
        dead clause) replaced by an ArgPhase tag on ArgDef with one
        phase-ordered dispatch loop (FLAGS -> DEBUG_ACTIONS -> VALUES ->
        ACTIONS -> LATE_ACTIONS). CLI behavior verified across all phases
        (help, version, run modes, sandbox flags, -x86/-x64, -v/-dv,
        --memory, -i).
      - virtual_disk.cpp: "HackerCraft VFS" strings -> neutral
        ("demi-vm" hostname, "Welcome to Demi VFS." motd).
      - Deleted the five discarded validate_memory_read/write calls in
        opcodes_consolidated.cpp (LOAD/LOADR/STORE/STORER/SWAP): each site
        already bounds-checks and reports before them, and the validators'
        bool result was discarded -- dead calls.

- [x] ✅ **G9. Split debug/release native output** (maintainer request) --
      DONE 2026-12-10. One compile, two artifacts, gcc/objcopy convention:
      with `-g` the emitter writes `out` (stripped: code bytes + .text/
      .shstrtab/.rodata/.comment/.gnu_debuglink section headers so size/nm/
      triage tooling still work) + `out.debug` (.symtab + DWARF + section
      headers). The stripped side carries a .gnu_debuglink section naming
      the companion with the CRC32 of the debug file (objcopy convention,
      payload 4-byte aligned from the section start), so `gdb ./out`
      auto-loads ./out.debug -- verified: `info address fib` resolves
      through the companion with no CRC warning. Code bytes and the entry
      point are identical in both. Explicitly a debug-INFO split, not an
      optimization split: native codegen has no -O levels today; docs do
      not pretend otherwise. Built on the D1 + D3 prereqs (both resolved,
      section 17). Pinned by the elf_split_debug_and_stripped unit test
      (stripped has no symtab/DWARF + valid debuglink CRC, debug has
      symtab + .debug_* + dot names, e_entry and code bytes identical).
      - Prereqs: D1 (dot names), D3 (per-function symbols) or the debug
        artifact is pointless. Tests: stripped file has no symtab/DWARF,
        debug file has both + valid debuglink; both run identically.

### Deferred from the gate (explicit, not silent)
- try/catch native = graceful trap (README Status) -- documented gap.
- SYS_CREAT / sockets / fork-exec / signals (§5) -- documented gaps.
- DEBUG 0x42 directive migration (§1a-3) -- assembler-side only now; post-alpha.
- demi.toml (§11), SIMD gaps (§3c), DASM Stage 2/3 (§9), REPL spec work (§6b).

---

## 0a. Maintainer decisions (2026-12-10, session 0086)

1. **C API threat model**: undecided historically; DEFAULT = guest bytecode
   is untrusted (makes G1 release-blocking, costs nothing for trusted input).
2. **VM defaults to 64-bit**, with mode-coverage testing for all runtimes
   (G2).
3. **v0.1.0 is Linux-only** (G8 wording item; mingw untouched).
4. **REPL unavailable in v0.1.0** until further notice (G6).
5. **Performance claims must be accurate and provable** (G7).

---

## 1. LIVE ENGINE BUGS -- ALL RESOLVED 2026-11-25 (session 0035) ✅

- [x] ✅ **Parser: identifier before `{` in if/while condition** -- commit 2c3b4bc.
- [x] ✅ **Two while loops + later 2-arg call with let-variable args** -- fixed
  (call-ABI rewire 6c506c4 + fusion WIDE fix). Regression: examples/demi/test_calls_loops.dem.
- [x] ✅ **Instruction fusion corrupts memory-resident locals** -- WIDE-prefix
  defer (5ad9840); four fusion unit tests.
- [x] ✅ **Stack-frame locals model (3rd attempt)** -- fe1e23b; recursion works
  VM + native; DEMI_NO_FRAMES=1 = old model.
- [x] ✅ **VM 32-bit vs native 64-bit MUL/promotion mismatch** -- SYS_ARRAY_NEW
  base fix (511ece1); pinned by examples/demi/test_arrays_dynamic.dem.
- [x] ✅ **LOADR (0x41)** -- was implemented; real gap was STORER missing from
  the threaded dispatch table (1d975ef).
- [x] ✅ **In-assembly test execution** -- TODO overstated it; unit suite covers
  execution paths.
- [x] ✅ Jump handlers: no valid-instruction-start validation on targets
  (opcodes_consolidated.cpp:987, :1010). RESOLVED by G1 (2026-12-10): the
  load-time validator rejects reachable jump targets outside the image
  before execution; the hot path never sees one.

## 1a. Board P0s -- RESHAPED 2026-12-10 (audit 0086)

Items from the 2026-12-09 board assessment, re-verified against the tree:

- [x] ✅ **Fallback 0x42 divergence** -- FIXED: case 0x42 at
  opcode_dispatcher_inlined.cpp:1100-1110 delegates to handle_exception_family;
  the stale debug-directive semantics are gone. Remaining 0x42 work is the
  assembler-side DEBUG migration (item 3 below), deferred post-alpha.
- [x] ✅ **ADD flags, hot path** -- mode-aware ZERO/CARRY/OVERFLOW/SIGN
  (opcode_dispatcher_inlined.cpp:299-347). REMAINING: the two fusion sites
  leave CARRY/OF stale -- now tracked as G3(a); the old "predictive
  dispatcher" wording is obsolete (file deleted in c7435ee).
- [x] ✅ **CMP 32-bit fix** -- translate_cmp emits 32-bit CMP with the
  semantics comment (disa_compiler.cpp:1617-1624). Signed-compare inversion
  fixed. Benchmark re-timing done (G7, 2026-12-10).
- [x] ✅ **Dispatcher consolidation** -- predictive dispatcher, branch
  prediction unit, OpcodeRegistry deleted (c7435ee, ~1,300 lines); inlined
  computed-goto loop is the only path.
- [x] ✅ **Docs-truth half-day** -- c9f6024: README counts synced, numbers
  traced to the live tree, census rerunnable (scripts/opcode_census.py).
  Remaining: debugger status boxes if still stale; benchmark-number drift
  resolved by G7's generated blocks (2026-12-10).
- [ ] 🟠 **Migrate DEBUG directive off 0x42** -- pick a free byte, update
  assembler syntax + docs + tests (5+1 sites). POST-ALPHA (an ISA-version
  bump is the natural vehicle: k_isa_version++ forces reassembly anyway).
- [x] ✅ **Golden-vector differential harness** -- DONE as G3(b).

---

## 2. SECURITY HARDENING 🟠 (P0-P3 mostly fixed; follow-ups documented)

- [x] ✅ **C API: watchdog on by default** -- max_execution_ticks = 5'000'000
  (engine_c_api.cpp:94); documented in docs/usage/EMBEDDING_API.md.
- [x] ✅ **C API: demi_engine_is_valid()** -- exists (engine_c_api.cpp:145;
  handle magic validation :34-43); unit test c_api_engine_is_valid.
- [x] ✅ **Memory bounds validation unconditional** -- validate_memory_read/
  write are always active (cpu.cpp:332-358); no NDEBUG gate.
- [x] ✅ **SC-003: guest may only close fds it opened** (cpu.cpp:1347-1358).
- [x] ✅ **SC-004: sys_open rejects unsupported flag bits with -EINVAL**
  instead of silent masking (cpu.cpp:1287-1299); vdisk path supports the
  full flag set.
- [x] ✅ **R1: fork/execve/waitpid host passthrough gated in ALL modes**
      (2026-12-11, SC-005 pattern) -- default off; `-allow-exec` /
      `set_allow_exec` / `Config::allow_exec` opts in. Non-sandboxed
      guests can no longer fork or replace the process image unimpeded.
- [x] ✅ **Guest fd passthrough for read/write** -- G5, DONE 2026-12-10.
      One shared fd classification (CPU::classify_guest_fd +
      guest_fd_operation_allowed, cpu.hpp) now governs EVERY fd-taking
      syscall: guest-opened fds (SYS_OPEN, tracked) and vdisk virtual fds
      are always allowed; std streams are directional (stdin reads,
      stdout/stderr writes only); engine-owned fds (bytecode file, log,
      device fds -- any number the guest did not open) are refused with
      -EBADF. Applied to SYS_READ and SYS_WRITE (the TODO's named holes:
      the old "non-sandbox: pass any fd through to the real kernel"
      branches) and extended to the same hole in SYS_LSEEK, SYS_IOCTL,
      SYS_FSTAT, and SYS_GETDENTS (unknown-fd passthrough let a guest
      reposition, ioctl, stat, or read directories on the engine's own
      fds). SYS_CLOSE already conformed (SC-003). Pinned by the
      guest_fd_policy unit test: engine-owned fd (host-opened /dev/null)
      and unknown fd 99 refused on all six syscalls, std-stream
      directionality enforced, guest-opened read/close allowed, double
      close refused. Suites: 445/445 unit, 571+17skip/588 asm, all four
      regression suites, debug AND sanitize.
- [ ] 🟠 **FZ-005/MEM-003: full lazy-commit memory buffer** (calloc-backed) --
  partial fix in 052ff8e; ~120 memory-access sites; documented follow-up.
- [ ] 🟡 **Codacy web UI (2 min)**: raise Lizard_ccn threshold 8->12, nloc
  50->80 (notes/codacy-before-after.md).
- [ ] 🟡 **Codacy remaining ~80-100 issues**: 31x string::find->starts_with,
  ~20-30 complexity hotspots, ~55 markdown/shell lint.
- [ ] 🔵 Embedding API review: unified C/C++ error reporting, callback
  lifetime ergonomics, richer syscall interception, granular quotas, async
  execution + cancellation. Blocked on threat-model revisit (decision 1).

---

## 3. VM OPCODES -- UNIMPLEMENTED 🟠 (docs/reference/OPCODE_STATUS.md is authoritative)

### 3a. Phase 3 -- Core completion
- [x] ✅ OR64/XOR64/NOT64/SHL64/SHR64 (2026-12-01; 4-byte `op dst src1 src2` encoding)
- [x] ✅ MULEX/DIVEX/CMPEX/PUSHEX/POPEX (2026-12-01); dispatchable 158 -> 163.

### 3b. Phase 4 -- Defined but not dispatched (Low)
- [ ] AVX: VORPD (0xD2), VXORPD (0xD3); MMX: PSUBD/PCMPEQB/PCMPEQW/PCMPEQD/EMMS
- [ ] DEBUG directive (0x42) -> §1a migration item, post-alpha
- [ ] MODEFLAG (0x73)

### 3c. SIMD enhancement gaps (docs/development/MISSING_CURRENTLY.md)
- [ ] P1: VMIN, VSUB, VAND, VOR, VXOR, VCMPEQ, VCMPLT; f32 in basic SIMD
- [ ] P2: VDIV, VSQRT, VABS, VNEG, VNOT, VSHL, VSHR, VCMPLE, VCMPGE, VCMPNE, VSUM
- [ ] P3: VSAR, VHMIN, VHMAX, VSHUFFLE, VPERMUTE, VBLEND, VINSERT, VEXTRACT; 8/16-bit variants
- [ ] P4: VHAVG

### 3d. FPU
- [x] ✅ FSIN/FCOS/FTAN/FSQRT doc conflict resolved (FPU_REFERENCE matches registry)
- [x] ✅ FABS (0xAE), FCHS (0xAF) implemented + documented
- [ ] FLDZ (0xB4), FLD1 (0xB5), FLDPI (0xB6) [P2]; FLDL2E/FLDL2T/FLDLG2/FLDLN2 [P3]

### 3e. DASM Stage 2 (roadmap.md:19)
- [x] ✅ DONE (2026-12-19, probe-first): the "~32 unimplemented" opcodes split
      into 4 routable (PUSH_ARG, POP_ARG, WIDE, LEA_RODATA) and 32
      deliberately unroutable (MODEFLAG, the AVX 0xC0-0xDD packed families
      and the MMX 0xE0-0xEA family -- no VM dispatch case exists; the
      load-time validator rejects reachable bytes (src/isa/encoding.hpp
      whitelist), so encoders for them would emit unloadable bytecode).
      The 4 routable now assemble: enc_single_reg for PUSH_ARG/POP_ARG,
      1-byte WIDE prefix, enc_lea_rodata (opcode + reg + imm32, label
      operands resolve via forward ref); lexer registers the mnemonics as
      MNEMONIC tokens (they previously failed the parser, not just the
      encoder); pass-1 sizes match the encoders (2/2/1/6 -- labels desync
      otherwise). DB stays special-cased (handle_db_directive). Every
      dispatchable VM opcode now has an assembler path (254 encoder_map_
      entries + DB); the reverse direction is unchanged: ENTER still
      encodes but has no VM handler (validator rejects the image --
      pre-existing, documented in OPCODE_STATUS.md's stragglers note).
      The Stage-2 probe also exposed a latent VM defect: PUSH_ARG/POP_ARG
      advanced PC via fetch_operand's half-advance (the next decode
      started at the operand byte, mis-executing the whole stream after
      any PUSH_ARG/POP_ARG) and read/wrote the 8-entry legacy register
      shadow (UB for extended registers, values vanish). Both handlers now
      read program[pc+1] directly, set PC = pc+2 explicitly (mirroring
      PUSH/POP), and use the live register file (same class as the io_port
      fix, e5651a3). Tests: assembler_stage2_mnemonics (unit: byte-exact
      0x1C/0x1D/0xDF/0xDE+imm32 encodings plus a JMP-target check proving
      pass-1/pass-2 agreement), examples/x64/features/stage2_ops.asm +
      regression_x64.sh entry (VM-mode "A": PUSH_ARG/POP_ARG remain native
      int3 runtime fallbacks, the documented divergence). Gates: Windows +
      WSL2 -t 458/458, -at 571+17skip/588, zero warnings; regression_demi
      38/38, regression_dynamics 8/8, regression_x64 54+3skip.

---

## 4. STDLIB ROADMAP 🟡 (docs/development/STDLIB_ROADMAP.md)

### Phase 2 -- Done (2026-11-25)
- [x] str.compare/copy/to_int/from_int; math.pow/random_range;
      console.read_i32/read_line; mem.set/compare

### Phase 3 -- Later
- [ ] file.* module (DASM wrappers over INT 0x80 file syscalls)
- [ ] math.sqrt_f / float support across the ABI (FPU regs in the shim)
- [ ] sys.argc / sys.argv

---

## 5. SYSCALLS -- MISSING 🟡 (docs/codebase/SYSCALLS_IMPLEMENTATION.md:162)

- [x] ✅ File creation (SYS_CREAT = 8, 2026-12-19) -- to_syscall mapped 8
      to SYS_UNSUPPORTED and no handler existed (-ENOSYS). Implemented:
      POSIX creat(path, mode) = open(O_CREAT|O_WRONLY|O_TRUNC, mode);
      vdisk container is the jail (same posture as MKDIR/RMDIR in
      sandbox_policy), host path registers the fd (SC-003). Windows
      wrinkle: UCRT _creat rejects POSIX mode 0644 with EINVAL -- the
      owner-write bit (0200) is translated to _S_IWRITE/_S_IREAD.
      Side fix: synthetic vdisk fds were allocated as 1000 + map size,
      which collides after close-then-open (open, open, close, open
      re-issues the id of a live mapping and repoints its handle);
      allocate_virtual_fd() now recycles the lowest free id
      (regression pinned in syscall_creat).
- [x] ✅ File deletion (SYS_UNLINK via vdisk when sandboxed)
- [x] ✅ Directory ops (SYS_MKDIR 39 / SYS_RMDIR 40, 87bf112)
- [x] ✅ File seeking (SYS_LSEEK 19; the bug was to_syscall() missing 19/39/40)
- [x] ✅ File status (SYS_STAT 106, SYS_FSTAT 108)
- [ ] Socket operations (socket, connect, send, recv)
- [ ] Process operations (fork, execve -- SYS_FORK/SYS_EXECVE pass through
      to the host, no VM-level model; revisit with the threat model)
- [ ] Signal handling

---

## 6. DEVELOPMENT TOOLS 🟡

### 6a. GDB-style CLI debugger -- P0 per MISSING_CURRENTLY §5.1
      (src/debug/cli_debugger.{cpp,hpp}; spec: breakpoints, watchpoints,
      step/next/finish, expression eval, display, disassembly, backtrace)
- [ ] Execution control / breakpoints / inspection / modification /
      watchpoints / help+readline (full checklist in MISSING_CURRENTLY §5.1)

### 6b. REPL (src/repl.cpp)
- [ ] UNAVAILABLE in v0.1.0 (decision 4, G6). Spec work (audit vs
      MISSING_CURRENTLY §5.2: .load/.save/completion/dot-commands) deferred
      with the feature. Known bugs documented in G6, fixed when REPL returns.

### 6c. Hot reload / live code swapping -- P3
- [ ] File watching, incremental assembly, state preservation, rollback

### 6d. CLI test runner features
- [ ] --test-filter/--test-category/--test-parallel/--test-verbose/--test-junit;
      JSON/TAP output; parallel execution; result caching; coverage;
      cross-commit benchmark comparison

---

## 7. TESTING INFRASTRUCTURE 🟡 (MISSING_CURRENTLY §6.1)

- [x] ✅ Doc inconsistencies fixed (2026-12-01 pass): 138 registers, measured
      dispatchable counts, memory max 4 GB, stale test-count claims removed.
- [x] ✅ **CI runs unit (415) + asm (588) suites per push** (test.yml).
      Regression suites wired too (G4, 2026-12-10).
- [ ] P1 test gaps: conditional jumps (all flag combos), FPU (NaN/Inf/
      denormals/stack over-underflow), SIMD (float, edge values), memory ops
      (boundaries/unaligned), assembler codegen (all addressing modes,
      byte-accurate). NOTE (0086): G1 adds a fuzz/boundary suite for
      malformed bytecode; G3 adds flag-behavior tests.
- [ ] P2: arithmetic overflow/underflow edges, 64-bit range, stack
      over/underflow, parser error recovery, device I/O error conditions
- [ ] P3: bitwise shift edges, lexer unicode/escapes/line-endings
- [ ] Assembly test *execution* (currently only validates) -- ties into
      in_assembly_test_executor.hpp:205,260 TODOs

---

## 8. INSTRUCTION FUSION 🟡

- [x] ✅ Bug 1.3 fixed (5ad9840): fusion defers under pending WIDE prefix.
- [x] ✅ Flags divergence -> RESOLVED as G3(a) (shared mode-aware flag setters + golden-vector harness, 2026-12-10).
- [ ] Complete LOAD_IMM + arithmetic fusion / arithmetic + STORE fusion stubs
      (only if still worthwhile AFTER G3 -- measure first)
- [ ] More patterns: PUSH+CALL, MOV+MOV, INC/DEC+CMP; fusion benchmarking

---

## 9. DASM ASSEMBLER 🟡 (notes/dasm-next-steps.md -- mostly STALE, verify first)

- [ ] ⚪ Verify R8-R15 support + PUSH imm/PUSH mem + ELF64 output status;
      update the stale note
- [ ] 🟠 .macro / .endm preprocessor (roadmap Stage 2 remaining)
- [ ] 🟠 Stage 3: 59 gaps to production assembler quality (roadmap.md:19)

---

## 10. NATIVE CODEGEN / COMPILER 🟡

- [ ] ⚪ Reconcile NATIVE_COMPILER_PLAN.md with reality (banner exists; rewrite)
- [ ] Register allocator phases, remaining opcode translations, device I/O
      translation, optimization passes (plan doc detail)
- [ ] CMP/ADD 32-bit native fixes landed (see §1a) -- verify via G3 harness

---

## 11. DEMI LANGUAGE -- REMAINING 🟡

- [ ] 🟠 demi.toml project configuration (flagship Phase 4; POST-ALPHA per gate)
- [ ] Enhanced error messages with suggestions
- [ ] Parser error recovery + aggregation (ERROR_HANDLING_IMPLEMENTATION.md:425)
- [ ] Custom stdlib loading per project; language test suite + tutorials

---

## 12. FUTURE FEATURES ROADMAP 🟡

### HIGH
- [ ] Exception handling framework (8 skeleton tests waiting; VM-only today)
- [ ] Memory protection & bounds checking (2 tests waiting)
- [ ] ⚪ Signed comparisons (JG/JL/JGE/JLE) -- likely DONE, doc stale; verify

### MEDIUM
- [ ] Software interrupt system; enhanced stack ops (PUSHALL/POPALL);
      performance counters; debugging support; multi-core

### LOW
- [ ] Hardware interrupts · advanced SIMD · packed data · MMU · FPU
      enhancements · cryptographic ops

---

## 13. VM PERFORMANCE 🟡

- [ ] ⚪ Verify Weeks 1-4 items (threaded code, fusion, inlining) vs roadmap;
      close boxes
- [ ] Register allocation (weeks 5-6); prefetch/cache (week 7); branch
      prediction (week 8) -- NOTE (0086): speculative dispatcher was DELETED
      as a net loss (c7435ee); re-validate these items against reality
- [ ] Profile optimized VM + strategic VM-vs-native decision

---

## 14. EMBEDDING API / FFI 🔵

- [ ] Node.js / Rust / Python / Java / C# bindings + integration tests
- [ ] Official package distribution (PyPI, npm, NuGet)
- [ ] Fuzzing/boundary tests for FFI, syscall, file-I/O boundaries
      (G1's fuzz suite is the seed)
- [ ] Thread-safety/isolation tests for parallel engine instances

---

## 15. DOCUMENTATION ACCURACY 🟡

- [ ] OPCODE_STATUS.md vs IMPLEMENTATION_STATUS.md vs MISSING_CURRENTLY.md
      disagree (64-bit op counts, test counts, extended-register counts) --
      OPCODE_STATUS is source of truth; align the rest
- [x] ✅ FPU_REFERENCE conflicts resolved (2026-12-01)
- [x] ✅ README test counts unified; removed-feature references cleaned
- [x] ✅ README vs CHANGELOG benchmark-number drift -> G7 (one JSON, one
      generator: benchmarks/stamp_results.py; stamped views cannot drift)
- [ ] ROADMAP: prune contradictory "Current Status" sections to one
- [ ] docs/development/*: add status banners or archive dead docs
- [x] ✅ TODO.md full re-audit vs live tree (2026-12-10, session 0086):
      predictive-dispatcher items closed (c7435ee), 0x42 fallback closed,
      CMP fix closed, bounds-validation unconditional, demi_engine_is_valid
      exists, this file restructured with the release gate (§0)

---

## 16. PROJECT PROMOTION 🟢 (docs/PROMOTION_PLAN.md)

### Phase 1 -- Polish
- [ ] GitHub Discussions, topics, pinned good-first-issues, demo GIF, board,
      social-preview.png, green CI badges
### Phase 2 -- Launch (after §0 gate + §15 are green)
- [ ] Show HN · Reddit · X · Lobsters · Dev.to · Discord
### Phase 3 -- Content
- [ ] Blog posts, demo video, tutorials, VM-vs-QBE/Cranelift comparison
### Phase 4/5 -- Community
- [ ] CONTRIBUTORS.md, Hacktoberfest, FUNDING.yml, WASM playground, website

---

## SUGGESTED WORK ORDER (2026-12-10)

1. ~~**G4** CI regression wiring + harness fail-on-mismatch~~ DONE (2026-12-10)
2. ~~**G3(a)** fusion flags fix~~ DONE; ~~**G3(b)** golden-vector harness~~
   DONE (2026-12-10)
3. ~~**G2** 64-bit default + DBC1 flag~~ DONE (2026-12-10); follow-ups:
   64-bit interrupt-frame coverage, inc64_in_loop under -x86 (pre-existing)
4. ~~**G1** load-time bytecode validation + fuzz tests~~ DONE (2026-12-10)
5. ~~**G6** REPL flag disabled + docs scrub~~ DONE (2026-12-10)
6. ~~**G7** harness timing fix, then stamp README/CHANGELOG from one JSON~~
   DONE (2026-12-10)
7. ~~**G5 + G8 + G9** fd policy, hygiene sweep, split debug/release output~~
   ALL DONE (2026-12-10) -- the v0.1.0-alpha release gate (section 0) is
   fully cleared: G1-G9 done.
8. Post-alpha: §1a DEBUG migration -> §4 stdlib Phase 3 -> §11 demi.toml
9. v0.1.1-alpha (first patch; work on develop, merge to main + tag):
   dynamic-array defect (R3 -- DONE 2026-12-19, record below),
   CWD-dependent library resolution (DONE 2026-12-19 -- T4, TODO 18),
   native codegen gaps (DONE 2026-12-19 -- records below), DEBUG 0x42
   migration, SYS_CREAT (DONE 2026-12-19, §5), FPU constant loads
   (DONE 2026-12-19, record below), DASM Stage 2 (DONE 2026-12-19, §3e),
   directive parity audit (DONE 2026-12-19, record below), section-7 P1
   coverage push.
   Detailed plan: ~/Documents/demi/v0.1.1-alpha-roadmap.md (not in
   repo; not present on this machine as of 2026-12-19 -- R3 was done
   repro-first).
   R3 DONE (2026-12-19, repro-first): VM grow-on-null appends copied
   the whole array to a fresh bump allocation on every out-of-bounds
   write and leaked the old block -- ~4N^2 heap bytes, OOM at a[494]
   interleaved in the 1MB heap (repro syscall_array_growth_interleaved,
   red at a[494]). Fix: geometric capacity host-side
   (CPU::array_capacity_, data addr -> reserved slots; the [arr-4]
   header stays the logical length, so GET/LEN/for-in readers and the
   native backend's header layout are untouched). Writes inside the
   reserved slack are in-place with no allocation; growth beyond cap
   doubles, with an exact-size fallback when the geometric size would
   not fit, so the old reach is never lost. Interleaved appends now
   copy O(log n) times per array (~4KB per array at N=600, was OOM at
   494); the measured envelope moves from ~494 to ~49,100 interleaved
   entries in the 1MB heap (probe: N=50000 OOMs at b[49118]); the
   committed test pins N=10000. Native keeps exact-size growth (tracked
   in the native-gaps item above). Gates: Windows + WSL2 -t 454/454, -at
   571+17skip/588, zero warnings; regression_demi 38/38 (VM + native),
   regression_dynamics 8/8. Benchmark kernel comments (alg_matrix,
   alg_sort_bubble) updated; kernel sizes unchanged (native parity +
   stamped-results comparability).
   Native gaps DONE (2026-12-19, probe-first -- the out-of-repo plan
   doc is unavailable, so each sub-item was verified with a compiled
   and executed probe before being touched):
   - HALT exit + .data loading: verified already working (exit codes
     propagate through SYS_EXIT R3 natively; .data labels load from the
     bytecode image; fall-off-end exits 0). No code change needed.
   - I/O opcodes: two defects. (a) VM: IN/INB/INW/INL/INSTR stored
     results into the legacy 32-bit shadow (get_registers()), which
     nothing reads back during execution, so every port read vanished
     (probe: IN RAX,0x02 from the counter device returned stale register
     contents); OUTW/OUTL read their source registers from the same
     shadow. Fixed: all I/O handlers use set_register_mode_aware /
     get_register_mode_aware (live register file). Regression
     io_port_register_semantics (red: expected 42, got 0). (b) Native:
     every I/O opcode on a non-console port emitted int3 and crashed
     (SIGTRAP). Fixed: unattached ports follow the VM DeviceManager
     contract -- reads yield 0, writes ignored; INSTR implemented for
     console ports (read-length, content discarded like the VM).
     Known divergences: attached VM devices (counter 0x02, timer,
     file, ramdisk, gfx) have no native counterpart; port 0x00 is a
     native-only stdin/stdout alias; PUSH_ARG/POP_ARG/PUSH_FLAG/
     POP_FLAG still emit int3 natively (unused by the language and
     corpus).
   - PUSH/POP VM-stack parity: native PUSH/POP used the native machine
     stack, which the VM RSP never observed -- programs reading pushed
     values through VM stack addresses (MOV RCX, RSP + write) got zeros
     (probe pz1). Fixed for x64: PUSH/POP move 32-bit values through VM
     memory with the SP kept in the R4 slot (matches VM width and
     addressing; the language's balanced PUSH R5/POP R5 frame pairs are
     unaffected). 32-bit native target keeps native-stack pairs. Known
     divergence: VM CALL/RET move the VM stack across calls, native
     CALL/RET keep return addresses on the native stack.
   - Tests: io_port_register_semantics (unit, 455 total),
     disa_compiler_out_nonzero_port re-pinned to no-int3,
     examples/x64/io/unattached_ports.asm (VM + native identical
     output, regression_x64.sh 51+3skip). Gates: Windows + WSL2 -t
     455/455, -at 571+17skip/588, zero warnings; regression_demi 38/38,
     regression_dynamics 8/8, regression_x64 51+3skip.
   Still out: stdlib Phase 3 (v0.1.2), demi.toml (v0.1.3+), SIMD, REPL.
   FPU constant loads DONE (2026-12-19, probe-first): FLDZ/FLD1/FLDPI
   failed with "Unknown instruction" (lexer + encoder plumbing existed
   since the scaffold, but mnemonic_to_opcode had no entries) and
   FLD 3.5 failed with "Unknown directive: .5" (the lexer stopped
   numbers at '.'). The ISA table is full (256 entries, no duplicate
   bytes), so the constants lower to the FLD-imm64 encoding (0xA0 0x02
   + IEEE-754 double) that the VM and native translator already
   implement -- no new opcodes, census unchanged. Fixes: (a) lexer
   parse_number consumes a base-10 fraction (digit+'.'+digit; a
   leading-dot .5 stays a directive token; "3." unchanged); (b)
   FLDZ/FLD1/FLDPI registered in mnemonic_to_opcode (FLD's opcode) +
   a new enc_fpu_const encoder + pass-1 size 10 (labels desync
   otherwise); (c) enc_fpu_ldst/enc_fpu_arith accept FloatExpression
   operands (ImmediateExpression would truncate the fraction).
   Found while probing (fixed in the same change):
   - FISTP truncation parity: the VM converts with static_cast
     (truncate toward zero), the native x87 path kept the default
     round-to-nearest control word (probe: pi*1e6 stored 3141593
     natively vs 3141592 on the VM). Fixed: the native FIST/FISTP
     bracket now saves the guest control word, sets RC=truncate
     (or 0x0C00), stores, and restores; a first draft had the FSTCW
     ModRM wrong (D9 /3 = FSTP m32 instead of /7) and SIGFPE'd --
     unmasked exceptions from loading half a float as a control word.
   - LOADEX/STOREX native: translate_load/store_imm ignored the
     imm64 address operand entirely (LOADEX loaded one byte from
     [rsi+0], probe ldprobe) -- LOAD <r64>,label is rewritten to
     LOADEX by the assembler, so every label load/store through a
     64-bit register was broken natively (fpu_showcase's LOAD-based
     checks silently failed; its regression grep only covered a
     pre-LOAD step). Fixed: both cases now read the address and use
     the REX.W (64-bit) load/store forms.
   Tests: assembler_fpu_constant_loads (unit, 457 total; byte-exact
   FLDZ/FLD1/FLDPI/FLD 3.5/FADD 2.5 encodings + float-literal
   rejection outside FPU operands), examples/x64/fpu/constants.asm
   (float literals, truncation at .5, FLDPI roundtrip, FLDZ/FLD1;
   regression_x64.sh entry, VM + native identical output). Gates:
   Windows + WSL2 -t 457/457, -at 571+17skip/588, zero warnings;
   regression_demi 38/38, regression_dynamics 8/8, regression_x64
   53+3skip.
   Directive parity audit DONE (2026-12-19, probe-first -- full record in
    notes/directive-parity-audit.md): every lexer-registered directive
    classified by actual behavior, then a VM-vs-native probe matrix (data
    before/after code, .word/.dd/.quad byte layout, .fill LE-per-unit,
    .org/.align label arithmetic) ran with identical verdicts on both
    targets. Two real gaps: .asciz and .zero were lexer-registered AND
    documented (docs/usage/DASM.md Data Directives, QUICK_REFERENCE.md)
    but had no assembler handler -- "Unknown directive" despite the docs.
    Fixed by aliasing: .asciz -> handle_string_directive, .zero ->
    handle_skip_directive (zero fill), pass-1 size accounting added for
    both so following labels stay correct. Pinned by
    assembler_zero_asciz_directives (unit, byte-exact incl. pass-1/2
    agreement). Remaining lexer-registered-but-unimplemented (error
    loudly, correct behavior): .function .end .type .size .comm --
    backlog. Test-block-only directives (.timeout .benchmark .warmup
    .iterations .measure ...) error standalone by design; verified in
    context via tests/directives.test.asm.

---

## 17. DEBUGGABILITY 🟠 (2026-12-10 audit; verified live with GDB 15.1)

VM-side debugging is strong (cli_debugger 1,130 lines: breakpoints with
conditions, watchpoints, step/next/finish/until, disassemble, RBP-chain
backtrace, register/memory set; plus --debug-step, trace logging, --hexdump,
.lst, opcode profiler, sanitize build). Native-side GDB/decompiler support
is broken at the last mile:

- [x] ✅ **D1. DWARF section names lack the leading dot** -- RESOLVED
      2026-12-10 (G9). Root cause: the hand-written shstrtab name offsets
      were off by one (name_symtab=18 where ".symtab\0" starts at 17),
      stripping the leading dot from every name readelf/gdb saw. The
      shstrtab is now built programmatically (add_name helper returning
      offsets) so the class of bug is gone; readelf shows .text/.symtab/
      .debug_info/... and gdb resolves symbols.
- [x] ✅ **D2. .dem -> native emits EMPTY debug info** -- RESOLVED
      2026-12-11. The IR generator now records a bytecode-offset -> source
      line map (one entry per generated VM instruction, backfilled per
      statement from the AST's line stamps; sorted ascending) shipped in
      CodegenResult::line_map and threaded through compile_program by
      native_compiler.cpp. The disa DWARF lookup upgraded to a binary
      search (full per-instruction coverage made the linear scan O(n^2)).
      Verified: fib.dem -g produces non-empty .debug_line/.debug_info;
      gdb resolves examples/demi/fib.dem lines (`list`, `break fib.dem:N`,
      source-annotated backtraces `fib () at fib.dem:10` from
      `main () at fib.dem:16`).
- [x] ✅ **D3. One symbol for the whole image** -- RESOLVED 2026-12-10 (G9).
      The symtab now carries `_start` (the runtime stub, == the ELF entry
      point, so `break _start` breaks at the real entry), `demi_main` (the
      compiled program), and one FUNC symbol per function boundary:
      compiler-recorded CALL-target native offsets (DISAToX86Compiler::
      function_native_entries) matched against assembler labels (.asm) or
      IR symbol_offsets (.dem), sized to the next boundary. Verified with
      gdb (`info address fib` resolves through the G9 companion) and
      readelf.
- [ ] 🟡 **D4. No .eh_frame / CFI** -- backtraces rely on frame-pointer
      heuristics (prologues push rbp -- verified in disassembly). Emit
      minimal CFI or document FP-only unwinding.
- [x] ✅ **D5. Crash stub lacks state** -- RESOLVED 2026-12-11. The
      hand-assembled fault handler now prints the full integer-register
      dump (rip first, then r8-r15/rdi/rsi/rbp/rbx/rdx/rax/rcx/rsp in
      ucontext gregs order) read from the ucontext the kernel hands the
      SA_SIGINFO handler, plus the signal-specific message and exit code
      as before. The handler is straight-line code with no stack usage
      (safe on stack-overflow faults), staging hex output in a per-blob
      scratch buffer; shared hex-digit/offset tables live after the five
      blobs. Dumped rip symbolizes against the G9 debug companion
      (`demi_main + N` via gdb). ALSO FIXED en route: the crash blob was
      never mapped -- p_filesz covered only stub+code, so the handler's
      reads/writes of its own tables hit unmapped memory (the old handler
      silently EFAULT'd on its message write and exited 139 with no
      output; the "silent 139" was this bug), and the blob_base
      arithmetic missed the push/pop rsi pair around the rt_sigaction
      registrations (handler vaddrs one byte early).
- [ ] 🟡 **D6. PT_DYNAMIC/section mismatch** -- readelf errors "no .dynamic
      section in the dynamic segment" on Demi native binaries; GDB tolerates
      it, other tooling may not. Align program headers and section headers.
- [ ] 🟡 Related tooling bug found during testing: library resolution is
      CWD-dependent -- from outside the repo root, the installed stdlib
      manifest wins (native_compiler.cpp:56-70) and stale installed copies
      make `-A x.dem -o out` fail with 0xE501. Sync installed libs or prefer
      the dev tree when it exists.

Decompiler suitability: VM bytecode IS the IR (trivially analyzable:
--hexdump, debugger disassemble, DBC1 provenance + .comment marker). Native
ELFs decompile as one blob until D3/D4 land; callee prologues (push
rbp/mov rsp,rbp) make function boundaries pattern-recoverable.

---

## 18. WINDOWS PLATFORM SUPPORT 🟡 (started 2026-12-18, post v0.1.0-alpha)

Design note for slices 2-3: docs/development/WINDOWS_PLATFORM_PLAN.md
(ABI boundary analysis B1-B5, COFF64 writer spec, work breakdowns).
Version scoping (v0.1.x vs later) is a maintainer call.
UPDATE 2026-12-19: roadmap.md now has a "Recent Milestone: Windows
Platform Support" section summarizing slices 0-2 (shipped, with commit
hashes and gate numbers) and planning slices 3-6 (PE executables, gfx
via GDI, syscall parity matrix, release engineering) with scope,
acceptance criteria, and dependencies. Section 18 stays the append-only
record of what actually landed; the design note stays the spec.

- [x] ✅ **Slice 0: MSYS2/MinGW-w64 build + test parity** -- DONE 2026-12-18
      (cf85b0a): Makefile OS auto-detect, syscall -ENOSYS stubs, /dev/null
      -> NUL, VFS root-directory jail fix, dlfcn shim over LoadLibrary,
      ERROR enum guards, docs wording. Gate: -t 447/447 + -at 571+17skip/588
      on both Windows and WSL2 (gcc 13.3), zero warnings on Linux.
- [x] ✅ **Slice 1: Windows CI + per-platform build dirs** -- DONE
      2026-12-18: .github/workflows/windows.yml (MSYS2 UCRT64, -ut/-at with
      the same summary parsing as test.yml, vacuous-pass guard); objects
      moved to build/<platform>/<profile> so hosts build side by side;
      develop added to workflow triggers. First Actions run pending push.
      UPDATE 2026-12-19: first push ran all four workflows -- Windows Tests
      failed at checkout: stdlib/src/gfx/con.asm is a reserved DOS device
      name (CON), uncreatable by stock Win32 git, so every fresh Windows
      clone/runner was broken. Renamed to console.asm (9480774); all other
      suites (C/C++ CI, Test Suite, flawfinder) green on 4b08fd6.
      UPDATE 2026-12-19: re-run green -- all four workflows pass on eb1f06e,
      including the first successful Windows Tests run (MSYS2 UCRT64 build
      + 451 unit + 571+17skip/588 assembly on the GitHub runner). Slice 1
      CI loop closed.
- [x] ✅ **Slice 2: VM-mode stdlib on Windows** -- DONE 2026-12-19 -- ABI fixes (B1/B2: the
      call_extern_shim MS-callee-saved hazard, SysV-entry thunks for the
      ABI block) MUST land before any .dll; then COFF64 object writer,
      make stdlib -> .dll, library resolution portability (.dll/.so,
      USERPROFILE, ; separator) folded with the CWD-resolution fix (D6).
      UPDATE 2026-12-19: B1/B2 EXTCALL ABI hardening landed (97373f3).
      T2 COFF64 relocatable object writer DONE (0b4fd88): X86ObjectFormat
      (ELF | COFF, ELF default), COFF64ObjectWriter + section_payload.hpp
      hoist, 2 unit tests (COFF structure + PcRelative8 rejection). REL32
      addend convention verified against MinGW GAS and an end-to-end gcc
      link; ELF64/ELF32 output byte-identical A/B on WSL (8+2 examples).
      Remaining: T3 (--shared -> .dll, CLI/main.cpp seam), T4 (library
      resolution portability, folds D6), T5 (end-to-end fib.dem).
      UPDATE 2026-12-19: T3 DONE (d33ac10) — --shared emits COFF on
      Windows and links libdemi_stdlib.dll (282 auto-exported symbols,
      no .def); preprocessor predefines __PLATFORM_WINDOWS__/LINUX__,
      gfx.asm skips the X11 module on Windows (Linux .so byte-identical,
      cmp-verified); loader prefers the .dll over a stale ELF .so.
      T3 acceptance: alg_fib_iter.dem prints "done" on the Windows VM
      through LoadLibraryA + the EXTCALL thunks. T4 DONE (this update):
      find_library roots complete — ';' separator, USERPROFILE fallback,
      %LOCALAPPDATA%\Demi\lib\libraries install root; make install
      per-user PREFIX (forward-slashified: unquoted backslashes are sh
      escapes — they mangled C:\Users\... into a phantom path);
      install-stdlib copies src/ recursively (native compile needs the
      sub-namespace .asm) + $(STDLIB_NATIVE); D6 folded — native
      compilation resolves the installed stdlib from any CWD (proven
      from C:\). install.ps1: irm | iex installer for Windows
      (ASCII-only — PS 5.1 tokenizes BOM-less files in the ANSI
      codepage); install.sh redirects Windows users to it. Fixed: the
      .dem native-compile path discarded compile_dem_to_native's return,
      so E501 failures exited 0 — had_failure_ now set (exit 1).
      Gates: Windows + WSL2 -t 452/452, -at 571+17skip/588, zero
      warnings (WSL forced rebuild), Linux .so and install paths
      unchanged. T5 DONE (this update): gated end-to-end regression
      language_stdlib_vm_end_to_end — inline fib.dem through the full
      frontend, VM run with EXTCALL into the loaded artifact, exact
      output asserted (0 1 1 2 3 5 8 13 21 34 55). New unit-side skip
      facility (TestContext::skip / TestSkip; "⊘ N test(s) skipped:"
      summary line mirroring the assembly suite, skips never failures);
      both workflows' unit parsing subtracts skips; windows.yml now
      builds the stdlib so the test runs for real on the Windows runner.
      Verified: 453/453 on Windows (DLL) + WSL (.so), 571+17skip/588
      unchanged, skip path exit 0. Slice 2 complete.
- [ ] 🔵 **Slice 3: native Windows executable output (PE)** -- route A
      (COFF .obj + MinGW link + MS stub C file) recommended first;
      self-contained PE emitter (route B) only if standalone-ness is
      required. INT 0x80 runtime needs a Win32 lowering or -ENOSYS parity.
- [ ] 🔵 **Slice 4: gfx via Win32 GDI; regression scripts portable**.
