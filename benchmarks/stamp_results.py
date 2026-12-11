#!/usr/bin/env python3
"""Stamp the benchmark numbers from ONE results JSON into the three docs
that quote them (G7): README.md's Measured performance section,
benchmarks/README.md's headline, and CHANGELOG.md's performance bullet.

One JSON, one generator, three stamped views -- the numbers cannot drift.
Re-run after every comparison run:

    python3 benchmarks/run_comparison.py --runs 7
    python3 benchmarks/stamp_results.py [--results benchmarks/results/<host>.json]

Floor-gated kernels are listed in the tables but excluded from the
headline ranges (their whole-process measurement is dominated by process
startup; see run_comparison.py's FLOOR_GATE_FACTOR).
"""

import argparse
import json
import re
import sys
from datetime import datetime, timezone
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent

# (file, start marker, end marker); the generator replaces everything
# between the markers and keeps the markers themselves.
TARGETS = [
    (REPO / "README.md",
     "<!-- benchmarks:generated:start -->", "<!-- benchmarks:generated:end -->"),
    (REPO / "benchmarks" / "README.md",
     "<!-- headline:generated:start -->", "<!-- headline:generated:end -->"),
    (REPO / "CHANGELOG.md",
     "<!-- perf:generated:start -->", "<!-- perf:generated:end -->"),
]


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--results", default=None, help="results JSON path")
    args = ap.parse_args()

    results_path = (Path(args.results) if args.results
                    else REPO / "benchmarks" / "results" / f"{platform.node()}.json")
    if not results_path.exists():
        print(f"results not found: {results_path}", file=sys.stderr)
        return 1
    data = json.loads(results_path.read_text())
    kernels = data.get("kernels", {})
    if not kernels:
        print("no kernels in results", file=sys.stderr)
        return 1
    floors = data.get("floors_ms")
    if not floors:
        print("results predate floor measurement (G7); re-run run_comparison.py",
              file=sys.stderr)
        return 1
    runs = data.get("runs", "?")

    gated = sorted(n for n, r in kernels.items() if r.get("floor_gated"))
    usable = {n: r for n, r in kernels.items() if not r.get("floor_gated")}
    if not usable:
        print("every kernel is floor-gated: no headline numbers to stamp",
              file=sys.stderr)
        return 1

    vm_native = [r["vm_vs_native"] for r in usable.values() if r.get("vm_vs_native")]
    native_c = [r["native_vs_c"] for r in usable.values() if r.get("native_vs_c")]
    vm_native_lo, vm_native_hi = min(vm_native), max(vm_native)
    native_c_lo, native_c_hi = min(native_c), max(native_c)

    machine = data.get("machine", {})
    cpu = machine.get("cpu", "unknown CPU")
    gcc = machine.get("gcc", "gcc")
    m = re.search(r"\d+\.\d+(\.\d+)?", gcc)
    gcc = f"gcc {m.group(0)}" if m else "gcc"
    date = (machine.get("date_utc") or datetime.now(timezone.utc).isoformat())[:10]
    meta = (f"Measured {date} on {cpu}, {gcc}, median of {runs} timed runs "
            f"per binary; whole-process times minus each toolchain's "
            f"empty-binary floor (C {floors['c']} ms, Demi native "
            f"{floors['demi_native']} ms). VM times are measured in-process "
            f"by the release engine's -bd executor ({data.get('engine', 'demi-engine-release')}).")

    gate_note = ""
    if gated:
        gate_note = (f" Excluded by the floor gate (measurement dominated by "
                     f"process startup): {', '.join(gated)}.")

    # README.md: prose + wide table + stamp line.
    rows = []
    for name, r in kernels.items():
        gate = " \\*" if r.get("floor_gated") else ""
        nc = f"{r['native_vs_c']}x" if r.get("native_vs_c") is not None else "n/a"
        rows.append(f"| {name} | {r['vm_ms_median']:.2f} ms | "
                    f"{r['native_s_corrected_ms']:.2f} ms | "
                    f"{r['c_s_corrected_ms']:.2f} ms | "
                    f"{r['vm_vs_native']}x | {nc}{gate} |")
    table = "\n".join(
        ["| kernel | VM | native | C (gcc -O2) | VM/native | native/C |",
         "|---|---:|---:|---:|---:|---:|"] + rows)
    if gated:
        table += ("\n\n\\* floor-gated: whole-process time within 5x of the "
                  "toolchain's empty-binary startup; the ratio is not provable "
                  "at this kernel size.")
    readme_block = (
        f"Native compilation runs the same Demi source **{vm_native_lo:.0f}-{vm_native_hi:.0f}x "
        f"faster than the VM** and within **{native_c_lo:.2f}-{native_c_hi:.2f}x of "
        f"gcc -O2** on identical algorithms (floor-corrected kernel times; "
        f"{len(usable)} of {len(kernels)} kernels above the floor gate). "
        f"Output is verified identical across VM, native, and a C baseline for "
        f"every kernel - `benchmarks/run_comparison.py` fails the run on any "
        f"mismatch.\n\n{table}\n\n{meta} "
        f"Methodology and reproducible results: "
        f"[benchmarks/README.md](benchmarks/README.md).")

    # benchmarks/README.md: headline table + read paragraph.
    brows = []
    for name, r in kernels.items():
        gate = " \\*" if r.get("floor_gated") else ""
        nc = f"{r['native_vs_c']}x" if r.get("native_vs_c") is not None else "n/a"
        brows.append(f"| {name} | {r['vm_ms_median']:.2f} | "
                     f"{r['native_s_corrected_ms']:.2f} | "
                     f"{r['c_s_corrected_ms']:.2f} | "
                     f"{r['vm_vs_native']}x | {nc}{gate} |")
    btable = "\n".join(
        ["| kernel        |   VM ms | native ms | C ms | VM/native | native/C |",
         "|---------------|--------:|----------:|-----:|----------:|---------:|"] + brows)
    benchmarks_block = (
        f"Latest results (floor-corrected; see methodology below):\n\n{btable}\n\n"
        f"{meta}{gate_note}\n\n"
        f"Read: native Demi compilation delivers **{vm_native_lo:.0f}-{vm_native_hi:.0f}x** "
        f"over the VM and lands within **{native_c_lo:.2f}-{native_c_hi:.2f}x** of "
        f"gcc -O2 on the same algorithms - a hand-rolled compiler built from "
        f"this repo's own assembler.")

    # CHANGELOG.md: the performance-range bullet.
    changelog_block = (
        f"- **Native code within {native_c_lo:.2f}-{native_c_hi:.2f}x of gcc -O2** and "
        f"**{vm_native_lo:.0f}-{vm_native_hi:.0f}x faster than the VM** on the same "
        f"kernels (floor-corrected, {len(usable)}/{len(kernels)} kernels above the "
        f"floor gate), with native/VM/C output verified identical. Generated from "
        f"one results JSON by `benchmarks/stamp_results.py`; do not edit by hand.")

    stamp = [readme_block, benchmarks_block, changelog_block]

    failed = False
    for (path, start, end), block in zip(TARGETS, stamp):
        text = path.read_text()
        si = text.find(start)
        ei = text.find(end)
        if si == -1 or ei == -1 or ei < si:
            print(f"markers missing in {path}: {start!r} / {end!r}", file=sys.stderr)
            failed = True
            continue
        new_text = (text[:si] + start + "\n" + block.strip() + "\n" + end
                    + text[ei + len(end):])
        path.write_text(new_text)
        print(f"stamped {path.relative_to(REPO)}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
