# Demi Standard Library — Architecture & Roadmap

## Architecture Overview

The stdlib follows the **C model**: DASM-implemented modules assembled into a
shared object, declared through `.demh` header files that `.dem` programs
include.

```
.dem program  --#include-->  <library>/module.demh   (declarations, type checking)
                             |
                             v
               engine loads <library>/libdemi_<name>.so (per library.conf)
                             |
                             v
               call via INT 0x81 extern vector -> dlsym'd function
```

| Tier | Mechanism | Performance | Complexity | Example |
|------|-----------|-------------|------------|---------|
| **DASM shared library** | `.asm` modules -> `libdemi_stdlib.so`, called through the `INT 0x81` extern vector | Native speed (VM mode: FFI hop; native mode: direct `CALL` into a linked blob) | Medium (x86-64 asm + ABI) | `console.print`, `math.min`, `str.len`, `mem.copy` |
| **Compiler intrinsics** | Inline bytecode / native lowering in IRGenerator | Fastest | Low (fixed patterns) | `sys.alloc`, `array.*` (VM heap access) |
| **VM syscalls** | INT 0x80 vectors in the syscall handler | Fast (single interrupt) | Medium (VM changes) | `sys.time_ms`, `sys.random` |

### When to use each tier:
- **DASM library**: everything that only needs its own data and the four
  argument registers — string/memory/math/console routines.
- **Intrinsics**: operations touching VM internals (heap, array headers).
- **Syscalls**: OS or VM state (time, random, exit).

## Library Layout

```
stdlib/                       ← library root (also installed to
├── library.conf                ~/.local/lib/demi/libraries/stdlib/)
│     library_name="stdlib"  library_version="0.1.0"
│     native="libdemi_stdlib.so"  ...
├── io/console.demh           ← module io.console   (namespace io.console)
├── io/file.demh              ← module io.file      (namespace io.file)
├── math/math.demh            ← module math         (namespace math)
├── memory/block.demh         ← module memory.block (namespace memory.block)
├── memory/slice.demh         ← module memory.slice
├── text/str.demh             ← module text.str     (namespace text.str)
├── net/socket.demh           ← module net.socket
├── crypto/hash.demh          ← module crypto.hash
├── src/                      ← DASM sources mirroring the module tree
│   ├── stdlib.asm            root: includes the modules, single build entry
│   ├── common.asm            stdlib_emit plumbing + the calling ABI contract
└── build/libdemi_stdlib.so
```

Build with `make stdlib` (DASM `--shared`: relocatable object + `gcc -shared`);
install with `make install-stdlib`.

## Include Syntax

```
#include Alias = <library.module.path>     — installed library module
#include Alias = ("path/to/header.demh")   — standalone header file
```

The alias becomes the code-facing prefix (`Console.println`), dispatched to
the library's own export name (`console_print`). Modules resolve through
`$DEMI_LIBRARY_PATH`, the development tree (`./<library>`), then
`~/.local/lib/demi/libraries/<library>`.

## Calling ABI (DASM side)

| Register | Role |
|----------|------|
| rdi, rsi, rdx, rcx | up to four arguments |
| rax | return value |
| r14 | pointer to the ABI block; `[r14]` = engine stdout emitter, NULL when
        standalone (raw `write(1)`) |
| r15 | VM memory base — all pointer arguments (strings included) are
        VM-space offsets; callees translate with `host = r15 + arg`. The
        native heap lives inside the VM memory region at 0x10000, matching
        VM-mode addressing. |

Callees preserve r14/r15 and touch only caller-saved registers.

- **VM mode**: the engine registers an stdout emitter callback in the ABI
  block, so output flows through VM console capture.
- **Native mode**: the DISA compiler links the assembled stdlib blob into the
  executable and lowers every `INT 0x81` site to a direct `CALL` (r14 = 0,
  r15 = 0); output goes through raw `write(1)`.

## Language Surface

`.demh` headers declare bodyless functions inside namespaces; the export
symbol is `snake_case` of the declared namespace (`console.print_int` ->
`console_print_int`). The program's alias prefix is independent of the
declared namespace:

```demi
#include Console = <stdlib.io.console>;
#include Math = <stdlib.math>;

pub fn main() -> i32 {
    Console.print("min(3,8) = ");
    Console.print_int(Math.min(3, 8));
    Console.print_i32(10);   // newline
    return 0;
}
```

`sys.*` and `array.*` are compiler intrinsics (INT 0x80 subcalls) built into
the language runtime — no include is needed and they are not part of the
library.

## Module Status

### 1. console (I/O) — Priority: P0

