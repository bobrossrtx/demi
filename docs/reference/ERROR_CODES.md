# Demi Diagnostic Codes

Every error, warning, and informational message the Demi toolchain emits
carries a stable hexadecimal code: `error[0xE201]: …`. Codes are grouped by
subsystem — the second nibble selects the pipeline stage:

| Range   | Subsystem                 |
|---------|---------------------------|
| `0xE0xx` | Lexer                    |
| `0xE1xx` | Parser                   |
| `0xE2xx` | Semantic analysis        |
| `0xE3xx` | Codegen / IR             |
| `0xE4xx` | Library / `#include` system |
| `0xE5xx` | Native compiler          |
| `0xE6xx` | VM / engine              |
| `0xE7xx` | CLI / usage              |
| `0xE9xx` | Warnings                 |

## Verbosity

Diagnostics render at different depths depending on the CLI flags:

| Flag | Level | Output |
|------|-------|--------|
| *(none)* | 1 — Normal | one line per error/warning: `error[0xE201]: message (file:line:col)` |
| `-v` | 2 — Context | + source excerpt with `^` caret under the offending token, `note:` lines |
| `-vv` | 3 — Info | + `info:`-level diagnostics and suggestions |
| `-vvv` | 4 — Debug | + internal detail lines (bytecode offsets, symbol tables, state dumps) |

`-v` also enables the compile-detail banner (`[DEM] input …`).

## Error codes

### Lexer — `0xE0xx`

| Code | Name | Meaning | Fix |
|------|------|---------|-----|
| `0xE001` | LEX_BAD_CHARACTER | A character appears that cannot start any token | Remove the character or quote it as a string/char literal |
| `0xE002` | LEX_UNTERMINATED_STRING | A string literal is missing its closing `"` | Close the string; escape inner quotes with `\"` |
| `0xE003` | LEX_UNTERMINATED_CHAR | A char literal is missing its closing `'` | Close the literal, e.g. `'a'` |
| `0xE004` | LEX_MALFORMED_NUMBER | A numeric literal has an invalid digit for its radix | Fix digits (`0x` needs hex digits, `0b` needs binary) |

### Parser — `0xE1xx`

| Code | Name | Meaning | Fix |
|------|------|---------|-----|
| `0xE101` | PARSE_UNEXPECTED_TOKEN | The parser found a token it did not expect at this position | Follow the message's "got 'x'" hint; check the excerpt caret |
| `0xE102` | PARSE_EXPECTED_FN_ITEM | `pub` was not followed by `fn`, `struct`, or `enum` | Only those three items can be `pub` |
| `0xE103` | PARSE_INCLUDE_DEPTH | `#include` nesting exceeded the limit (8) — likely an include cycle | Break the cycle; headers cannot include |
| `0xE104` | PARSE_INCLUDE_NO_RESOLVER | No include/library resolver is installed (engine misconfiguration) | Run through the standard CLI; this is internal |
| `0xE105` | PARSE_INCLUDE_NOT_FOUND | The `#include`'d library module or file does not exist | Check spelling; install with `make install-stdlib`; check `$DEMI_LIBRARY_PATH` |
| `0xE106` | PARSE_INCLUDE_SYNTAX | The `#include` directive is malformed | Use `#include Alias = <lib.module>;` or `#include Alias = ("path");` |
| `0xE107` | PARSE_HEADER_BODY_STMT | A statement other than `fn` appears inside a header `namespace` | Headers may only declare functions |
| `0xE108` | PARSE_HEADER_NESTED_INC | A header tried to `#include` another header | Headers cannot include; inline the declarations |
| `0xE109` | PARSE_HEADER_BAD_TOKEN | An unexpected token at header scope | Headers contain only `namespace` blocks and `fn` declarations |
| `0xE10A` | PARSE_EXPR_DEPTH | Expression nesting exceeded the depth limit | Split the expression into locals |
| `0xE10B` | PARSE_EXPECTED_EXPR | An expression was required but not found | Check for a missing operand |
| `0xE10C` | PARSE_BAD_EXPR_TOKEN | A token cannot appear in an expression here | See the excerpt caret |
| `0xE10D` | PARSE_EXPECTED_MEMBER | `.` was not followed by a member name | Complete the dotted name |

