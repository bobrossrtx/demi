#!/usr/bin/env bash
# ============================================================
# [dynamic] / [override] Regression Tests
# ============================================================
# Covers overridable function bases, override chains, extern
# overrides of library functions, bare-name shadowing, and the
# [dynamic(lib)] shared-object binding.
# Run: bash tests/regression_dynamics.sh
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

# --- 1. dynamic base + override replaces the body ---
cat > "$WORK/ovr1.dem" <<'EOF'
#include Console = <stdlib.io.console>;

namespace fmt {
    [dynamic]
    pub fn wrap(x: i32) -> i32 {
        return x;
    }
}

namespace fmt {
    [override]
    pub fn wrap(x: i32) -> i32 {
        return x * 2;
    }
}

pub fn main() -> i32 {
    Console.print_int(fmt.wrap(21));
    Console.print_i32(10);
    return 0;
}
EOF
out=$("$DEMI" -A "$WORK/ovr1.dem" 2>/dev/null)
check "override replaces dynamic body" "42" "$out"

# --- 2. override chain: last override wins ---
cat > "$WORK/ovr2.dem" <<'EOF'
#include Console = <stdlib.io.console>;

namespace fmt {
    [dynamic]
    pub fn wrap(x: i32) -> i32 { return x; }
}
namespace fmt {
    [override]
    pub fn wrap(x: i32) -> i32 { return x + 1; }
}
namespace fmt {
    [override]
    pub fn wrap(x: i32) -> i32 { return x + 2; }
}

pub fn main() -> i32 {
    Console.print_int(fmt.wrap(10));
    Console.print_i32(10);
    return 0;
}
EOF
out=$("$DEMI" -A "$WORK/ovr2.dem" 2>/dev/null)
check "override chain: last wins" "12" "$out"

# --- 3. dynamic without override: base body used ---
cat > "$WORK/ovr3.dem" <<'EOF'
#include Console = <stdlib.io.console>;

namespace fmt {
    [dynamic]
    pub fn wrap(x: i32) -> i32 { return x + 100; }
}

pub fn main() -> i32 {
    Console.print_int(fmt.wrap(1));
    Console.print_i32(10);
    return 0;
}
EOF
out=$("$DEMI" -A "$WORK/ovr3.dem" 2>/dev/null)
check "dynamic base without override uses base body" "101" "$out"

# --- 4. override of a library extern replaces it ---
cat > "$WORK/ovr4.dem" <<'EOF'
#include Console = <stdlib.io.console>;

namespace console {
    [override]
    pub fn print(s: str) {
        Console.print_i32(91);
        Console.print_i32(93);
    }
}

pub fn main() -> i32 {
    Console.print("ignored");
    Console.print_i32(10);
    return 0;
}
EOF
out=$("$DEMI" -A "$WORK/ovr4.dem" 2>/dev/null)
check "override replaces library extern (pure replacement)" "\[\]" "$out"

# --- 5. override without dynamic base: compile error ---
cat > "$WORK/ovr5.dem" <<'EOF'
namespace n {
    [override]
    pub fn f() -> i32 { return 1; }
}
pub fn main() -> i32 { return 0; }
EOF
out=$("$DEMI" -A "$WORK/ovr5.dem" 2>&1)
check "override without dynamic base fails" "no \[dynamic\] base" "$out"

# --- 6. bare-name call resolves to the unique dotted declaration ---
cat > "$WORK/ovr6.dem" <<'EOF'
#include Console = <stdlib.io.console>;

namespace fmt {
    [dynamic]
    pub fn wrap(x: i32) -> i32 { return x * 3; }
}

pub fn main() -> i32 {
    Console.print_int(wrap(11));
    Console.print_i32(10);
    return 0;
}
EOF
out=$("$DEMI" -A "$WORK/ovr6.dem" 2>/dev/null)
check "bare call resolves unique dotted name" "33" "$out"

# --- 7. [dynamic("libc.so.6")] binds a system shared object ---
cat > "$WORK/ovr7.dem" <<'EOF'
#include Console = <stdlib.io.console>;

namespace libc {
    [dynamic("libc.so.6")]
    pub fn abs(x: i32) -> i32;
}

pub fn main() -> i32 {
    Console.print_int(libc.abs(-42));
    Console.print_i32(10);
    return 0;
}
EOF
out=$("$DEMI" -A "$WORK/ovr7.dem" 2>/dev/null)
check "[dynamic(lib)] binds an external shared object" "42" "$out"

# --- 8. signature mismatch on override: compile error ---
cat > "$WORK/ovr8.dem" <<'EOF'
namespace fmt {
    [dynamic]
    pub fn wrap(x: i32) -> i32 { return x; }
}
namespace fmt {
    [override]
    pub fn wrap(x: i32, y: i32) -> i32 { return x; }
}
pub fn main() -> i32 { return 0; }
EOF
out=$("$DEMI" -A "$WORK/ovr8.dem" 2>&1)
check "override signature mismatch fails" "signature mismatch" "$out"

printf '\n───────────────────────────────────────────\n'
printf "  ${GREEN}Passed: $PASS${RESET}  ${RED}Failed: $FAIL${RESET}\n"
printf '───────────────────────────────────────────\n'
[ "$FAIL" -eq 0 ]
