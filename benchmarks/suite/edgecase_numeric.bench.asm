; Edge Case Numeric Benchmark Suite
; Integer algorithm edges: Newton square root, LCG pseudo-random walk,
; reciprocal summation, base-2 log by shifting, decimal digit extraction,
; GCD by subtraction, prime trial division, binomial coefficients,
; fixed-point multiply and saturating add emulation.

.test "bench_edge_isqrt_newton" {
    .description "Benchmark: integer sqrt of 1000000 via Newton iterations"
    .author "bobrossrtx"
    .category "Edge Numeric"
    .tag "benchmark"
    .tag "sqrt"
    .tag "newton"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 1000000
    LOAD_IMM ESI, 1000000
    LOAD_IMM EDI, 1
isqrt_loop:
    MOV EBX, EAX
    DIV EBX, ESI
    ADD EBX, ESI
    SHR EBX, 1
    CMP EBX, ESI
    JGE isqrt_done
    MOV ESI, EBX
    INC EDI
    LOAD_IMM EDX, 40
    CMP EDI, EDX
    JL isqrt_loop
isqrt_done:
    LOAD_IMM EDX, 1000
    CMP ESI, EDX
    JNE isqrt_fail
    LOAD_IMM EAX, 1
    JMP isqrt_end
isqrt_fail:
    LOAD_IMM EAX, 0
isqrt_end:
    ; Newton on n=1000000 converges to 1000 in 12 improving iterations
    .assert_reg EAX, 1
    .assert_reg ESI, 1000
    .assert_reg EDI, 13
}

.test "bench_edge_lcg_walk" {
    .description "Benchmark: 100 rounds of an LCG pseudo-random walk with 31-bit modulus"
    .author "bobrossrtx"
    .category "Edge Numeric"
    .tag "benchmark"
    .tag "lcg"
    .tag "prng"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 1
    LOAD_IMM EBX, 1103515245
    LOAD_IMM ECX, 100
    LOAD_IMM ESI, 2147483647
lcg_loop:
    MUL EAX, EBX
    LOAD_IMM EDI, 12345
    ADD EAX, EDI
    AND EAX, ESI
    DEC ECX
    JNZ lcg_loop
    LOAD_IMM EDI, 32767
    AND EAX, EDI

    ; deterministic wrapped state after 100 rounds; final AND 32767
    .assert_reg ECX, 0
    .assert_reg EAX, 3549
}

.test "bench_edge_recip_sum" {
    .description "Benchmark: harmonic floor sum of 10000/i for i = 1..100"
    .author "bobrossrtx"
    .category "Edge Numeric"
    .tag "benchmark"
    .tag "reciprocal"
    .tag "division"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "instructions"
    .maxsteps 500000

    LOAD_IMM EAX, 0
    LOAD_IMM ESI, 1
    LOAD_IMM ECX, 101
    LOAD_IMM EDI, 10000
recip_loop:
    MOV EBX, EDI
    DIV EBX, ESI
    ADD EAX, EBX
    INC ESI
    CMP ESI, ECX
    JNE recip_loop

    ; sum of floor(10000/i), i = 1..100 = 51834
    .assert_reg EAX, 51834
    .assert_reg ESI, 101
}

