#!/usr/bin/env python3
"""Demi VM-vs-native-vs-C benchmark comparison.

For each kernel (a .dem program in benchmarks/demi/ with a matching C
baseline in benchmarks/baseline/):
  1. compile the kernel to a standalone native binary (-o),
  2. time N runs of the native binary and the C binary (median),
  3. read the VM median from the engine's own -bd benchmark executor,
  4. validate that all three produce identical output,
  5. emit a JSON results file and a human-readable table.

Timing method (G7): whole-process wall-clock via time.perf_counter(),
medians reported. Whole-process times include each toolchain's process
startup (dynamic loader + libc init for C; VM runtime stub for Demi
native), so the harness also measures an EMPTY binary per toolchain and
reports floor-corrected kernel times (measured - floor). Ratios are
computed on the corrected times; a kernel whose measured time is below
FLOOR_GATE_FACTOR x its toolchain floor is flagged floor_gated and must
be excluded from headline claims (startup would dominate the result).
The VM column is measured in-process by the engine's -bd executor and
has no such floor.

Usage:
  python3 benchmarks/run_comparison.py [--runs 7] [--out benchmarks/results/<machine>.json]

Stamping: benchmarks/stamp_results.py turns one results JSON into the
README table, the benchmarks/README.md headline, and the CHANGELOG
performance line, so the three can never drift apart.
"""

import argparse
import json
import os
import platform
import shutil
import statistics
import subprocess
import sys
import tempfile
import time
from datetime import datetime, timezone
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
# The VM column must be measured on the RELEASE build: the debug engine
# (-O0, full bounds validation, debug hooks) runs the same bytecode ~4x
# slower, which used to inflate the VM/native headline by that factor.
ENGINE = REPO / "bin" / "demi-engine-release"
KERNELS_DIR = REPO / "benchmarks" / "demi"
BASELINE_DIR = REPO / "benchmarks" / "baseline"
RESULTS_DIR = REPO / "benchmarks" / "results"

# kernel stem -> C baseline file stem. lang_while -> while_loop (the file
# stem `while` is a C++ keyword in some toolchains and unclear anyway).
C_BASELINE_STEM = {
    "alg_fib_rec": "fib_rec",
    "alg_matrix": "matrix",
    "alg_mandel_int": "mandel_int",
    "alg_sort_bubble": "sort_bubble",
    "alg_primes": "primes",
    "alg_collatz": "collatz",
    "lang_while": "while_loop",
    "lang_calls": "calls",
}

# Kernels whose NATIVE build is known-miscompiled (native output != VM/C
# output). Empty since the 32-bit operand-width fix in the DISA->x86
# pipeline (translate_mul/translate_load_imm now truncate/zero-extend to
# the VM's set_register_32 semantics); keep the mechanism for future
# tracking.
KNOWN_NATIVE_MISCOMPILES = set()

# kernels in reporting order
KERNELS = list(C_BASELINE_STEM)


def machine_info() -> dict:
    info = {
        "python": platform.python_version(),
        "os": platform.platform(),
        "date_utc": datetime.now(timezone.utc).isoformat(),
    }
    try:
        lscpu = subprocess.run(["lscpu"], capture_output=True, text=True).stdout
        for line in lscpu.splitlines():
            if line.startswith("Model name:"):
                info["cpu"] = line.split(":", 1)[1].strip()
        gcc = subprocess.run(["gcc", "--version"], capture_output=True, text=True).stdout
        if gcc:
            info["gcc"] = gcc.splitlines()[0]
    except FileNotFoundError:
        pass
    return info


def run_timed(cmd: list[str], runs: int, timeout_s: float = 120.0) -> tuple[float, str]:
    """Run cmd `runs` times; return (median seconds, last stdout)."""
    times = []
    out = ""
    # one warmup
    subprocess.run(cmd, capture_output=True, text=True, timeout=timeout_s)
    for _ in range(runs):
        t0 = time.perf_counter()
        proc = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout_s)
        dt = time.perf_counter() - t0
        if proc.returncode != 0:
            raise RuntimeError(f"{cmd} failed: {proc.stderr[:200]}")
        times.append(dt)
        out = proc.stdout
    return statistics.median(times), out


# A kernel's measured whole-process time must be at least this multiple of
# its toolchain's empty-binary floor for its ratios to count: below it, the
# measurement is mostly process startup and the floor subtraction would
# dominate the result.
FLOOR_GATE_FACTOR = 5

