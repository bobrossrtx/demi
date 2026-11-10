# Benchmarks

This directory contains performance benchmarks for the DemiEngine virtual machine.
Benchmarks use the same in-assembly `.test` directive format as the test framework,
so they behave like tests: parsed, assembled, executed on the VM, and verified with
`.assert_reg` assertions — but each benchmark is measured over multiple iterations
with warmup and reported with timing/instruction statistics.

## Quick Start

```bash
# Run all benchmarks (scans benchmarks/ recursively, 50-benchmark cap)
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

Benchmarks: 50 passed / 50 [fastest bench_reverse_read 0.036ms · slowest bench_inc_dec 9.301ms · combined 96.6ms]
```

## Benchmark Suite (`suite/`)

50 benchmarks across 5 category files (10 each):

| File | Category | Coverage |
| ---- | -------- | -------- |
| `core_arithmetic.bench.asm` | Arithmetic | ADD/SUB/MUL/DIV/MOD loops, mixed arithmetic, inc/dec, wide adds, negate chains |
| `logic_bits.bench.asm` | Logic/Bitwise | AND/OR/XOR/NOT loops, shifts, rotate emulation, bit tests, mask building, CMP chains |
| `control_flow.bench.asm` | Control Flow | counted/nested loops, branch mixes, array walk, early exit, FizzBuzz mix, state machine, unrolling |
| `memory.bench.asm` | Memory | store/load, sequential fill/read, strided access, copy emulation, zero fill, table build |
| `computation.bench.asm` | Computation | fib(20), sum 1..500, GCD, primality of 997, digit sum, Collatz(27), factorial, FPU loop, checksum |

Four benchmarks (in `core_arithmetic` and `memory`) use `.measure "instructions"`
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
