# Demi Standard Library (`stdlib`)

The standard library is a **Demi library** in the C tradition: DASM assembly
implementations built into a shared object, declared through `.demh` header
files, and consumed with the `#include` preprocessor directive.

```
#include Console = <stdlib.io.console>;
```

## Library layout

```
stdlib/                          ← library root (dev tree)
├── library.conf                 ← manifest: name, version, native, ...
├── io.demh / io/console.demh    ← module io (umbrella) / io.console
├── io/file.demh                 ← module io.file (raw-syscall file I/O)
├── math.demh / math/math.demh   ← module math
├── memory.demh / memory/*.demh  ← module memory (block, slice)
├── text.demh / text/str.demh    ← module text (str)
├── net.demh / net/socket.demh   ← module net (socket)
├── crypto.demh / crypto/hash.demh ← module crypto (hash)
├── src/                         ← DASM sources mirroring the module tree
│   ├── stdlib.asm               root — includes the modules, single entry
│   ├── common.asm               stdlib_emit plumbing + the calling ABI
└── build/libdemi_stdlib.so      the native library (make stdlib)
```

Installed libraries live in `~/.local/lib/demi/libraries/<library_name>/`
with the same shape (manifest, module directories, native `.so` at the root).

```bash
make stdlib            # build stdlib/build/libdemi_stdlib.so
make install-stdlib    # install into ~/.local/lib/demi/libraries/stdlib
```

## Manifest (`library.conf`)

`key="value"` lines; `#` starts a comment. `library_name` must match the
directory name; `native` names the shared object the engine loads.

```ini
library_name="stdlib"
library_version="0.1.0"
author="DemiEngine"
description="Core standard library: console I/O, math, memory, strings, system intrinsics"
license="MIT"
native="libdemi_stdlib.so"
```

## Include syntax

```
#include Alias = <library.module.path>     — installed library module
#include Alias = ("path/to/header.demh")   — standalone header file
```

- The **alias** becomes the code-facing prefix: the header's `namespace
  console { fn println; }` is called as `Console.println(...)` and
  dispatched to the library's `console_print` export.
- **Module resolution** searches `$DEMI_LIBRARY_PATH`, the development tree
  (`./<library>`), then `~/.local/lib/demi/libraries/<library>`; a
  directory qualifies when its `library.conf` declares a matching
  `library_name`. Module paths are namespace-driven:
  `<stdlib.io.console>` reads `<root>/io/console.demh` (the leaf), while
  `<stdlib.io>` reads `<root>/io.demh` (the umbrella, which declares every
  sub-namespace — including it exposes all the lower namespaces at once).
- **File-form** includes resolve relative to the source file (then the
  working directory). If a `library.conf` is found walking up from the
  header, its native library backs the declarations; otherwise they are
  declarations-only and calling them fails at runtime (a warning is
  printed at load).
- Each header is processed once per module (C-header semantics).

## Example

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

Run with `./bin/demi-engine-debug -A program.dem`, or compile natively with
`-o program` — the engine links the library blob into the executable and
calls the exports directly.

## Compiler intrinsics (not part of any library)

`sys.*` and `array.*` touch VM internals (bump allocator, clock, array
headers) and are part of the language runtime — available without any
include: `sys.alloc`, `sys.time_ms`, `sys.random`, `sys.exit`,
`array.new`, `array.get`, `array.set`, `array.len`.

## Calling ABI (DASM side)

| Register | Role |
|----------|------|
| rdi, rsi, rdx, rcx | up to four arguments |
| rax | return value |
| r14 | pointer to the ABI block; `[r14]` = engine stdout emitter, NULL
        when standalone (raw `write(1)`) |
| r15 | VM memory base — pointer arguments are VM-space offsets; callees
        translate with `host = r15 + arg` |

Callees preserve r14/r15 and touch only caller-saved registers. In VM mode
the engine registers its stdout emitter in the ABI block; in native builds
the compiled program passes r14 = NULL and r15 = the VM memory base.

## Inline DASM — the ASM! keyword

`.dem` programs can inject raw DASM assembly that splices into the VM
bytecode at the statement's position (works interpreted and compiled):

```demi
let x = 5;
ASM!(
    LOAD_IMM R1, 10
    ADD R8, R1      // x lives in R8 (locals allocate from R8)
)
Console.print_int(x);   // 15
```

Contract:

- The block sees VM registers; `.dem` locals allocate from R8 upward
  (the first `let` is R8, the second R9, ...).
- DASM labels and relative jumps resolve block-internally; the compiler
  shifts them to program-absolute addresses when splicing.
- Straight-line code is fully supported in both engines. Loops work in
  the VM; in native builds the register spill between flag-setting and
  conditional instructions can lose flags — prefer `CMP reg, reg / Jcc`
  with a register operand, and verify native output for loops.

## Builtin-type methods

Values of builtin types expose library functions as methods — always
available, no include required. The receiver becomes argument 0:

```demi
let a = "hello";
a.len();          // 5   (str_len)
a.eq("world");    // 0   (str_eq)
a.cmp("hi");      // compares byte-wise (str_cmp)
a.char_at(1);     // 101 (str_char_at)
"42".to_int();    // 42  (str_to_int)
```

The type is spelled `string`; `str` is an accepted alias for the same type
(both appear in older headers).

## Module reference

| Module | Functions |
|--------|-----------|
| `io.console` | `print`, `println`, `print_int`, `print_i32`, `print_char`, `print_hex`, `print_bool`, `print_u32`, `print_i64`, `read_line`, `read_i32`, `read_char` |
| `io.file` | `open`, `read`, `write`, `close`, `delete`, `exists`, `size` |
| `math` | `abs`, `min`, `max`, `clamp`, `pow`, `is_even`, `is_odd`, `digit_count`, `random_range`, `sqrt_i`, `gcd`, `lcm`, `srand`, `rand` |
| `memory.block` | `copy`, `zero`, `set`, `compare`, `find_byte`, `move`, `read_u32/u64/u8`, `write_u32/u64/u8` |
| `memory.slice` | `init`, `len`, `get`, `set`, `push`, `fill`, `reverse`, `find`, `sort` |
| `text.str` | `len`, `cmp`, `eq`, `copy`, `concat`, `char_at`, `to_int`, `from_int`, `index_of`, `starts_with`, `ends_with`, `to_upper`, `to_lower`, `reverse`, `substring`, `trim`, `contains`, `count`, `repeat`, `pad_left`, `pad_right`, `split`, `join`, `replace` |
| `net.socket` | `socket`, `bind`, `listen`, `accept`, `connect`, `send`, `recv`, `close` |
| `crypto.hash` | `crc32`, `xor_inplace`, `fnv1a`, `xor_to` |
