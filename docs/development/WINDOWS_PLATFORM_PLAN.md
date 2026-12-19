# Windows platform plan: VM-mode stdlib, ABI boundaries, native output

> Design note, 2026-12-18 (post `cf85b0a`, before any slice-2/3 implementation).
> Scope: the two remaining Linux-only runtime surfaces — VM-mode stdlib loading
> (EXTCALL via the shared stdlib object) and native Windows executable output —
> plus the shared prerequisite (COFF64 object emission). Slice 1 (MSYS2 build +
> CI, `.github/workflows/windows.yml`) is handled separately.
> Line references are against `develop` at this date; re-verify before acting.

---

## 1. Where the host↔guest boundaries actually are

All Demi-compiled x86-64 code (the stdlib blob, every natively compiled `.dem`)
uses the **SysV convention** (`src/codegen/disa_compiler.cpp:566`: RDI/RSI/RDX/RCX
carry the first four arguments; RSI doubles as the VM memory base). A Windows
host binary is compiled by MinGW-w64 g++ with the **MS x64 convention**
(RCX/RDX/R8/R9; shadow space). The pipelines cross between the two exactly here:

| # | Direction | Site | Mechanism |
|---|---|---|---|
| B1 | VM host → stdlib blob | `src/engine/cpu.cpp:1058` `call_extern_shim` | register-asm call, SysV arg regs, r14 = ABI block, r15 = VM memory base |
| B2 | stdlib blob → engine | `stdlib/src/common.asm:19-30` `stdlib_emit` | `JMP R10` through `[r14+0]` (RDI=host ptr, RSI=len) and `[r14+8]` f32 formatter (`src/language/codegen/stdlib_loader.cpp:18`) |
| B3 | native program → stdlib blob | `src/codegen/disa_compiler.cpp:2467` `emit_extern_call` | blob-to-blob; both sides disa-SysV; r14 = NULL, r15 = VM memory base |
| B4 | stdlib blob → kernel | `stdlib/src/common.asm:31-35` `stdlib_emit_raw` | raw `SYSCALL` (SYS_write) — Linux-only, must never execute on Windows |
| B5 | native program → kernel | `src/codegen/disa_compiler.cpp:2519` `emit_int80_runtime` | raw `syscall` instructions — Linux-only lowering |

### Pre-emptive bug: B1 is not MS-ABI-safe (fix before the .dll lands)

`call_extern_shim` (`cpu.cpp:1061-1068`) binds RDI ("D") and RSI ("S") as
asm **inputs** and clobbers only r8-r11 + memory. Under SysV, RDI/RSI are
caller-saved, so the blob may trash them freely. Under MS x64 they are
**callee-saved**, so the shim's callers (all of the engine, compiled by MinGW)
rely on them surviving — and GCC will not save them because they are declared
inputs, not clobbers. A working .dll would still corrupt host state across
every EXTCALL.

Fix (single function, works on both platforms — clobbering extra registers is
harmless under SysV): drop the input constraints for RDI/RSI/RDX/RCX; pass the
four args as stack/local operands and load them inside the asm; declare
`"rdi","rsi","rdx","rcx"` clobbered; save/restore RDI and RSI around the call;
maintain the SysV invariant `rsp % 16 == 0` immediately before
`call *fn` (the blob's SSE code, e.g. the `_dl_open movdqa` class noted at
`disa_compiler.cpp:2484-2488`, depends on it). r14/r15 stay hard-register
bindings — they are callee-saved in both conventions and the blob preserves
them (`common.asm:9`).

### B2 fix: SysV-entry thunks in front of the engine ABI block

`stdlib_abi_block()` (`stdlib_loader.cpp:27-35`) stores addresses of two
MS-ABI C++ functions (`stdlib_emit_stdout`, `stdlib_format_f32_bits`); the
blob invokes both with SysV args. On `_WIN32`, the block must store
inline-asm **SysV-entry thunks** that shuffle to MS and call the real
functions:

- emit: entry RDI=host, RSI=len → `mov rcx, rdi; mov rdx, rsi; sub rsp, 0x28; call real; add rsp, 0x28; ret`
- format: entry RDI=bits, RSI=buf, RDX=cap → `mov r8, rdx; mov rdx, rsi; mov rcx, rdi; sub rsp, 0x28; call real; add rsp, 0x28; ret`

