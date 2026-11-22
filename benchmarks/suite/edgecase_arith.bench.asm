; Edge Case Arithmetic Benchmark Suite
; Exercises 32-bit wraparound behavior: overflow-dominant add chains,
; underflow chains, MUL overflow, power-of-two division, MOD with
; degenerate divisors, sign alternation through the wrap boundary and
; increment past 2^32.

.test "bench_edge_overflow_add_chain" {
    .description "Benchmark: large ADD chain wrapping the 32-bit modulus repeatedly"
    .author "bobrossrtx"
    .category "Edge Arithmetic"
    .tag "benchmark"
    .tag "add"
    .tag "overflow"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 4000000000
    LOAD_IMM EBX, 1000000000
    LOAD_IMM ECX, 200
addof_loop:
    ADD EAX, EBX
    DEC ECX
    JNZ addof_loop

    ; 4000000000 + 200*1000000000 wraps 46 times: sum mod 2^32
    .assert_reg ECX, 0
    .assert_reg EAX, 2136537088
}

.test "bench_edge_sub_underflow_chain" {
    .description "Benchmark: repeated SUB driving the register below zero into wraparound"
    .author "bobrossrtx"
    .category "Edge Arithmetic"
    .tag "benchmark"
    .tag "sub"
    .tag "underflow"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "instructions"
    .maxsteps 500000

    LOAD_IMM EAX, 5
    LOAD_IMM EBX, 7
    LOAD_IMM ECX, 300
subuf_loop:
    SUB EAX, EBX
    DEC ECX
    JNZ subuf_loop

    ; 5 - 300*7 = -2095 wraps to 2^32 - 2095
    .assert_reg ECX, 0
    .assert_reg EAX, 4294965201
}

.test "bench_edge_mul_overflow" {
    .description "Benchmark: repeated MUL by 7 overflowing 32 bits many times over"
    .author "bobrossrtx"
    .category "Edge Arithmetic"
    .tag "benchmark"
    .tag "mul"
    .tag "overflow"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 100000
    LOAD_IMM EBX, 7
    LOAD_IMM ECX, 100
mulof_loop:
    MUL EAX, EBX
    DEC ECX
    JNZ mulof_loop

    ; 100000 * 7^100 mod 2^32, far beyond a single wrap
    .assert_reg ECX, 0
    .assert_reg EAX, 3363848864
}

.test "bench_edge_div_pow2_loop" {
    .description "Benchmark: repeated DIV by 2 halving a power-of-two value to 1"
    .author "bobrossrtx"
    .category "Edge Arithmetic"
    .tag "benchmark"
    .tag "div"
    .tag "pow2"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 1048576
    LOAD_IMM EBX, 2
    LOAD_IMM ECX, 20
divp2_loop:
    DIV EAX, EBX
    DEC ECX
    JNZ divp2_loop

    ; 2^20 halved 20 times lands on exactly 1
    .assert_reg ECX, 0
    .assert_reg EAX, 1
}

.test "bench_edge_mod_divisor_one" {
    .description "Benchmark: MOD with divisor 1 (always zero) alternating with ADD"
    .author "bobrossrtx"
    .category "Edge Arithmetic"
    .tag "benchmark"
    .tag "mod"
    .tag "degenerate"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 12345
    LOAD_IMM EBX, 1
    LOAD_IMM ECX, 50
modone_loop:
    MOD EAX, EBX
    ADD EAX, EBX
    DEC ECX
    JNZ modone_loop

    ; x % 1 == 0 every pass, then +1: value pins to 1
    .assert_reg ECX, 0
    .assert_reg EAX, 1
}

.test "bench_edge_mod_near_dividend" {
    .description "Benchmark: MOD with divisor one less than the dividend (always 1)"
    .author "bobrossrtx"
    .category "Edge Arithmetic"
    .tag "benchmark"
    .tag "mod"
    .tag "near"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 1000
    LOAD_IMM EBX, 999
    LOAD_IMM ECX, 30
modnear_loop:
    MOD EAX, EBX
    ADD EAX, EBX
    DEC ECX
    JNZ modnear_loop

    ; 1000 % 999 == 1, then +999 restores 1000: fixed point each pass
    .assert_reg ECX, 0
    .assert_reg EAX, 1000
}

.test "bench_edge_wrap_sign_alt" {
    .description "Benchmark: alternating add/subtract of 2^31 toggling through the sign boundary"
    .author "bobrossrtx"
    .category "Edge Arithmetic"
    .tag "benchmark"
    .tag "wrap"
    .tag "sign"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 1
    LOAD_IMM EBX, 1
    SHL EBX, 31
    LOAD_IMM ECX, 20
wrapalt_loop:
    ADD EAX, EBX
    SUB EAX, EBX
    DEC ECX
    JNZ wrapalt_loop

    ; +2^31 then -2^31 returns exactly to the start value each round
    .assert_reg ECX, 0
    .assert_reg EAX, 1
}

.test "bench_edge_add_self_wrap" {
    .description "Benchmark: ADD X,X doubling chain 1000 times saturating the modulus to zero"
    .author "bobrossrtx"
    .category "Edge Arithmetic"
    .tag "benchmark"
    .tag "add"
    .tag "doubling"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 1500000000
    LOAD_IMM ECX, 1000
selfdbl_loop:
    ADD EAX, EAX
    DEC ECX
    JNZ selfdbl_loop

    ; value * 2^1000: 2^32 divides 2^1000, so the residue is exactly 0
    .assert_reg ECX, 0
    .assert_reg EAX, 0
}

.test "bench_edge_inc_past_wrap" {
    .description "Benchmark: INC chain starting two below 2^32 and wrapping through zero"
    .author "bobrossrtx"
    .category "Edge Arithmetic"
    .tag "benchmark"
    .tag "inc"
    .tag "wrap"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "instructions"
    .maxsteps 500000

    LOAD_IMM EAX, 4294967294
    LOAD_IMM EBX, 200
incwrap_loop:
    INC EAX
    DEC EBX
    JNZ incwrap_loop

    ; 2^32 - 2 + 200 wraps modulo 2^32 down to 198
    .assert_reg EBX, 0
    .assert_reg EAX, 198
}

.test "bench_edge_mul_div_roundtrip" {
    .description "Benchmark: MUL/DIV by 2 round trips through wrapped values with masked cleanup"
    .author "bobrossrtx"
    .category "Edge Arithmetic"
    .tag "benchmark"
    .tag "mul"
    .tag "div"
    .tag "roundtrip"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "instructions"
    .maxsteps 500000

    LOAD_IMM EAX, 3000000000
    LOAD_IMM EBX, 2
    LOAD_IMM ECX, 5
    LOAD_IMM EDI, 65535
muldiv_loop:
    MUL EAX, EBX
    DIV EAX, EBX
    DEC ECX
    JNZ muldiv_loop
    AND EAX, EDI

    ; pass 1 wraps 3e9*2 to 1705032704, /2 restores 852516352 which is a
    ; fixed point of the *2,/2 pair; masked to the low 16 bits = 0x5E00
    .assert_reg ECX, 0
    .assert_reg EAX, 24064
}