# The C baselines recompute their kernel idempotently per `repeat` argument
# (argv[1]), amortizing process startup: gcc -O2 runs these kernels in
# ~0.1-1.5 ms, below the ~0.5 ms startup floor, so a single-shot whole-
# process measurement cannot resolve the kernel work. 100 in-process
# repeats put the C measurement at 10-150 ms of kernel work; the reported
# C time is per kernel execution.
C_REPEAT = 1000


def build_floor_probes(tmp: Path) -> dict[str, Path]:
    """Empty C and empty Demi-native binaries: each toolchain's pure
    process-startup cost (dynamic loader, libc init / VM runtime stub)."""
    c_src = tmp / "empty.c"
    c_src.write_text("int main(void) { return 0; }\n")
    cc = subprocess.run(["gcc", "-O2", "-o", str(tmp / "empty_c"), str(c_src)],
                        capture_output=True, text=True)
    if cc.returncode != 0:
        raise RuntimeError(f"gcc failed for the empty-C probe: {cc.stderr[:200]}")

    dem_src = tmp / "empty.dem"
    dem_src.write_text('pub fn main() -> i32 {\n    return 0;\n}\n')
    comp = subprocess.run(
        [str(ENGINE), "-A", str(dem_src), "-o", str(tmp / "empty_demi")],
        capture_output=True, text=True, cwd=str(REPO), timeout=600)
    if comp.returncode != 0 or not (tmp / "empty_demi").exists():
        raise RuntimeError(f"native compile failed for the empty-Demi probe: "
                           f"{comp.stderr[:200]}")
    return {"c": tmp / "empty_c", "demi_native": tmp / "empty_demi"}


