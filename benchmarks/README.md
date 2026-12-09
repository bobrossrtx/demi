# Benchmarks

Three layers, one question each:

1. **`suite/`** - ISA micro-benchmarks (`.bench.asm`, in-assembly `.test`
   format). Prove per-opcode behavior and catch per-instruction
   regressions. 132 benchmarks, run with `-b`.
2. **`demi/`** - kernel benchmarks written in Demi (`.dem`), run through
   the language pipeline with `-bd`. 24 kernels across algorithms and
   language features.
3. **`comparison.py` + `baseline/`** - the headline numbers: the same
   kernels executed three ways - Demi VM, Demi native compilation, and
   a C port compiled with `gcc -O2`.

## The headline table

`python3 benchmarks/run_comparison.py --runs 7` compiles each kernel to
a standalone native binary, times it against the C baseline, pulls the
VM median from the engine's own `-bd` executor, validates that all
three produce identical output, and writes
`results/<hostname>.json`.

Latest results (Intel i7-8700 @ 3.2GHz, gcc 13.3, Dec 2026, median of
timed runs):

| kernel        |   VM ms | native ms | C ms | VM/native | native/C |
|---------------|--------:|----------:|-----:|----------:|---------:|
| alg_fib_rec     |  513.00 |     0.97 | 0.52 |    526.1x |    1.86x |
| alg_matrix      |  195.67 |     1.36 | 0.69 |    143.8x |    1.98x |
| alg_mandel_int  | 2930.32 |     2.33 | 0.66 |   1256.8x |    3.53x |
| alg_sort_bubble |   97.47 |     0.59 | 0.50 |    164.3x |    1.20x |
| alg_primes      |  330.68 |     0.74 | 0.49 |    445.0x |    1.51x |
| alg_collatz     |  438.57 |     1.02 | 0.58 |    428.7x |    1.76x |
| lang_while      |  481.86 |     0.71 | 0.53 |    674.9x |    1.35x |
| lang_calls      |  236.72 |     0.64 | 0.51 |    371.1x |    1.26x |

Read: native Demi compilation delivers **144-1257x** over the VM and
lands within **1.20-3.5x** of gcc -O2 on the same algorithms - a
hand-rolled compiler built from this repo's own assembler.

Methodology: whole-process wall clock via `time.perf_counter`, median
of N timed runs after 1 warmup, output equality checked across all
three implementations, machine spec recorded in every JSON. The VM
column reuses the engine's instrumented `-bd` executor so VM numbers
are comparable across machines and with the committed `.asm` suite.

## Dispatcher note

The kernel suite measured the branch-predictive dispatcher 24-43%
SLOWER than the plain inlined dispatcher (its speculation overhead
exceeds any dispatch savings). The predictive dispatcher, the branch
prediction unit, and the consumer-less OpcodeRegistry were therefore
removed (commit history, Dec 2026); the inlined computed-goto
dispatcher is the only execute() path, with the step-budget mechanism
keeping .maxsteps, interrupts and timer ticks enforced.

## Tracking regressions

Results are committed under `results/<hostname>.json`. When optimizing,
re-run the comparison and diff against the previous JSON for the same
machine; a >20% regression on any kernel is a bug, not a benchmark
artifact (the medians are stable to a few percent run to run).

---

# Reference: the engine's benchmark executor

## Quick Start

```bash
# Run all benchmarks (scans benchmarks/ recursively, --benchmark-max cap)
./bin/demi-engine-debug -b

# Run a specific benchmark file or folder
./bin/demi-engine-debug -b benchmarks/suite/computation.bench.asm

# Combine config params
./bin/demi-engine-debug -b --benchmark-iterations 20 --benchmark-warmup 5
```

## CLI Options