### Semantic — `0xE2xx`

| Code | Name | Meaning | Fix |
|------|------|---------|-----|
| `0xE201` | SEM_UNKNOWN_LIBRARY_CALL | `Namespace.method` has no declaration — missing `#include`, or it is not a compiler intrinsic | Add the `#include`, or use the intrinsic's canonical name |
| `0xE202` | SEM_UNDEFINED_FUNCTION | A bare function name is not declared | Declare or fix the spelling |
| `0xE203` | SEM_UNDEFINED_VARIABLE | A variable name is not in scope | Declare it with `let` |
| `0xE204` | SEM_DUPLICATE_SYMBOL | A function/struct with this name already exists | Rename one of them |
| `0xE205` | SEM_TYPE_MISMATCH | Assigned or returned type does not match the declaration | Fix the types (or cast with `as`) |
| `0xE206` | SEM_BAD_CALL_TARGET | The call target is not a function | Check the expression |
| `0xE207` | SEM_IMMUTABLE_ASSIGN | Assignment to a variable declared without `mut` | Declare the variable `let mut` |
| `0xE208` | SEM_PRIVATE_ACCESS | A private field/method/namespace function used outside its class or namespace | Make it `pub`, or move the access inside |
| `0xE209` | SEM_OVERRIDE_WITHOUT_DYNAMIC | `[override]` with no matching `[dynamic]` base — only dynamic functions can be overridden | Mark the base `[dynamic]`, or remove the `[override]` |
| `0xE20A` | SEM_OVERRIDE_SIGNATURE_MISMATCH | `[override]` parameters do not match the `[dynamic]` base | Match the base's parameter list |

### Codegen / IR — `0xE3xx`

| Code | Name | Meaning | Fix |
|------|------|---------|-----|
| `0xE301` | CG_REGISTER_EXHAUSTED | The register allocator ran out of temporaries | Reduce expression size / split statements |
| `0xE302` | CG_UNKNOWN_OPCODE | An internal opcode has no lowering | Report — internal error |
| `0xE303` | CG_INTERNAL | Other internal codegen invariant violation | Report with `-vvv` output attached |

### Library / `#include` — `0xE4xx`

| Code | Name | Meaning | Fix |
|------|------|---------|-----|
| `0xE401` | LIB_NO_RESOLVER | No library/include resolver installed | Internal — run through the standard CLI |
| `0xE402` | LIB_NOT_FOUND | Library or module not found in any search root | Install (`make install-stdlib`), check `$DEMI_LIBRARY_PATH`, check spelling |
| `0xE403` | LIB_NO_NATIVE | The library's native `.so` could not be loaded | Build with `make stdlib`; check `native=` in `library.conf` |
| `0xE404` | LIB_SYMBOL_MISSING | The declared export is missing from the loaded `.so` | Rebuild the library; check the header's namespace matches the asm export |
| `0xE405` | LIB_DECLARATIONS_ONLY | Declarations have no native backend | Point the file-form include at a library tree with `library.conf` |

### Native compiler — `0xE5xx`

| Code | Name | Meaning | Fix |
|------|------|---------|-----|
| `0xE501` | NAT_ASM_FAILED | The library's DASM assembly failed | See the attached detail lines (shown at any verbosity) |
| `0xE502` | NAT_OBJECT_MALFORMED | The assembled ELF object did not parse | Report — internal error |
| `0xE503` | NAT_RELOC_UNSUPPORTED | The library object uses a relocation type the blob linker does not support | Report — the blob linker only supports PC32 |
| `0xE504` | NAT_NO_TARGET | Native compilation produced no code | Report with the source attached |

### VM / engine — `0xE6xx`

| Code | Name | Meaning | Fix |
|------|------|---------|-----|
| `0xE601` | VM_UNRESOLVED_EXTERN | An extern call reached a null function slot | Check the load-time warnings (`0xE901`/`0xE403`) |
| `0xE602` | VM_EXT_CALL_FAILED | The extern function reported failure | Check the library's error convention (usually `-1` in RAX) |
| `0xE603` | VM_NATIVE_FAULT | SIGSEGV/SIGILL/SIGFPE/SIGTRAP in a native-compiled image | Run under gdb; report with the fault line |
| `0xE604` | VM_STACK_OVERFLOW | The VM stack pointer left the stack region | Reduce call depth / local usage |
| `0xE605` | VM_DIVISION_BY_ZERO | DIV/MOD with a zero divisor | Guard the divisor |
| `0xE606` | VM_INVALID_MEMORY | LOAD/STORE outside the configured memory | Check the address computation |
| `0xE607` | VM_TIMEOUT | `--max-steps` exceeded | Raise the limit or fix the infinite loop |