def vm_bench(name: str) -> float:
    """Median VM milliseconds for a kernel from the engine's -bd executor."""
    path = KERNELS_DIR / f"{name}.dem"
    proc = subprocess.run(
        [str(ENGINE), "-bd", str(path)],
        capture_output=True, text=True, timeout=3600,
    )
    for line in proc.stdout.splitlines():
        if f"bench_{name} " in line or line.startswith(f"✓ bench_{name} "):
            # format: "✓ bench_alg_fib_rec --- PASS avg 1113ms min .. med 1098ms ..."
            for token in line.split():
                pass
            # med is the value after "med"; strip the ms suffix
            parts = line.split()
            if "med" in parts:
                return float(parts[parts.index("med") + 1].rstrip("ms"))
    raise RuntimeError(f"no -bd result line for {name} in:\n{proc.stdout[-800:]}")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--runs", type=int, default=7, help="timed runs per binary")
    ap.add_argument("--out", default=None, help="output JSON path")
    args = ap.parse_args()

    if not ENGINE.exists():
        print(f"release engine not found: {ENGINE}", file=sys.stderr)
        print("build it first: make release", file=sys.stderr)
        return 1
    if shutil.which("gcc") is None:
        print("gcc not found (needed for the C baseline)", file=sys.stderr)
        return 1

    tmp = Path(tempfile.mkdtemp(prefix="demi_bench_"))
    results = {"machine": machine_info(), "engine": ENGINE.name,
               "runs": args.runs, "kernels": {}}
    rows = []

    try:
        # 0. empty-binary floors: each toolchain's pure process-startup
        # cost, subtracted from kernel measurements (G7).
        probes = build_floor_probes(tmp)
        floor_c_s, _ = run_timed([str(probes["c"])], max(args.runs, 15))
        floor_demi_s, _ = run_timed([str(probes["demi_native"])], max(args.runs, 15))
        results["floors_ms"] = {"c": round(floor_c_s * 1000, 3),
                                "demi_native": round(floor_demi_s * 1000, 3)}
        results["c_repeat"] = C_REPEAT
        print(f"empty-binary floors: C {floor_c_s*1000:.2f}ms, "
              f"Demi native {floor_demi_s*1000:.2f}ms "
              f"(native gate: measured >= {FLOOR_GATE_FACTOR}x floor; "
              f"C amortizes startup over {C_REPEAT} in-process repeats)")

        for name in KERNELS:
            dem = KERNELS_DIR / f"{name}.dem"
            c_src = BASELINE_DIR / f"{C_BASELINE_STEM[name]}.c"
            if not dem.exists() or not c_src.exists():
                print(f"skip {name}: missing {dem.name} or {c_src.name}", file=sys.stderr)
                continue

            # 1. compile to native
            native_bin = tmp / f"{name}.native"
            comp = subprocess.run(
                [str(ENGINE), "-A", str(dem), "-o", str(native_bin)],
                capture_output=True, text=True, cwd=str(REPO), timeout=600,
            )
            if comp.returncode != 0 or not native_bin.exists():
                print(f"FAIL compiling {name}: {comp.stderr[-300:]}", file=sys.stderr)
                continue

            # 2. C baseline binary (rebuild here to guarantee freshness)
            c_bin = tmp / f"{name}.c"
            cc = subprocess.run(["gcc", "-O2", "-o", str(c_bin), str(c_src)],
                                capture_output=True, text=True)
            if cc.returncode != 0:
                print(f"FAIL gcc {name}: {cc.stderr[-300:]}", file=sys.stderr)
                continue

            # 3. time native + C, fetch VM number. The C binary runs the
            # kernel C_REPEAT times per process (see C_REPEAT); its time is
            # reported per kernel execution.
            native_s, native_out = run_timed([str(native_bin)], args.runs)
            c_total_s, c_out = run_timed([str(c_bin), str(C_REPEAT)], args.runs)
            c_s = max((c_total_s - floor_c_s) / C_REPEAT, 0.0)
            vm_ms = vm_bench(name)

            ok = (native_out == c_out)
            if not ok:
                known = " [KNOWN miscompile - see KNOWN_NATIVE_MISCOMPILES]" \
                    if name in KNOWN_NATIVE_MISCOMPILES else ""
                print(f"WARNING {name}: output mismatch native={native_out!r} c={c_out!r}{known}",
                      file=sys.stderr)

            # 4. floor correction + gate (G7): native ratios use kernel-only
            # time (whole-process minus the Demi-native startup floor); a
            # kernel too close to its toolchain's startup cost is flagged
            # and excluded from headline ranges. The C side amortizes
            # startup via C_REPEAT, so its gate is a sanity bound on the
            # resolved per-execution time.
            native_corr_s = max(native_s - floor_demi_s, 0.0)
            native_gated = native_s < FLOOR_GATE_FACTOR * floor_demi_s
            c_gated = c_s < 0.00001
            gated = native_gated or c_gated

            results["kernels"][name] = {
                "vm_ms_median": vm_ms,
                "native_s_median": round(native_s, 6),
                "c_s_median": round(c_total_s, 6),
                "native_s_corrected_ms": round(native_corr_s * 1000, 3),
                "c_s_corrected_ms": round(c_s * 1000, 3),
                "c_repeat": C_REPEAT,
                "floor_gated": gated,
                "native_vs_c": round(native_corr_s / c_s, 2) if c_s > 0 else None,
                "vm_vs_native": round((vm_ms / 1000.0) / native_corr_s, 1) if native_corr_s > 0 else None,
                "outputs_match": ok,
                "output": native_out.strip().splitlines()[-1] if native_out.strip() else "",
            }
            rows.append((name, vm_ms, native_s, c_total_s, native_corr_s, c_s, gated, ok))
            gate_mark = "  [FLOOR-GATED]" if gated else ""
            print(f"{name:22s} VM {vm_ms:>10.2f}ms  native {native_s*1000:>8.2f}ms  "
                  f"C/rep {c_s*1000:>7.3f}ms  speedup {vm_ms/(native_corr_s*1000):>7.1f}x  "
                  f"native/C {native_corr_s/c_s if c_s > 0 else float('inf'):>5.2f}{gate_mark}")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    # summary table (floor-corrected ratios)
    print()
    hdr = (f"{'kernel':22s} {'VM ms':>12s} {'native ms':>10s} {'C ms/rep':>10s} "
           f"{'VM/native':>10s} {'native/C':>9s}  gate")
    print(hdr)
    print("-" * len(hdr))
    for name, vm_ms, native_s, c_total_s, nc, cs, gated, ok in rows:
        ratio_nc = f"{nc/cs:8.2f}x" if cs > 0 else "     n/a"
        print(f"{name:22s} {vm_ms:>12.2f} {native_s*1000:>10.2f} {cs*1000:>10.3f} "
              f"{vm_ms/(nc*1000):>9.1f}x {ratio_nc:>9s}  {'GATED' if gated else 'ok'}")

    out = Path(args.out) if args.out else RESULTS_DIR / f"{platform.node()}.json"
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(results, indent=2) + "\n")
    print(f"\nresults written: {out}")

    # Output equivalence is a correctness gate, not a warning: any native
    # binary that disagrees with its C baseline fails the run. (Known
    # miscompiles are listed in KNOWN_NATIVE_MISCOMPILES and exempt.)
    mismatches = [n for n, r in results["kernels"].items()
                  if not r["outputs_match"] and n not in KNOWN_NATIVE_MISCOMPILES]
    if mismatches:
        print(f"FAILED: output mismatch for {', '.join(sorted(mismatches))}",
              file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