| Flag | Description | Default |
| ---- | ----------- | ------- |
| `--benchmark` / `-b` | Run benchmarks (optionally specific files/folders) | scans `benchmarks/` |
| `--benchmark-iterations` | Timed iterations per benchmark | 10 |
| `--benchmark-warmup` | Untimed warmup iterations per benchmark | 3 |
| `--benchmark-delay` | Microscopic delay between benchmark tests (ms) | 1.0 |
| `--benchmark-measure` | Measure mode: `time` or `instructions` | time |
| `--benchmark-filter` | Only run benchmarks whose name contains this substring | (all) |
| `--benchmark-max` | Cap on benchmarks executed per invocation | 50 |
| `--benchmark-dem` / `-bd` | Benchmark `.dem` programs (optionally specific files/folders) | scans `benchmarks/demi/` |
| `--benchmark-compile` | With `--benchmark-dem`: also measure the compile pipeline per file | off |

Notes:
- `--benchmark-measure instructions` counts executed VM instructions per iteration
  instead of wall-clock time (any explicit CLI value overrides per-file `.measure`).
- `--benchmark-delay 0` disables the inter-benchmark delay entirely.

## Benchmark Directive Format

```asm
.test "bench_add_loop" {
    .description "Benchmark: tight ADD loop"
    .author  "bobrossrtx"
    .category "Arithmetic"
    .tag "benchmark"
    .tag "arithmetic"
    .benchmark          ; marks this test as a benchmark
    .warmup 3           ; untimed iterations (max with --benchmark-warmup)
    .iterations 10      ; timed iterations (overridden when > 1, else CLI default)
    .measure "time"     ; "time" or "instructions"
    .maxsteps 500000    ; required when the body exceeds ~9000 steps

    ; ... assembly body (must terminate deterministically) ...
    .assert_reg EAX, 200
}
```

Only tests carrying `.benchmark` run in `-b` mode; plain `.test` blocks in the same
file are listed as skipped. In normal test mode (`-at`) benchmarks run as ordinary
tests so the suite can be validated with assertions too.

## Output

Mirrors the unit-test report: category groups (`━━━ Arithmetic (10/10) ━━━`),
one line per benchmark with pass/fail marker plus `avg / min / max / med / σ`
statistics, iteration counts, skipped list, and a summary line naming the fastest
and slowest benchmarks:

```
✓ bench_add_loop ────────────── PASS  avg 3004 ins  min 3004 ins ... [10 iters, 3 warmup, instructions]
✓ bench_sub_loop ────────────── PASS  avg 6.152ms  min 6.036ms ... [10 iters, 3 warmup, time]

Benchmarks: 132 passed / 132 [fastest bench_edge_saturating_add 0.013ms · slowest bench_branch_dense 2.334ms · combined 78.8ms]
```

## Demi (.dem) Benchmarks

`--benchmark-dem` (`-bd`) benchmarks high-level Demi language programs. Each file
is compiled once (lexer → parser → semantic analysis → IR generation), then the
bytecode is measured on the VM with the same warmup/timed-iteration statistics
as the `.asm` benchmarks. `--benchmark-iterations`, `--benchmark-warmup`,
`--benchmark-measure`, `--benchmark-filter`, `--benchmark-max` and
`--benchmark-delay` all apply.

```bash
# All .dem files under benchmarks/demi/ (recursive)
./bin/demi-engine-debug --benchmark-dem

# Specific files, plus compile-stage timing rows
./bin/demi-engine-debug -bd benchmarks/demi/smoke.dem --benchmark-compile
```

File conventions (comment lines, case-insensitive):

- `// category: <X>` — output grouping; defaults to `Demi`.
- `// expect: <text>` — the final iteration's stdout must contain `<text>`
  (trailing whitespace ignored), otherwise the benchmark FAILs.
- `// name: <x>` — optional; overrides the default benchmark name.

Benchmark name is `bench_<file stem>` (e.g. `fib.dem` → `bench_fib`); the
compile row is `<name> [compile]` and is always reported in ms. Program stdout
is captured during timing (not printed), so only the benchmark report appears.

