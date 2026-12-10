#!/usr/bin/env python3
"""Live opcode dispatch census.

Executes every byte value 0x00-0xFF as `OP` + 8 zero operand bytes + HALT
via the engine's `-H` path under the sandbox, and counts which values
raise "Invalid opcode". Writes the result as a ready-to-paste constant for
src/config.hpp (OPCODES_DISPATCHABLE).

A byte value counts as dispatched when the run completes without an
"Invalid opcode" / "no progress" report. Ops that time out dispatched too
(they did something and kept running). Values that consume operands get
eight zero bytes so the probe reaches the dispatcher.

Usage:  python3 scripts/opcode_census.py [--engine bin/demi-engine-debug]
"""

import argparse
import subprocess
import sys
import tempfile
import os

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default="bin/demi-engine-debug")
    args = ap.parse_args()

    if not os.path.exists(args.engine):
        print(f"engine not found: {args.engine}", file=sys.stderr)
        return 1

    valid, invalid = [], []
    for b in range(256):
        hexs = f"{b:02X}" + " 00" * 8 + " FF"
        f = tempfile.NamedTemporaryFile("w", suffix=".hex", delete=False)
        f.write(hexs)
        f.close()
        try:
            r = subprocess.run([args.engine, "-H", f.name, "--sandbox"],
                               capture_output=True, text=True, timeout=15)
            out = r.stdout + r.stderr
            if ("Invalid opcode" in out or "unrecognized opcode" in out
                    or "no progress" in out):
                invalid.append(b)
            else:
                valid.append(b)
        except subprocess.TimeoutExpired:
            valid.append(b)
        finally:
            os.unlink(f.name)

    print(f"dispatchable: {len(valid)}/256")
    print(f"non-dispatching ({len(invalid)}): "
          + " ".join(f"0x{b:02X}" for b in invalid))
    print(f"\nconstexpr size_t OPCODES_DISPATCHABLE = {len(valid)};")
    return 0

if __name__ == "__main__":
    sys.exit(main())
