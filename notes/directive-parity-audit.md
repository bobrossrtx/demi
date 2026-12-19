# Directive Parity Audit — VM vs native image consumption (2026-12-19)

Companion to `notes/isa-encoding-audit.md` (§9 v0.1.1 item). Question: does every
lexer-registered assembler directive produce an image the VM and the native
compiler consume identically?

## Method

- Enumerated all directive keywords from `src/assembler/lexer.cpp` (the
  authoritative registration point).
- Probed each form in `.data` and standalone/`.text` contexts; verified
  test-block-only directives by their actual use in `tests/*.test.asm`
  (standalone probes of `.timeout`/`.benchmark`/... correctly error — they are
  parsed inside `.test "..." { }` only).
- Parity probe (`dirparity.asm` in the session temp): `.data` before and after
  code, `.string`, `.word` pairs, `.dd`, `.quad` high/low bytes, reserved-zero
  regions, `.fill 4, 2, 0xAB` (LE per-unit, not value-repeated), `.org` gaps
  measured via label subtraction, `.align` padding. Ran on the VM (`-A`) and
  natively (`-o` ELF under WSL): byte-identical verdicts.

## Findings

1. **Gaps found and fixed (2026-12-19):** `.asciz` and `.zero` were
   lexer-registered and documented (`docs/usage/DASM.md` §Data Directives,
   `QUICK_REFERENCE.md`) but had no assembler handler — "Unknown directive"
   despite the docs. Both now lower to existing paths: `.asciz` → the
   `.string` handler (string + NUL), `.zero` → the zero-fill `.skip` handler,
   with pass-1 size accounting updated so following labels stay correct.
   Pinned by `assembler_zero_asciz_directives` (byte-exact, incl. pass-1/2
   agreement).

2. **Genuinely unimplemented (lexer-registered, no handler, errors loudly):**
   `.function`, `.end`, `.type`, `.size`, `.comm`. These error as "Unknown
   directive" — the loud failure is the correct behavior; implementing them
   is backlog, not a parity defect. (`.end` is notable: NASM/GAS muscle memory
   expects it, but images are size-delimited.)

3. **Everything else implemented.** Data shaping: `.org .equ .dw/.word
   .dd/.long .dq/.quad .byte/DB .string/.asciz .resb/RESB .skip/.space/.zero
   .bss .align .p2align .fill`. Sections/symbols: `.text .data .bss
   .section/section .global/global .extern/extern .previous .include .define
   .undef .macro/.endm .rept/.endr .irp/.irpc .ifdef/.ifndef/.else/.elif
   .endif .struct/.endstruct`. Test-block directives (parse-time, no image
   bytes): `.description .author .category .tag .timeout .maxsteps
   .maxcalldepth .benchmark .warmup .iterations .measure .entry_point
   .assert* .expect_error .checkpoint`. Debug directives: `.print .break
   .dump .dumpreg .dumpstack .trace .watch .unwatch .step .log .memdump
   .memset` — with the documented VM caveat (they encode 0x42 DEBUG bytes;
   see OPCODE_STATUS.md §DEBUG).

4. **VM↔native parity holds for the probe matrix.** The native compiler
   linearly decodes the entire image from `entry_point`
   (`disa_compiler.cpp:compile_program`); tail data placed after `HALT`
   decoded harmlessly in both targets, including a tail whose bytes decode as
   `JNZ 0xDEADBEEF` (control never reaches it on the VM; the compiler's
   linear walk emitted it as a never-executed branch). Label arithmetic
   across `.org`/`.align` boundaries is identical in both targets.

5. **Known dialect sharp edges (pre-existing, unchanged):** `.bss N` takes a
   size argument (NASM's `.bss` is a section switch, not a size); lowercase
   `r1` collides with register names (data labels must not match register
   mnemonics); `LOAD R8, addr` is a 64-bit load while `R0`-`R7` default to
   32-bit — width surprises, not parity defects.