```
✓ bench_smoke ------------------------------------ PASS  avg 0.069ms ...
✓ bench_smoke [compile] -------------------------- PASS  avg 0.078ms ...

Benchmarks: 2 passed / 2 [fastest bench_smoke 0.069ms · ...]
```

## Benchmark Suite (`suite/`)

132 benchmarks across 13 category files (the original 5 × 10 plus 8 expansion
files covering edge cases and ISA/workload coverage):

| File | Category | Coverage |
| ---- | -------- | -------- |
| `core_arithmetic.bench.asm` | Arithmetic | ADD/SUB/MUL/DIV/MOD loops, mixed arithmetic, inc/dec, wide adds, negate chains |
| `logic_bits.bench.asm` | Logic/Bitwise | AND/OR/XOR/NOT loops, shifts, rotate emulation, bit tests, mask building, CMP chains |
| `control_flow.bench.asm` | Control Flow | counted/nested loops, branch mixes, array walk, early exit, FizzBuzz mix, state machine, unrolling |
| `memory.bench.asm` | Memory | store/load, sequential fill/read, strided access, copy emulation, zero fill, table build |
| `computation.bench.asm` | Computation | fib(20), sum 1..500, GCD, primality of 997, digit sum, Collatz(27), factorial, FPU loop, checksum |
| `edgecase_arith.bench.asm` | Edge Arithmetic | overflow/underflow chains, wraparound math, power-of-2 div, near-boundary operands |
| `edgecase_logic.bench.asm` | Edge Logic | shift extremes, all-ones masks, gray-code, popcount emulation, parity folds |
| `edgecase_memory_flow.bench.asm` | Edge Memory | strided/reverse/copy patterns, early-exit nesting, loop-carried memory deps |
| `edgecase_numeric.bench.asm` | Edge Numeric | integer sqrt, LCG walks, digit extraction, fixed-point, saturating add emulation |
| `isa_fpu_simd.bench.asm` | FPU/SIMD | FPU add/mul/div/sqrt chains, FILD/FISTP, SSE packed ops, FCOMPP branches |
| `isa_stack_calls.bench.asm` | Stack & Calls | PUSH/POP pressure, CALL/RET loops, frames, param passing, ESP balance |
| `isa_flags_branches.bench.asm` | Flags & Branches | taken/not-taken densities, CMP chains, branchless select, CC state machines |
| `isa_mixed_workloads.bench.asm` | Mixed Workloads | strlen scan, FNV checksum, sorting network, matrix mul, binary search, ring queue, tiny lexer |

Nine benchmarks across the edge-case files use `.measure "instructions"`
to exercise the instruction-count mode.

## Legacy Programs

The remaining `.asm` files at the top level (`benchmark_intensive.asm`,
`benchmark_mega_intensive.asm`, `fpu_performance.asm`, etc.) are standalone VM
programs run directly with `-A`; they predate the benchmark framework:

```bash
./bin/demi-engine-debug -A benchmarks/fpu_performance.asm
```

## Adding New Benchmarks

1. Add a `.test` block to a file in `suite/` (or a new `.bench.asm` file) using the
   directive format above.
2. Keep executed instructions per body roughly 100–50000 so full runs stay fast.
3. Verify a deterministic final result with `.assert_reg`.
4. Confirm with `./bin/demi-engine-debug -at benchmarks/suite/<file>.bench.asm`
   (runs them as tests) and `./bin/demi-engine-debug -b benchmarks/suite/<file>.bench.asm`.
5. Respect engine quirks: no 8/16-bit register operands, no immediate second operands
   for ADD/SUB/MUL/DIV/AND/OR/XOR, labels must not collide with register names.

For `.dem` benchmarks, add files to `benchmarks/demi/` following the
[Demi (.dem) Benchmarks](#demi-dem-benchmarks) conventions above.