No additional register saves are needed in the thunks: MS-nonvolatile
(RBX,RBP,RDI,RSI,R12-R15) is a superset of the SysV callee-saved set the blob
relies on, and RAX is the return register in both conventions. The `POP RBP`
+ `JMP R10` tail-call in `stdlib_emit` is convention-agnostic (both ABIs see
`rsp % 16 == 8` at function entry), so the blob's side needs no change.

Note the existing comment "the auto-inserted prologue pushed rbp — undo it"
(`common.asm:27-29`): this tail-jump contract must survive the .dll build
unchanged — it is pinned by behavior, not by a struct.

### B4/B5 on Windows

`stdlib_emit_raw` executes a raw `SYSCALL` with Linux numbers; on Windows user
mode this is undefined behavior (stable syscall numbers do not exist). The
engine already installs the ABI block whenever externs resolve
(`src/main.cpp:2155`), so VM mode is safe once the block entries are
MS-callable. For native PE output, `emit_extern_call` must stop hard-coding
r14 = NULL (`disa_compiler.cpp:2480`) and load r14 from a fixed
image-relative slot that the PE entry stub writes at startup — the stub's
emitter pointer replaces the raw-write fallback.

---

## 2. COFF64 object writer (slice-2 keystone)

Mirror `Assembler::ELF64ObjectWriter::write_object`
(`src/assembler/elf64_writer.hpp:11-18`, `elf64_writer.cpp:195`) over the same
`IRProgram` / `IRRelocation` model (`src/assembler/ir.hpp:18-40`). Same
sections (Text/Data/Bss/Rodata → `.text` RX, `.data` RW, `.rdata` R, `.bss`
RW-NODATA), same symbol bindings (Local/Global/External), same relocations —
but the COFF encoding differs:

| `IRRelocationKind` | ELF64 | COFF x64 |
|---|---|---|
| Absolute64 | R_X86_64_64 | `ADDR64` (type 1) |
| Absolute32 | R_X86_64_32 | `ADDR32` (type 2) |
| Absolute32S | R_X86_64_32S | `ADDR32` (type 2) — see audit below |
| PcRelative32 | R_X86_64_PC32/PLT32 | `REL32` (type 4) |
| PcRelative8/64 | R_X86_64_PC8/… | not expressible — writer errors (REL32_1.._5 only adjust addends) |
| SectionRelative | — | `SECREL` (type 11) |

Implementation audits (done, T2):

- **Absolute32S is unreachable.** `adopt_memory_operand`
  (`x86_backend.cpp:89-90`) computes
  `(is64 \|\| is_pc_relative) ? PcRelative32 : (is64 ? Absolute32S : Absolute32)`
  — every `is64` case takes the outer arm, so the inner `Absolute32S` branch is
  dead. 64-bit `[sym]` is deliberately lowered as RIP-relative with
  `addend = displacement − 4` (x86_backend.cpp:241/259). The COFF writer maps
  Absolute32S → ADDR32 defensively; no code change to the lowering (changing
  it would alter ELF output and is out of T2 scope).
- **Addend placement.** COFF has no RELA side table — the addend lives in the
  section bytes at the relocation site. Empirically verified against MinGW
  `as` (pe-x86-64) and a linked image: GAS writes field 0 for `call foo` and
  the linked displacement is `target − (site + 4)`, i.e. **GNU ld applies −4
  implicitly for REL32**. Therefore the writer stamps
  `field = addend + 4` for REL32 (the IR addend already carries the −4 that
  ELF RELA stores explicitly: x86_backend.cpp:1444/1450) and
  `field = addend` for ADDR64/ADDR32/SECREL. Long symbol names use the
  4-zero-bytes + binary-uint32 string-table-offset form (verified against GAS
  — not the `/NNN` ASCII form). Section symbols are emitted with format-5 aux
  records (GAS does the same).
- The golden `stdlib.asm → COFF` structural test is deferred to T3: the
  `gcc -shared` link is the strongest structural check, and T2's synthetic
  unit tests already cover header/sections/symbols/relocs/addend stamping
  byte-structurally.

Emission checklist for `src/assembler/coff64_writer.{cpp,hpp}`: COFF header
(machine 0x8664, ≤32k sections), section table with correct characteristics
and 16-byte alignments, symbol table with aux records for section symbols,
per-section relocation tables. Keep it relocatable-object-only — the same
object feeds both the `--shared` link (slice 2) and the future `.exe` link
(slice 3), exactly like the ELF `.o` does today.

