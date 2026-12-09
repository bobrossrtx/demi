#!/usr/bin/env bash
# ============================================================
# Demi Language Regression Test Suite
# ============================================================
# Tests all .dem examples in both VM (-A) and native (-o) modes.
# Each test has an expected output pattern to match.
# Run: make test-demi
# ============================================================
set -u

DEMI="./bin/demi-engine-debug"
EXAMPLES_DIR="examples/demi"
BIN_DIR="examples/bin/demi"
PASS=0
FAIL=0
SKIP=0

RED='\033[31m'
GREEN='\033[32m'
YELLOW='\033[33m'
CYAN='\033[36m'
RESET='\033[0m'

# --- Test definition: name, expected_output_regex ---
# Both VM and native modes must produce output matching the pattern.
TESTS=(
  "hello|Hello"
  "fib|0 1 1 2 3 5 8 13 21 34 55"
  "fizzbuzz|1 2 FIZZ 4 BUZZ FIZZ 7 8 FIZZ BUZZ 11 FIZZ 13 14 FIZZBUZZ"
  "math|49 27"
  "point|30"
  "pointers|null ok"
  "classes|Counter: 510"
  "dynamics|chained: 16"
  "test_namespaces|100 99 5"
  "test_classes|6"
  "test_visibility|77"
  "stdlib_showcase|from_int=-4096"
  "stdlib_showcase|random_const=1010"
  "stdlib_showcase|cmp_mem=0"
  "test_types|4 8 12"
  "test_types|1100 65540"
  "test_calls_loops|acc=1499500 acc2=124750"
  "test_calls_loops|test_calls_loops ok"
  "test_arrays_dynamic|a=17010003 b=31018005"
  "test_arrays_dynamic|chk=11868"
  "test_arrays_dynamic|test_arrays_dynamic ok"
  "test_format_strings|Hello Demi, n=42 sum=45 flag=true"
  "test_str_ext|trim=\[hello\]"
  "test_str_ext|count=3"
  "test_str_ext|replace=a"
  "test_file_io|written=10"
  "test_file_io|read=hello file"
  "test_fs|entries=4"
  "test_fs|found_dir=1"
  "test_fs|cleanup=0"
  "test_typed_literals|c=4000000000"
  "test_typed_literals|big=3000000000"
  "test_str_split_join|fields=3"
  "test_str_split_join|joined=a"
  "test_format_strings|braces: {literal} done"
  "test_deep_recursion|even100=1 deep5000=5000"
  "test_deep_recursion|sum100=5050"
  "test_deep_recursion|test_deep_recursion ok"
)

mkdir -p "$BIN_DIR"

run_one() {
    local name="$1"
    local expected="$2"
    local src="$EXAMPLES_DIR/$name.dem"
    local bin="$BIN_DIR/$name"
    local out
    local rc

    if [ ! -f "$src" ]; then
        printf "  ${YELLOW}○${RESET} %s (missing source)\n" "$name"
        SKIP=$((SKIP+1))
        return
    fi

    # --- VM mode ---
    out=$(timeout 30 "$DEMI" -A "$src" 2>/dev/null | tr -d '\0')
    rc=$?
    if [ $rc -ne 0 ] || ! printf '%s' "$out" | grep -q "$expected"; then
        printf "  ${RED}✗${RESET} %s (VM)\n" "$name"
        printf "      ${RED}expected: %s${RESET}\n" "$expected"
        printf "      ${RED}got:      %s${RESET}\n" "$(printf '%s' "$out" | head -c 120 | tr '\n' ' ')"
        FAIL=$((FAIL+1))
        return
    fi

    # --- Native mode ---
    if ! timeout 30 "$DEMI" -A "$src" -o "$bin" >/dev/null 2>&1; then
        printf "  ${RED}✗${RESET} %s (native compile)\n" "$name"
        FAIL=$((FAIL+1))
        return
    fi
    chmod +x "$bin"
    out=$(timeout 15 "$bin" 2>/dev/null | tr -d '\0')
    rc=$?
    if [ $rc -ne 0 ] || ! printf '%s' "$out" | grep -q "$expected"; then
        printf "  ${RED}✗${RESET} %s (native run)\n" "$name"
        printf "      ${RED}expected: %s${RESET}\n" "$expected"
        printf "      ${RED}got:      %s${RESET}\n" "$(printf '%s' "$out" | head -c 120 | tr '\n' ' ')"
        FAIL=$((FAIL+1))
        return
    fi

    printf "  ${GREEN}✓${RESET} %s (VM + native)\n" "$name"
    PASS=$((PASS+1))
}

echo -e "${CYAN}═══ Demi Language Regression Tests ═══${RESET}"
for spec in "${TESTS[@]}"; do
    name="${spec%%|*}"
    expected="${spec#*|}"
    run_one "$name" "$expected"
done

echo -e "${CYAN}───────────────────────────────────────────${RESET}"
echo -e "  ${GREEN}Passed: $PASS${RESET}  ${RED}Failed: $FAIL${RESET}  ${YELLOW}Skipped: $SKIP${RESET}"
echo -e "${CYAN}───────────────────────────────────────────${RESET}"

[ $FAIL -eq 0 ] || exit 1
