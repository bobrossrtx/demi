---
name: demi-developer
description: Develop programs in the Demi languages — the high-level .dem language (fn/let/struct, console/math/sys/mem/str stdlib) and DASM assembly (.asm for the Demi VM or native x86/x64). Use when the user asks to write, fix, or extend .dem programs, .asm assembly programs, or Demi tests, and when researching Demi syntax from examples, tests, and asm tests.
---

# Demi Language Developer

Write, fix, and extend programs in the Demi toolchain. There are two languages:

1. **Demi language** (`.dem` files) — C-like, statically typed, compiled to the Demi VM or native x86-64.
2. **DASM assembly** (`.asm` files) — Demi ASseMbler, targets the Demi VM (default), x86-32, or x86-64.

## Workflow

1. **Determine the language and target** from the user's request:
   - High-level program → `.dem`
   - Low-level / VM / native asm → `.asm` (ask or infer: VM vs x86 vs x64)
2. **Read existing examples in the same language before writing anything** — they are the
   authoritative style and syntax reference:
   - `.dem`: `examples/demi/*.dem` and `stdlib/*.dem`
   - `.asm` (VM + x64): `examples/x64/**/*.asm`
   - Tests with assertions: `tests/*.test.asm`, `tests/64bit/*.test.asm`, `tests/directives/`, `tests/opcodes/`
3. **Verify the build tools exist** before claiming a program runs:
   - Binary: `./bin/demi-engine-debug` (debug build; default Makefile `BUILD_TYPE ?= debug` → suffix `-debug`)
   - Rebuild if missing: `make` (deps: `make prereqs`)
4. **Run and verify**:
   - `.dem`: `./bin/demi-engine-debug -A program.dem` (VM) or add `-o out` to compile native ELF, then run `./out`
   - `.asm`: `./bin/demi-engine-debug -A program.asm`
   - Tests: `make test-demi` (Demi regression, VM + native), `bash tests/regression_x64.sh` (x64 examples),
     `./bin/demi-engine-debug -at tests/<file>.test.asm` (asm test file), `make test` (unit tests)
5. **Test-file conventions** (when writing `.test.asm`): wrap each case in
   `.test "name" { ... }` with `.description`, `.author`, `.category`, `.tag` metadata and
   assertions like `.assert_reg EAX, 15`. See `tests/arithmetic.test.asm` for the canonical form.

## Demi language (`.dem`) — syntax and style

Learn from `examples/demi/hello.dem`, `fib.dem`, `fizzbuzz.dem`, `math.dem`, `point.dem`.
Locked decisions live in `docs/development/DEMI_LANGUAGE_ARCHITECTURE.md` (read it for types,
modules, inline asm, `Option<T>`, enums/match). Core rules:

- File extension `.dem`. Comments: `//` line comments. Statements end with `;`.
- Entry point: `pub fn main() -> i32 { ... return 0; }` (`pub` marks exported symbols;
  non-`pub` items are private).
- Functions: `fn name(arg: i32) -> i32 { return expr; }`, `-> void` or omit arrow for no return.
- Variables: `let x = 42;` (immutable, type inferred as `i32`), `let mut n = 0;` for mutable,
  `let x: i64 = 42;` for explicit types.
- Control flow: `if cond { } else if { } else { }` (statements, not expressions), `while cond { }`.
- Structs: `struct Point { x: i32; y: i32; }` then `let p = Point { x: 10, y: 20 };`, field access `p.x`.
- Imports: `import "console";` → namespace `console.fn_name(...)`. Modules are `.dem` files.
- Operators: `+ - * / % <= >= == != < > && || !` (C precedence).
- Types: `i8 i16 i32 i64 u8 u16 u32 u64 f32 f64 bool void str`; planned: pointers `*T`,
  `T?` (Option), arrays `T[N]`, slices `T[]`.

### Standard library (`stdlib/*.dem`)

| Module   | Import            | Functions (as declared) |
| -------- | ----------------- | ----------------------- |
| console  | `import "console";` | `print_i32(n)`, `print_hex(n)`, `print(s)`, `println(s)` |
| math     | `import "math";`    | `abs(n)`, `min(a,b)`, `max(a,b)`, `clamp(x,lo,hi)` |
| sys      | `import "sys";`     | `alloc(bytes)`, `time_ms()`, `random()`, `exit(code)` |
| mem      | `import "mem";`     | `copy(dst,src,n)`, `zero(addr,n)` |
| str      | `import "str";`     | `len(addr)` |
| array    | `import "array";`   | `new(size)`, `get(arr,i)`, `set(arr,i,val)` |