| Function | Tier | Status | Notes |
|----------|------|--------|-------|
| `console.print(s)` | DASM lib | ✅ DONE | NUL-terminated write |
| `console.println(s)` | DASM lib | ✅ DONE | print + newline |
| `console.print_int(n)` | DASM lib | ✅ DONE | Signed decimal |
| `console.print_i32(n)` | DASM lib | ✅ DONE | Single ASCII codepoint |
| `console.print_hex(n)` | DASM lib | ✅ DONE | 8-char uppercase hex |
| `console.read_i32()` → i32 | DASM lib | ✅ | raw read(2) line + inline parse |
| `console.read_line(buf, n)` → i32 | DASM lib | ✅ | raw read(2) loop, NUL-terminated |

### 2. math — Priority: P0

| Function | Tier | Status | Notes |
|----------|------|--------|-------|
| `math.abs(n)` → i32 | DASM lib | ✅ DONE | CMP+NEG |
| `math.min(a,b)` → i32 | DASM lib | ✅ DONE | CMP+CMOV-style select |
| `math.max(a,b)` → i32 | DASM lib | ✅ DONE | CMP select |
| `math.clamp(x, lo, hi)` → i32 | DASM lib | ✅ DONE | min(max(x,lo),hi) |
| `math.pow(base, exp)` → i64 | DASM lib | ✅ | exponentiation by squaring |
| `math.sqrt_i(n)` → i32 | DASM lib | ✅ | integer square root |
| `math.gcd(a,b)` / `math.lcm(a,b)` | DASM lib | ✅ | Euclid |
| `math.srand(seed)` / `math.rand()` | DASM lib | ✅ | deterministic PRNG |
| `math.sqrt_f(f)` → float | Intrinsic | 🔲 | FSQRT FPU opcode |
| `math.sin_f(f)` / `cos_f(f)` | DASM lib | 🔲 | Taylor series or libm bridge |
| `math.random()` → i32 | Intrinsic | ✅ | SYS_RANDOM (no include needed) |

### 3. string — Priority: P1

| Function | Tier | Status | Notes |
|----------|------|--------|-------|
| `str.len(addr)` → i32 | DASM lib | ✅ DONE | Count until NUL |
| `str.compare(a, b)` → i32 | DASM lib | ✅ | as `str.cmp`, byte-by-byte |
| `str.copy(dst, src)` | DASM lib | ✅ | Byte copy loop |
| `str.concat(dst, a, b)` → addr | DASM lib | ✅ | append into dst |
| `str.to_int(addr)` → i64 | DASM lib | ✅ | Parse decimal digits |
| `str.from_int(n, buf)` | DASM lib | ✅ | Write decimal to buffer |

### 4. array — Priority: P2 (intrinsics, VM heap)

| Function | Tier | Status | Notes |
|----------|------|--------|-------|
| `array.new(size)` → addr | Intrinsic | ✅ DONE | SYS_ARRAY_NEW (208), length-prefixed |
| `array.get(arr, i)` → i32 | Intrinsic | ✅ DONE | SYS_ARRAY_GET (209) |
| `array.set(arr, i, val)` | Intrinsic | ✅ DONE | SYS_ARRAY_SET (210), grow-on-write |
| `array.len(arr)` → i32 | Intrinsic | ✅ DONE | SYS_ARRAY_LEN (216) |
| `array.fill(arr, val, n)` | DASM lib | 🔲 | Store loop |
| `array.copy(dst, src, n)` | DASM lib | 🔲 | Copy loop |

### 5. sys — Priority: P1

| Function | Tier | Status | Notes |
|----------|------|--------|-------|
| `sys.time_ms()` | Syscall | ✅ DONE | Monotonic ms |
| `sys.exit(code)` | Syscall | ✅ DONE | SYS_EXIT |
| `sys.alloc(bytes)` | Intrinsic/Syscall | ✅ DONE | Bump allocator |
| `sys.random()` | Syscall | ✅ DONE | Pseudo-random u32 |
| `sys.sleep_ms(n)` | Syscall | 🔲 | nanosleep |
| `sys.free(addr)` | Syscall | 🔲 | No-op for bump allocator |
| `sys.argc()` / `sys.argv(i)` | Syscall | 🔲 | Command-line args |

### 6. memory — Priority: P2

| Function | Tier | Status | Notes |
|----------|------|--------|-------|
| `mem.copy(dst, src, n)` | DASM lib | ✅ DONE | Byte loop |
| `mem.zero(addr, n)` | DASM lib | ✅ DONE | Byte loop |
| `mem.set(addr, val, n)` | DASM lib | ✅ | Byte loop |
| `mem.compare(a, b, n)` → i32 | DASM lib | ✅ | Byte-by-byte CMP |

### 7. file — shipped 2026-11-30