---

## 3. Slice 2 — VM-mode stdlib on Windows (work breakdown)

Ordered; each step keeps `-t` + `-at` at 0 failures.

- **T1 — B1/B2 ABI safety** (`cpu.cpp`, `stdlib_loader.cpp`): the shim fix and
  the two `_WIN32` thunk entries. Tests: unit tests that install host-compiled
  stub externs through `set_extern_symbols` and call them via EXTCALL (output +
  no-crash on both hosts); the real-blob path is covered by T5.
- **T2 — COFF64 writer** (`src/assembler/coff64_writer.{cpp,hpp}`): structural
  unit tests — header fields, section characteristics, symbol table shape,
  every relocation kind the lowering emits (golden: assemble
  `stdlib/src/stdlib.asm` → COFF, parse and assert byte-structurally).
- **T3 — `--shared` on Windows** (`src/main.cpp:2254-2292` branch + `Makefile`
  `stdlib` target at 351-354): write the COFF `.obj`, link with
  `gcc -shared -o libdemi_stdlib.dll obj`. Verify mingw auto-export of the
  blob's `.global` symbols; fall back to an explicit `.def` file if not.
  DONE 2026-12-19: `DemiAssembler::set_object_format` threads COFF through
  the `X86_64` backend (`emit_executable` hard-errors for COFF — image
  output is slice 3); main.cpp selects COFF under `_WIN32` only, defaults
  the output to `.dll`, and double-quotes the linker command (cmd.exe does
  not honor single quotes). Auto-export confirmed: 282 symbols, no `.def`
  needed. One stdlib source change was required: `gfx/win.asm` externs
  `dlopen`/`dlsym` with no Windows loader equivalent and a PE DLL cannot
  carry undefined symbols — the preprocessor now predefines
  `__PLATFORM_WINDOWS__`/`__PLATFORM_LINUX__` and `gfx.asm` skips the X11
  module on Windows (Linux `.so` byte-identical, verified by rebuild+cmp).
  VM side: the loader prefers the `.dll` variant of the manifest's
  `native` name (a stale ELF `.so` under `build/` must not shadow it).
  Acceptance: `alg_fib_iter.dem` prints `done` on the Windows VM through
  `LoadLibraryA`+`GetProcAddress` and the EXTCALL ABI thunks (97373f3).