.test "bench_edge_log2_shift" {
    .description "Benchmark: base-2 logarithms of six fixed values via SHR count loops"
    .author "bobrossrtx"
    .category "Edge Numeric"
    .tag "benchmark"
    .tag "log2"
    .tag "shift"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 0
    LOAD_IMM EBP, 0
    LOAD_IMM EDI, 1
    MOV ESI, EDI
    LOAD_IMM ECX, 0
log2_l1:
    CMP ESI, EBP
    JZ log2_d1
    INC ECX
    SHR ESI, 1
    JMP log2_l1
log2_d1:
    ADD EAX, ECX
    LOAD_IMM EDI, 2
    MOV ESI, EDI
    LOAD_IMM ECX, 0
log2_l2:
    CMP ESI, EBP
    JZ log2_d2
    INC ECX
    SHR ESI, 1
    JMP log2_l2
log2_d2:
    ADD EAX, ECX
    LOAD_IMM EDI, 3
    MOV ESI, EDI
    LOAD_IMM ECX, 0
log2_l3:
    CMP ESI, EBP
    JZ log2_d3
    INC ECX
    SHR ESI, 1
    JMP log2_l3
log2_d3:
    ADD EAX, ECX
    LOAD_IMM EDI, 1023
    MOV ESI, EDI
    LOAD_IMM ECX, 0
log2_l4:
    CMP ESI, EBP
    JZ log2_d4
    INC ECX
    SHR ESI, 1
    JMP log2_l4
log2_d4:
    ADD EAX, ECX
    LOAD_IMM EDI, 1024
    MOV ESI, EDI
    LOAD_IMM ECX, 0
log2_l5:
    CMP ESI, EBP
    JZ log2_d5
    INC ECX
    SHR ESI, 1
    JMP log2_l5
log2_d5:
    ADD EAX, ECX
    LOAD_IMM EDI, 65535
    MOV ESI, EDI
    LOAD_IMM ECX, 0
log2_l6:
    CMP ESI, EBP
    JZ log2_d6
    INC ECX
    SHR ESI, 1
    JMP log2_l6
log2_d6:
    ADD EAX, ECX

    ; shift counts: 1->1, 2->2, 3->2, 1023->10, 1024->11, 65535->16, total 42
    .assert_reg EAX, 42
}

.test "bench_edge_digit_extract" {
    .description "Benchmark: decimal digit sums of three fixed values via DIV/MOD 10"
    .author "bobrossrtx"
    .category "Edge Numeric"
    .tag "benchmark"
    .tag "digits"
    .tag "div"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM ESI, 0
    LOAD_IMM EDI, 0
    LOAD_IMM EBX, 10
    LOAD_IMM EBP, 0
    LOAD_IMM EAX, 3141592653
de_l1:
    CMP EAX, EBP
    JZ de_d1
    MOV EDX, EAX
    MOD EDX, EBX
    ADD ESI, EDX
    DIV EAX, EBX
    INC EDI
    JMP de_l1
de_d1:
    LOAD_IMM EAX, 1414213562
de_l2:
    CMP EAX, EBP
    JZ de_d2
    MOV EDX, EAX
    MOD EDX, EBX
    ADD ESI, EDX
    DIV EAX, EBX
    INC EDI
    JMP de_l2
de_d2:
    LOAD_IMM EAX, 2718281828
de_l3:
    CMP EAX, EBP
    JZ de_d3
    MOV EDX, EAX
    MOD EDX, EBX
    ADD ESI, EDX
    DIV EAX, EBX
    INC EDI
    JMP de_l3
de_d3:
    ; digit sums 47 + 39 + 29 = 115 across 30 digits
    .assert_reg ESI, 115
    .assert_reg EDI, 30
    .assert_reg EAX, 0
}

.test "bench_edge_gcd_subtract" {
    .description "Benchmark: GCD of 12345 and 6789 by repeated subtraction with swap branch"
    .author "bobrossrtx"
    .category "Edge Numeric"
    .tag "benchmark"
    .tag "gcd"
    .tag "subtract"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 12345
    LOAD_IMM EBX, 6789
gcd_loop:
    CMP EAX, EBX
    JZ gcd_done
    JL gcd_swap
    SUB EAX, EBX
    JMP gcd_loop
gcd_swap:
    SUB EBX, EAX
    JMP gcd_loop
gcd_done:
    ; 51 subtraction steps converge: gcd(12345,6789) = 3
    .assert_reg EAX, 3
    .assert_reg EBX, 3
}

.test "bench_edge_prime_1021" {
    .description "Benchmark: primality check of 1021 by trial division to sqrt"
    .author "bobrossrtx"
    .category "Edge Numeric"
    .tag "benchmark"
    .tag "prime"
    .tag "division"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 1021
    LOAD_IMM ECX, 2
    LOAD_IMM EDI, 1
prime_loop:
    MOV EDX, ECX
    MUL EDX, EDX
    CMP EDX, EAX
    JGE prime_done
    MOV ESI, EAX
    MOD ESI, ECX
    LOAD_IMM EDX, 0
    CMP ESI, EDX
    JZ prime_not
    INC ECX
    JMP prime_loop
prime_not:
    LOAD_IMM EDI, 0
prime_done:
    ; 1021 is prime: EDI stays 1
    .assert_reg EDI, 1
    .assert_reg EAX, 1021
}