### CLI / usage — `0xE7xx`

| Code | Name | Meaning | Fix |
|------|------|---------|-----|
| `0xE701` | CLI_UNKNOWN_ARGUMENT | Unrecognized command-line flag | `--help` lists all flags |
| `0xE702` | CLI_INVALID_VALUE | A flag received an invalid value | See the valid values in the message |
| `0xE703` | CLI_FILE_NOT_FOUND | Input file does not exist | Check the path |
| `0xE704` | CLI_MEMORY_TOO_LARGE | Requested VM memory exceeds the engine limit | Lower `--memory` |
| `0xE705` | CLI_EXCEPTION | An unexpected exception escaped a CLI mode | Report with the message |

### Warnings — `0xE9xx`

| Code | Name | Meaning | Action |
|------|------|---------|--------|
| `0xE901` | WARN_INCLUDE_NO_NATIVE | A file-form `#include` has no `library.conf` up its directory tree — declarations only | Point the include at a library tree; calling these externs will fail (`0xE601`) |
| `0xE902` | WARN_UNSIZED_MEMORY | Assembler memory operand without a size hint | Add `byte`/`word`/`dword`/`qword` before `[mem]` |
| `0xE903` | WARN_UNREACHABLE_CODE | Code follows a `return`/`halt` terminator | Delete the dead code |

## Dynamic functions and overrides

`[dynamic]` marks a function as replaceable; `[override]` replaces it. The
last `[override]` in the module wins; an `[override]` with no `[dynamic]`
base is `0xE209`, a signature mismatch is `0xE20A`.

- `[dynamic] fn f(...) { body }` — the replaceable default.
- `[dynamic] fn f(...);` — no body: an extern. `[dynamic]` binds from an
  installed Demi library by symbol (`ns_function`); `[dynamic("libc.so.6")]`
  or `[dynamic("/path/lib.so")]` binds the plain C symbol from that shared
  object (VM mode only — native builds reject bare shared objects).
- `[override] fn f(...) { body }` — replaces the dynamic base, or a library
  extern declared in a matching namespace (pure replacement: the original
  implementation becomes unreachable).
- A bare call resolves to a uniquely-declared dotted name (`print` →
  `console.print`) when exactly one namespace declares it; program
  functions shadow library externs.

## Namespaces and classes

`namespace N { ... }` prefixes contained functions/classes (`N.f`, `N.C`);
`class C { fields; methods }` compiles methods to `C.method` functions with
an implicit `self` first parameter (the instance address). Fields default
private, methods default public; `pub`/`private` override. Non-pub items are
callable only from inside their namespace/class — violations are `0xE208`.

## Shape of a diagnostic

```
error[0xE201]: Unknown library call: Console.println (missing #include or not a
compiler intrinsic) (examples/demi/err.dem:5:5)
 5 |     Console.println("hi");
   |     ^
```

- The **severity** (`error`, `warning`, `info`, `note`) is colored when stderr is a terminal.
- The **code** is stable — CI and tooling can match on it.
- The **location** is `file:line:column`. Lexer, parser, and semantic
  errors always carry exact positions (the parser stamps every AST node);
  some engine-level diagnostics have no source position and omit the
  location entirely.
- `-v` adds the excerpt; `-vv` adds info diagnostics; `-vvv` adds internal
  detail lines.

## Adding a new code

1. Add the enumerator in `src/language/diagnostics.hpp` under its subsystem
   range (never renumber existing codes — they are stable identifiers).
2. Emit it from the stage via `DiagnosticEngine::instance().error/warning/info`.
3. Attach a source excerpt when a position is known (see
   `attach_source_excerpt` in `src/main.cpp`).
4. Document it in this file with meaning + fix.