Gotchas seen in examples:
- `console.print_i32(n)` currently emits the value as a **raw byte** (examples use it to print
  ASCII chars: `print_i32(72)` → `H`, `print_i32(10)` → newline). Use `console.print_int(n)`
  for decimal numbers (used in `fib.dem`, `math.dem`, `fizzbuzz.dem`).
- There is no string printing in the working examples yet — they print via ASCII codes.

## DASM assembly (`.asm`) — syntax and style

Learn from `examples/x64/` (subdirs: `basic`, `advanced`, `control_flow`, `data`, `features`,
`interrupts`, `io`, `syscalls`) and opcode docs in `docs/reference/QUICK_REFERENCE.md` and
`docs/reference/OPCODE_STATUS.md`.

- Comments start with `;`. Labels end with `:`. Instructions are UPPERCASE mnemonics.
- Sections: `.data` / `.text`, position with `.org 0x50` (data commonly at `0x50`, code at `0x70`/`0x80`).
- Define data: `hello_msg: DB 'Hello, World!', 10, 0` (byte list; `10` = `\n`, `0` = terminator).
- Entry point label: `_start:` (override with `-e symbol`).
- Switch to 64-bit mode with `MODE64` before using R0–R15/RAX-class registers in VM programs.
- Typical VM/x64 idioms:

```asm
.data
.org 0x50
msg: DB "Hello, World!", 10, 0

.text
.org 0x70
_start:
    MODE64
    LOAD_IMM RAX, msg     ; RAX = address of string
    OUTSTR RAX, 1         ; print string at [RAX] to stdout
    HALT
```

- Syscall style (Demi VM `INT 0x80` convention, from `examples/x64/syscalls/simple_write.asm`):
  `RAX`=call number (4=sys_write, 1=sys_exit), `RBX`=fd/exit code, `RCX`=buffer addr, `RDX`=count.
- Core ops: `LOAD_IMM`, `MOV`, `ADD SUB MUL DIV MOD`, `INC DEC`, `CMP`, `JMP`, `JZ JNZ JG JL JGE JLE`,
  `PUSH POP`, `STORE/LOAD` (byte to/from addr), `LOADR/STORER` (indirect via register),
  `LEA`, `SWAP`, `OUTSTR`, `HALT`.
- 64-bit ops: `LOAD_IMM RAX, ...` plus `ADD64/SUB64/MUL64/DIV64/CMP64/MOV64/INC64/DEC64` etc.
  (see `tests/64bit/` and `tests/opcodes/*64.test.asm` for exact forms).
- Register names: VM style `R0..R133`/`EAX`-class names in 32-bit mode; x64 examples use
  `RAX RBX RCX RDX RSI RDI`. Follow whichever the surrounding example uses; don't mix casually.
- Native targets: same source can compile to x86-32/x86-64 ELF: `./bin/demi-engine-debug -A p.asm -x64 -o p` (see README "DASM Cross-Assembler" section).

### Test files (`.test.asm`)

```asm
.test "addition" {
    .description "Tests basic addition of two numbers"
    .author  "bobrossrtx"
    .category "Arithmetic"
    .tag "basic"
    .tag "addition"
    LOAD_IMM EAX, 5
    LOAD_IMM EBX, 10
    ADD EAX, EBX
    .assert_reg EAX, 15
}
```

Directives seen in `tests/directives/`: `FILL`, `SKIP`, `IRP`, `.p2align`. Includes via
`#include`-style files in `tests/includes/` (`common.inc`, `math.inc` — see `tests/includes_test.test.asm`).

## Verification checklist (always do)

- [ ] Read at least one existing example of the same language/file-type first.
- [ ] Build: `make` (or confirm `./bin/demi-engine-debug` exists and is current).
- [ ] Run the program and confirm expected output.
- [ ] For `.dem` changes: `make test-demi` must stay green (VM + native modes).
- [ ] For asm test additions: `./bin/demi-engine-debug -at <file>` passes.
- [ ] Match surrounding code style: comment header block at top of file explaining purpose
      and expected output; `// name.dem — description` first line for `.dem` files.
