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

<!-- headline:generated:start -->
Latest results (floor-corrected; see methodology below):

| kernel        |   VM ms | native ms | C ms | VM/native | native/C |
|---------------|--------:|----------:|-----:|----------:|---------:|
| alg_fib_rec | 1861.41 | 5.31 | 0.23 | 350.5x | 23.55x |
| alg_matrix | 844.03 | 2.37 | 0.02 | 356.8x | 97.91x |
| alg_mandel_int | 2124.17 | 3.06 | 0.42 | 693.0x | 7.33x |
| alg_sort_bubble | 1442.80 | 4.36 | 0.00 | 331.3x | 1035.56x \* |
| alg_primes | 1177.82 | 2.98 | 0.50 | 394.9x | 5.93x |
| alg_collatz | 2477.53 | 6.99 | 0.94 | 354.6x | 7.46x |
| lang_while | 1530.34 | 2.81 | 0.00 | 544.4x | n/a \* |
| lang_calls | 2216.23 | 5.90 | 0.07 | 375.8x | 86.28x |

Measured 2026-12-11 on Intel(R) Core(TM) i7-8700 CPU @ 3.20GHz, gcc 13.3.0, median of 7 timed runs per binary; whole-process times minus each toolchain's empty-binary floor (C 0.484 ms, Demi native 0.51 ms). VM times are measured in-process by the release engine's -bd executor (demi-engine-release). Excluded by the floor gate (measurement dominated by process startup): alg_sort_bubble, lang_while.

Read: native Demi compilation delivers **350-693x** over the VM and lands within **5.93-97.91x** of gcc -O2 on the same algorithms - a hand-rolled compiler built from this repo's own assembler.
<!-- headline:generated:end -->

## Methodology

Output equality is checked across all three implementations on every
run; the machine spec and UTC date are recorded in every results JSON.

Timing is whole-process wall-clock (`time.perf_counter`, median of N
runs, one warmup). Whole-process times include each toolchain's process
startup -- dynamic loader + libc init for C binaries, the VM runtime
stub for Demi native binaries (~0.5 ms each on the reference machine).
For sub-millisecond kernels that startup IS the measurement, so the
harness:

1. builds an empty C binary and an empty Demi program compiled natively,
   and measures both floors with the same method,
2. reports floor-corrected kernel times (measured minus floor) and
   computes VM/native and native/C on the corrected times,
3. flags any kernel whose native measurement is below `FLOOR_GATE_FACTOR`
   (5x) its toolchain's floor as `floor_gated` -- such a ratio is not
   provable at that kernel size and is excluded from headline ranges.

Because gcc -O2 executes these kernels in 0.02-1 ms (below the ~0.5 ms
startup floor), the C baselines recompute their kernel idempotently per
an argv repeat count and the harness runs them with 1000 in-process
repeats: the reported C time is per kernel execution with startup
amortized to <0.1%, and the repeat loop is fenced against loop-collapse
optimizations (noinline + an opaque argument fence + volatile result
stores). One kernel (`lang_while`) is floor-gated permanently: gcc -O2
computes its nested-loop counters in closed form, so no kernel work
remains to measure. The kernels in `demi/` are sized so their native
runs clear the gate; if a kernel ever reports floor-gated, grow the
kernel (and its C twin by the same factor) rather than trusting the
ratio. The VM column is measured in-process by the **release** engine's
`-bd` executor and has no floor. (It must be the release build: the debug
engine runs the same bytecode ~4x slower under `-O0` with full bounds
validation, which would inflate the VM/native headline by that factor.)

`python3 benchmarks/stamp_results.py` regenerates the headline here,
README's Measured performance section, and the CHANGELOG performance
line from one results JSON -- never edit those numbers by hand.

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