| Function | Tier | Status | Notes |
|----------|------|--------|-------|
| `file.open(path, flags)` → fd | DASM lib (raw syscalls) | ✅ | open(2) |
| `file.read(fd, buf, n)` → i32 | DASM lib | ✅ | read(2) |
| `file.write(fd, buf, n)` → i32 | DASM lib | ✅ | write(2) |
| `file.close(fd)` | DASM lib | ✅ | close(2) |
| `file.delete(path)` → i32 | DASM lib | ✅ | unlink(2) |
| `file.exists(path)` → i32 | DASM lib | ✅ | access(2) |
| `file.size(path)` → i32 | DASM lib | ✅ | stat(2) |

### 8. gfx — shipped 2026-12-01

Window control lives in the `gfx.*` compiler intrinsics (GFX syscalls
218-221, VM mode only); the drawing primitives below only touch VM memory
and work in VM and native builds. See `docs/usage/GFX.md`.

| Function | Tier | Status | Notes |
|----------|------|--------|-------|
| `gfx.open(w, h)` → handle | VM syscall | ✅ | X11 window, lazy connect, -1 headless |
| `gfx.present(fb)` → 0/-1 | VM syscall | ✅ | one XPutImage blit per call |
| `gfx.poll()` → event | VM syscall | ✅ | 0 none, 1 quit, keysym<<8\|2 key |
| `gfx.close()` → 0/-1 | VM syscall | ✅ | |
| `gfx.state_init/set_fg/set_bg/get_fg/color` | DASM lib | ✅ | 20-byte state block |
| `gfx.px/clear/hline/vline` | DASM lib | ✅ | bounds-clipped VM-memory writes |
| `gfx.font_char/font_str` | DASM lib | ✅ | public-domain 8x8 font, ASCII 32..126 |

## Roadmap

### Phase 1 — Done
- [x] DASM multi-module stdlib assembled to `libdemi_stdlib.so`
- [x] `.demh` include system (lexer/parser/semantic/IRGenerator)
- [x] `INT 0x81` extern dispatch (VM) + blob-linked direct calls (native)
- [x] console.print/println/print_int/print_i32/print_hex
- [x] math.abs/min/max/clamp, str.len, mem.copy/zero

### Phase 2 — Done (2026-11-25)
- [x] `str.compare` (as `str.cmp`), `str.copy`, `str.to_int`, `str.from_int`
      — plus str.eq/concat/char_at/index_of/starts_with/ends_with/
      to_upper/to_lower/reverse/substring
- [x] `math.pow`, `math.random_range` (getrandom(2) entropy + modulo-bias
      correction; falls back to `lo` when the syscall is unavailable)
- [x] `console.read_i32`, `console.read_line` (raw `read(2)` loop,
      NUL-terminated; identical behavior in VM and native builds)
- [x] `mem.set` (as `Mem.block_set`), `mem.compare` (`Mem.block_compare`)

### Phase 3 — Later
- [x] ✅ `file.*` module (raw-syscall DASM wrappers, shipped 2026-11-30)
- [x] ✅ `gfx` module + virtual display (GfxDevice on port 0x10, GFX syscalls
      218-221, `gfx.*` compiler intrinsics, 2D drawing + 8x8 font — see
      `docs/usage/GFX.md`, shipped 2026-12-01)
- [ ] `math.sqrt_f` / float support across the ABI (FPU stack in the shim)
- [ ] `sys.argc` / `sys.argv`
- [ ] `console.read_line`/`read_i32` honor the engine's `stdin_hook_`
      (embedded hosts currently need the process's real stdin)

## Design Principles

1. **DASM library for algorithms**: the stdlib is real assembly, built by the
   same toolchain it ships with — dogfooding the assembler.
2. **Intrinsics for VM internals**: heap and array headers stay in the VM.
3. **Header-only declarations**: `.demh` files carry types, not code; the
   binary is resolved at run/load time by symbol name.
4. **Register convention**: args in R0-R3 (VM) / rdi,rsi,rdx,rcx (native),
   return in R0/rax; the extern vector passes the id in R6.
5. **Error handling**: functions return sentinel values (-1) on error;
   syscalls return -1 in RAX.
6. **Memory model** (VM): heap starts at 0x10000; strings are NUL-terminated
   byte sequences at heap addresses; native builds keep strings in .rodata
   and translate addresses via r15 (0 → no-op).

## Test Strategy

| Tier | Test approach |
|------|---------------|
| DASM lib | C test harness (`dlopen`/`dlsym`) + `.dem` programs through VM and native modes |
| Intrinsics | VM execution tests (`array.*` through for-in desugaring) |
| Headers | `include` resolution + semantic type checking |
| End-to-end | `tests/regression_demi.sh` — VM and native output must match |

## Next Immediate Task

Phase 3: float support across the ABI (`math.sqrt_f`, FPU registers in the
calling shim) and `sys.argc`/`sys.argv`.