.test "bench_edge_binomial_10_4" {
    .description "Benchmark: binomial C(10,4) via incremental MUL/DIV product"
    .author "bobrossrtx"
    .category "Edge Numeric"
    .tag "benchmark"
    .tag "binomial"
    .tag "mul"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 1
    LOAD_IMM ESI, 1
    LOAD_IMM EBP, 6
    LOAD_IMM EDI, 5
binom_loop:
    MOV EDX, EBP
    ADD EDX, ESI
    MUL EAX, EDX
    DIV EAX, ESI
    INC ESI
    CMP ESI, EDI
    JL binom_loop

    ; C(10,4) = 210 via 7/1 * 8/2 * 9/3 * 10/4 (factor = 6 + i)
    .assert_reg EAX, 210
    .assert_reg ESI, 5
}

.test "bench_edge_fixed_point_mul" {
    .description "Benchmark: 8.8 fixed-point multiplies accumulated via MUL and SHR 8"
    .author "bobrossrtx"
    .category "Edge Numeric"
    .tag "benchmark"
    .tag "fixed-point"
    .tag "shift"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "instructions"
    .maxsteps 500000

    LOAD_IMM EAX, 0
    LOAD_IMM ECX, 100
    LOAD_IMM EDI, 768
    LOAD_IMM ESI, 384
    LOAD_IMM EBP, 256
    LOAD_IMM EBX, 128
    LOAD_IMM ESI, 1024
    LOAD_IMM EDI, 512
fp_loop:
    LOAD_IMM ESI, 768
    LOAD_IMM EDI, 384
    MOV EBX, EDI
    MUL EBX, ESI
    SHR EBX, 8
    ADD EAX, EBX
    LOAD_IMM ESI, 256
    LOAD_IMM EDI, 128
    MOV EBX, EDI
    MUL EBX, ESI
    SHR EBX, 8
    ADD EAX, EBX
    LOAD_IMM ESI, 1024
    LOAD_IMM EDI, 512
    MOV EBX, EDI
    MUL EBX, ESI
    SHR EBX, 8
    ADD EAX, EBX
    DEC ECX
    JNZ fp_loop

    ; (768*384)>>8 + (256*128)>>8 + (1024*512)>>8 = 1152+128+2048 = 3328
    ; accumulated 100 times = 332800
    .assert_reg EAX, 332800
    .assert_reg ECX, 0
}

.test "bench_edge_saturating_add" {
    .description "Benchmark: saturating add emulation with CMP + conditional select, 2 rounds"
    .author "bobrossrtx"
    .category "Edge Numeric"
    .tag "benchmark"
    .tag "saturate"
    .tag "cmp"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 0
    LOAD_IMM EBP, 1000
    LOAD_IMM ECX, 2
sat_rounds:
    LOAD_IMM ESI, 600
sat_r1:
    MOV EBX, ESI
    ADD EBX, ESI
    CMP EBX, EBP
    JLE sat_k1
    MOV EBX, EBP
sat_k1:
    ADD EAX, EBX
    LOAD_IMM ESI, 500
sat_r2:
    MOV EBX, ESI
    ADD EBX, ESI
    CMP EBX, EBP
    JLE sat_k2
    MOV EBX, EBP
sat_k2:
    ADD EAX, EBX
    LOAD_IMM ESI, 300
sat_r3:
    MOV EBX, ESI
    LOAD_IMM EDI, 400
    ADD EBX, EDI
    CMP EBX, EBP
    JLE sat_k3
    MOV EBX, EBP
sat_k3:
    ADD EAX, EBX
    LOAD_IMM ESI, 0
sat_r4:
    MOV EBX, ESI
    LOAD_IMM EDI, 0
    ADD EBX, EDI
    CMP EBX, EBP
    JLE sat_k4
    MOV EBX, EBP
sat_k4:
    ADD EAX, EBX
    DEC ECX
    JNZ sat_rounds

    ; saturating at 1000: (1000+1000+700+0) * 2 rounds = 5400
    .assert_reg EAX, 5400
    .assert_reg ECX, 0
}
