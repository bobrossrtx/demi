#!/usr/bin/env bash
# ============================================================
# Demi Library System Regression Tests
# ============================================================
# Covers the #include preprocessor directive and library
# resolution: module form, file form, aliasing, and the
# failure paths (missing include, unknown library,
# declarations-only headers).
# Run: bash tests/regression_libraries.sh
# ============================================================
set -u

DEMI="./bin/demi-engine-debug"
WORK=$(mktemp -d)
PASS=0
FAIL=0

RED='\033[31m'
GREEN='\033[32m'
RESET='\033[0m'

cleanup() { rm -rf "$WORK"; }
trap cleanup EXIT

check() {
    local name="$1" expected="$2" actual="$3"
    if printf '%s' "$actual" | grep -q "$expected"; then
        printf "  ${GREEN}✓${RESET} %s\n" "$name"
        PASS=$((PASS+1))
    else
        printf "  ${RED}✗${RESET} %s\n" "$name"
        printf "      ${RED}expected: %s${RESET}\n" "$expected"
        printf "      ${RED}got:      %s${RESET}\n" "$(printf '%s' "$actual" | head -c 120)"
        FAIL=$((FAIL+1))
    fi
}

# --- 1. Module form: installed library (make install-stdlib required) ---
cat > "$WORK/mod.dem" <<'EOF'
#include Console = <stdlib.io.console>;
#include Math = <stdlib.numeric.math>;

pub fn main() -> i32 {
    Console.print("mod: ");
    Console.print_int(Math.clamp(150, 0, 100));
    Console.print_i32(10);
    return 0;
}
EOF
out=$("$DEMI" -A "$WORK/mod.dem" 2>/dev/null)
check "module form: installed library resolves" "mod: 100" "$out"

# --- 2. Alias independence: alias differs from header namespace ---
cat > "$WORK/alias.dem" <<'EOF'
#include Out = <stdlib.io.console>;

pub fn main() -> i32 {
    Out.println("aliased");
    return 0;
}
EOF
out=$("$DEMI" -A "$WORK/alias.dem" 2>/dev/null)
check "alias differs from declared namespace" "aliased" "$out"

# --- 3. File form: header inside a library tree (conf found up the walk) ---
mkdir -p "$WORK/proj"
cat > "$WORK/proj/file.dem" <<EOF
#include Console = ("$(pwd)/stdlib/io/console.demh");

pub fn main() -> i32 {
    Console.println("file form");
    return 0;
}
EOF
out=$("$DEMI" -A "$WORK/proj/file.dem" 2>/dev/null)
check "file form with library.conf discovery" "file form" "$out"

# --- 4. Missing include: unknown library call fails to compile ---
cat > "$WORK/noinc.dem" <<'EOF'
pub fn main() -> i32 {
    Console.println("nope");
    return 0;
}
EOF
out=$("$DEMI" -A "$WORK/noinc.dem" 2>&1)
check "no include: compile fails" "Unknown library call: Console.println" "$out"

# --- 5. Unknown library: module not found ---
cat > "$WORK/badlib.dem" <<'EOF'
#include Console = <nosuchlib.io.console>;

pub fn main() -> i32 {
    return 0;
}
EOF
out=$("$DEMI" -A "$WORK/badlib.dem" 2>&1)
check "unknown library: parse fails" "library module not found" "$out"

# --- 6. Declarations-only file include warns at load ---
mkdir -p "$WORK/solo"
cat > "$WORK/solo/header.demh" <<'EOF'
namespace console {
    fn print(s: str) -> void;
}
EOF
cat > "$WORK/solo/solo.dem" <<'EOF'
#include Console = ("header.demh");

pub fn main() -> i32 {
    return 0;
}
EOF
out=$("$DEMI" -A "$WORK/solo/solo.dem" 2>&1)
check "declarations-only include warns" "no native library" "$out"

# --- 7. Native compilation uses installed libraries too ---
out=$("$DEMI" -A "$WORK/mod.dem" -o "$WORK/mod_nat" 2>&1 && "$WORK/mod_nat" 2>/dev/null)
check "native build with installed libraries" "mod: 100" "$out"

# --- 8. Duplicate include is idempotent (C-header semantics) ---
cat > "$WORK/dup.dem" <<'EOF'
#include Console = <stdlib.io.console>;
#include Console = <stdlib.io.console>;

pub fn main() -> i32 {
    Console.println("dup");
    return 0;
}
EOF
out=$("$DEMI" -A "$WORK/dup.dem" 2>/dev/null)
check "duplicate #include is idempotent" "dup" "$out"

printf '\n───────────────────────────────────────────\n'
printf "  ${GREEN}Passed: $PASS${RESET}  ${RED}Failed: $FAIL${RESET}\n"
printf '───────────────────────────────────────────\n'
[ "$FAIL" -eq 0 ]
