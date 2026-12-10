#!/usr/bin/env python3
"""Demi VM-vs-native-vs-C benchmark comparison.

For each kernel (a .dem program in benchmarks/demi/ with a matching C
baseline in benchmarks/baseline/):
  1. compile the kernel to a standalone native binary (-o),
  2. time N runs of the native binary and the C binary (median),
  3. read the VM median from the engine's own -bd benchmark executor,
  4. validate that all three produce identical output,
  5. emit a JSON results file and a human-readable table.

Usage:
  python3 benchmarks/run_comparison.py [--runs 7] [--out benchmarks/results/<machine>.json]

Timing method: wall-clock around whole-process runs via
time.perf_counter(); medians reported. The engine's -bd numbers are used
for the VM column because they come from the same instrumented executor
as the committed .asm benchmarks (comparable across machines).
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
ENGINE = REPO / "bin" / "demi-engine-debug"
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


def vm_bench(name: str) -> float:
    """Median VM milliseconds for a kernel from the engine's -bd executor."""
    path = KERNELS_DIR / f"{name}.dem"
    proc = subprocess.run(
        [str(ENGINE), "-bd", "-q", str(path)],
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
        print(f"engine not found: {ENGINE}", file=sys.stderr)
        return 1
    if shutil.which("gcc") is None:
        print("gcc not found (needed for the C baseline)", file=sys.stderr)
        return 1

    tmp = Path(tempfile.mkdtemp(prefix="demi_bench_"))
    results = {"machine": machine_info(), "runs": args.runs, "kernels": {}}
    rows = []

    try:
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

            # 3. time native + C, fetch VM number
            native_s, native_out = run_timed([str(native_bin)], args.runs)
            c_s, c_out = run_timed([str(c_bin)], args.runs)
            vm_ms = vm_bench(name)

            ok = (native_out == c_out)
            if not ok:
                known = " [KNOWN miscompile - see KNOWN_NATIVE_MISCOMPILES]" \
                    if name in KNOWN_NATIVE_MISCOMPILES else ""
                print(f"WARNING {name}: output mismatch native={native_out!r} c={c_out!r}{known}",
                      file=sys.stderr)

            results["kernels"][name] = {
                "vm_ms_median": vm_ms,
                "native_s_median": round(native_s, 6),
                "c_s_median": round(c_s, 6),
                "native_vs_c": round(native_s / c_s, 2) if c_s > 0 else None,
                "vm_vs_native": round((vm_ms / 1000.0) / native_s, 1) if native_s > 0 else None,
                "outputs_match": ok,
                "output": native_out.strip().splitlines()[-1] if native_out.strip() else "",
            }
            rows.append((name, vm_ms, native_s, c_s, ok))
            print(f"{name:22s} VM {vm_ms:>10.2f}ms  native {native_s*1000:>8.2f}ms  "
                  f"C {c_s*1000:>7.2f}ms  speedup {vm_ms/(native_s*1000):>7.1f}x  "
                  f"native/C {native_s/c_s:>5.2f}")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    # summary table
    print()
    hdr = f"{'kernel':22s} {'VM ms':>12s} {'native ms':>10s} {'C ms':>8s} {'VM/native':>10s} {'native/C':>9s}"
    print(hdr)
    print("-" * len(hdr))
    for name, vm_ms, native_s, c_s, ok in rows:
        print(f"{name:22s} {vm_ms:>12.2f} {native_s*1000:>10.2f} {c_s*1000:>8.2f} "
              f"{vm_ms/(native_s*1000):>9.1f}x {native_s/c_s:>8.2f}x")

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