- **T4 — library resolution portability** (`library_manager.cpp`): try `.dll`
  then `.so` for the manifest's `native` field (do not fork the manifest
  itself); `DEMI_LIBRARY_PATH` `;` separator on Windows (`:71`); `USERPROFILE`
  fallback for `HOME` (`:80`); bare-path matching recognizes `.dll`
  (`:144-147`). Fold in the CWD-dependent resolution bug
  (`native_compiler.cpp:56-70`, TODO D6/§v0.1.1) — same subsystem, one change.
  PARTIAL 2026-12-19 (rode with T3): `.dll`-preferred manifest resolution
  and bare-path `.dll` matching landed; `;` separator, `USERPROFILE`
  fallback, and the D6 fold remain.
  DONE 2026-12-19: `find_library` roots are now complete — Windows
  splits `DEMI_LIBRARY_PATH` on `;` (a `:` split breaks drive letters),
  falls back `HOME` → `USERPROFILE`, and searches the `make install`
  root `%LOCALAPPDATA%\Demi\lib\libraries`; `make install` on Windows
  targets the same per-user prefix (`PREFIX` forward-slashified —
  unquoted backslashes in recipes are escape characters for the sh
  that runs them, which mangled `C:\Users\...` into a phantom
  drive-relative path). `install-stdlib` copies `stdlib/src` recursively
  (native compilation needs the sub-namespace .asm files) and installs
  `$(STDLIB_NATIVE)` (.so/.dll). D6 folded in: the native compiler's
  `find_library_source` shares these roots, so `demi -A prog.dem -o out`
  resolves the installed stdlib from any CWD (proven from `C:\`).
  `install.ps1` gives Windows the curl-flow installer (ASCII-only: PS 5.1
  reads BOM-less files in the ANSI codepage and multi-byte punctuation
  breaks tokenization); `install.sh` redirects Windows users to it.
  Fixed en route: the `.dem` native-compile path discarded
  `compile_dem_to_native`'s return value, so failures exited 0 —
  `had_failure_` is now set (E501 exits 1).
- **T5 — end-to-end**: `examples/demi/fib.dem` runs on the Windows VM with
  real console output; add a gated regression (deterministic skip when
  `stdlib/build/libdemi_stdlib.dll` is absent) so CI on both runners exercises
  it whenever the stdlib is built.
  DONE 2026-12-19: `language_stdlib_vm_end_to_end` (unit suite) compiles an
  inline fib.dem through the full frontend, then runs it on the VM with
  EXTCALL into the loaded artifact, asserting the exact console output
  (`0 1 1 2 3 5 8 13 21 34 55`). Skip gate = `load_library_symbols`
  failure (artifact absent), via the new `TestContext::skip` /
  `TestSkip` facility: skips count separately (`⊘ N test(s) skipped:`
  line mirroring the assembly suite), never as failures. CI: both
  workflows' unit parsing now subtracts skips, and windows.yml builds
  the stdlib (`make stdlib`) so the test runs for real on the Windows
  runner — a stdlib build failure fails the workflow instead of
  silently skipping. Verified: 453/453 on Windows (DLL) and WSL (.so);
  skip path proven by hiding the artifact (exit 0, skip listed).

Docs after slice 2: README "Linux-only surfaces" row loses the VM-stdlib entry
(gfx, regression scripts, install.sh remain); AGENTS.md platform matrix;
`docs/CROSS_REFERENCE.md` row for the loader; TODO.md new workstream §18
entries (Windows platform support) with status markers — append, never rewrite.

## 4. Slice 3 — native Windows executables

- **Route A (recommended first): COFF `.obj` + MinGW link.** New
  `AssemblyTarget::X86Pe64` (`src/config.hpp:75-79`); DASM dispatch; a small
  stub C file (MS `_start`: GetStdHandle/WriteFile for stdout, ExitProcess,
  argv plumbed into the VM+0x1FF0 protocol `cpu.hpp:515-519`, r14 ABI slot
  written before entry). The platform linker produces correct PE headers and
  CRT conventions — same "hand it to the linker" precedent as `--shared`.
- **INT 0x80 runtime on PE**: lower the syscall subset the stdlib and examples
  actually use (write/exit/open/read/...) to Win32 API calls in the stub;
  everything else returns the same `-ENOSYS` policy as VM mode. Mirror the
  documented-gap style of the port (AGENTS.md platform matrix).
- **`-g` on PE**: warn/error initially — hand-emitted DWARF plus the G9
  `.gnu_debuglink` split do not map to PDB conventions.
- **Crash stub**: the D5 `rt_sigaction` blob is Linux-only. Out of v0.1.1
  scope (documented gap); a `SetUnhandledExceptionFilter` in the stub C file
  is a cheap later win.
- **Route B (deferred)**: fully self-contained PE64 emitter with a kernel32
  IAT (GetStdHandle/WriteFile/ExitProcess), mirroring `elf_emitter.cpp` —
  only if producing executables without any external toolchain becomes a
  requirement.

## 5. Risks

1. ~~`Absolute32S` → COFF gap~~ **Resolved (2026-12-18 audit):** Absolute32S is
   unreachable from the current x64 lowering (see §2); the writer maps it to
   ADDR32 defensively. The real convention risk was the REL32 implicit −4 in
   GNU ld — verified empirically and encoded in the writer's field stamping.
2. Stack alignment across the shim → blob → thunk chain (SSE `movdqa`
   requirements on both sides).
3. MinGW `-shared` export policy (auto-export vs `.def`).
4. Manifest `native` field is a single string — keep resolution logic in
   `library_manager`, not per-platform manifests.
5. GitHub Windows runner build time (~4 cores; full rebuild may take 10-20
   min) — `windows.yml` timeout is 45 min; measure on first run.
6. The CRLF worktree on this host (autocrlf=true) — regression scripts run
   from WSL break until the separate `.gitattributes` renormalization lands.

## 6. Open questions for the maintainer

- PE route A (linker-assisted) vs B (self-contained): recommend A for
  v0.1.x, revisit B only with a concrete standalone-distribution requirement.
- SEH-based crash dump: in or out of v0.1.1? Recommended: out, documented.
- Should `install.sh` get a Windows counterpart (`install.ps1`) in slice 2
  or defer to packaging?
