; Computation Benchmark Suite
; Measures classic compute kernels: fibonacci, summation, GCD, prime
; trial division, digit sums, Collatz, factorials, power doubling,
; FPU accumulation and XOR checksums.

.test "bench_fib20" {
    .description "Benchmark: iterative Fibonacci up to fib(20) = 6765"
    .author "bobrossrtx"
    .category "Computation"
    .tag "benchmark"
    .tag "fibonacci"
    .tag "iteration"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 0
    LOAD_IMM EBX, 1
    LOAD_IMM ECX, 20
    LOAD_IMM EDX, 1
fib_loop:
    CMP EDX, ECX
    JGE fib_done
    MOV ESI, EBX
    ADD EBX, EAX
    MOV EAX, ESI
    INC EDX
    JMP fib_loop
fib_done:
    .assert_reg EBX, 6765
    .assert_reg EAX, 4181
}

.test "bench_sum_500" {
    .description "Benchmark: summation of 1..500 = 125250"
    .author "bobrossrtx"
    .category "Computation"
    .tag "benchmark"
    .tag "sum"
    .tag "loop"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 0
    LOAD_IMM ECX, 1
sum_loop:
    ADD EAX, ECX
    INC ECX
    LOAD_IMM EDI, 500
    CMP ECX, EDI
    JLE sum_loop

    .assert_reg EAX, 125250
    .assert_reg ECX, 501
}

.test "bench_gcd" {
    .description "Benchmark: Euclidean GCD of 1071 and 462 = 21"
    .author "bobrossrtx"
    .category "Computation"
    .tag "benchmark"
    .tag "gcd"
    .tag "euclid"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 1071
    LOAD_IMM EBX, 462
gcd_loop:
    LOAD_IMM EDI, 0
    CMP EBX, EDI
    JZ gcd_done
    MOV EDX, EAX
    DIV EDX, EBX
    MOV ESI, EBX
    MOV EAX, ESI
    MOV EBX, EDX
    JMP gcd_loop
gcd_done:
    .assert_reg EAX, 21
    .assert_reg EBX, 0
}

.test "bench_prime_997" {
    .description "Benchmark: primality of 997 by trial division"
    .author "bobrossrtx"
    .category "Computation"
    .tag "benchmark"
    .tag "prime"
    .tag "division"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 997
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
    .assert_reg EDI, 1
}

.test "bench_digit_sum" {
    .description "Benchmark: decimal digit sum of 987654321 = 45"
    .author "bobrossrtx"
    .category "Computation"
    .tag "benchmark"
    .tag "digits"
    .tag "mod"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 987654321
    LOAD_IMM EBX, 10
    LOAD_IMM ECX, 0
ds_loop:
    LOAD_IMM EDI, 0
    CMP EAX, EDI
    JZ ds_done
    MOV EDX, EAX
    MOD EDX, EBX
    ADD ECX, EDX
    DIV EAX, EBX
    JMP ds_loop
ds_done:
    .assert_reg ECX, 45
    .assert_reg EAX, 0
}

.test "bench_collatz27" {
    .description "Benchmark: Collatz trajectory of 27, 111 steps to reach 1"
    .author "bobrossrtx"
    .category "Computation"
    .tag "benchmark"
    .tag "collatz"
    .tag "division"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 27
    LOAD_IMM ECX, 0
    LOAD_IMM EBX, 2
collatz_loop:
    LOAD_IMM EDX, 1
    CMP EAX, EDX
    JLE collatz_done
    MOV ESI, EAX
    MOD ESI, EBX
    LOAD_IMM EDI, 0
    CMP ESI, EDI
    JZ collatz_even
    LOAD_IMM ESI, 3
    MUL EAX, ESI
    INC EAX
    JMP collatz_step
collatz_even:
    DIV EAX, EBX
collatz_step:
    INC ECX
    LOAD_IMM ESI, 200
    CMP ECX, ESI
    JL collatz_loop
collatz_done:
    .assert_reg ECX, 111
    .assert_reg EAX, 1
}

.test "bench_factorial10" {
    .description "Benchmark: 10! = 3628800 via iterative multiplication"
    .author "bobrossrtx"
    .category "Computation"
    .tag "benchmark"
    .tag "factorial"
    .tag "mul"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 1
    LOAD_IMM ECX, 1
fact_loop:
    MUL EAX, ECX
    INC ECX
    LOAD_IMM EDI, 10
    CMP ECX, EDI
    JLE fact_loop

    .assert_reg EAX, 3628800
    .assert_reg ECX, 11
}

.test "bench_pow2_doubling" {
    .description "Benchmark: 2^16 = 65536 by repeated doubling"
    .author "bobrossrtx"
    .category "Computation"
    .tag "benchmark"
    .tag "power"
    .tag "shift"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 1
    LOAD_IMM ECX, 1
pow_loop:
    SHL EAX, 1
    INC ECX
    LOAD_IMM EDI, 16
    CMP ECX, EDI
    JLE pow_loop

    .assert_reg EAX, 65536
    .assert_reg ECX, 17
}

.test "bench_fpu_loop" {
    .description "Benchmark: FPU accumulation loop (100 floating-point adds)"
    .author "bobrossrtx"
    .category "Computation"
    .tag "benchmark"
    .tag "fpu"
    .tag "floating"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    FINIT
    FLD 0
    LOAD_IMM ECX, 100
fpu_loop:
    FADD 1
    DEC ECX
    JNZ fpu_loop
    FST 400

    ; 100.0 as 64-bit double in memory: bytes [404..407] low dword,
    ; exponent word at 406..407 = 0x4059
    .assert_reg ECX, 0
    .assert_mem 405, 0
    .assert_mem 406, 89
    .assert_mem 407, 64
}

.test "bench_xor_checksum" {
    .description "Benchmark: XOR checksum over 21 stored memory bytes"
    .author "bobrossrtx"
    .category "Computation"
    .tag "benchmark"
    .tag "checksum"
    .tag "xor"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 1
    STORE EAX, 100
    LOAD_IMM EAX, 2
    STORE EAX, 101
    LOAD_IMM EAX, 3
    STORE EAX, 102
    LOAD_IMM EAX, 4
    STORE EAX, 103
    LOAD_IMM EAX, 5
    STORE EAX, 104
    LOAD_IMM EAX, 6
    STORE EAX, 105
    LOAD_IMM EAX, 7
    STORE EAX, 106
    LOAD_IMM EAX, 8
    STORE EAX, 107
    LOAD_IMM EAX, 9
    STORE EAX, 108
    LOAD_IMM EAX, 10
    STORE EAX, 109
    LOAD_IMM EAX, 11
    STORE EAX, 110
    LOAD_IMM EAX, 12
    STORE EAX, 111
    LOAD_IMM EAX, 13
    STORE EAX, 112
    LOAD_IMM EAX, 14
    STORE EAX, 113
    LOAD_IMM EAX, 15
    STORE EAX, 114
    LOAD_IMM EAX, 16
    STORE EAX, 115
    LOAD_IMM EAX, 17
    STORE EAX, 116
    LOAD_IMM EAX, 18
    STORE EAX, 117
    LOAD_IMM EAX, 19
    STORE EAX, 118
    LOAD_IMM EAX, 20
    STORE EAX, 119
    LOAD_IMM EAX, 21
    STORE EAX, 120
    LOAD_IMM ECX, 0
    LOAD_IMM ESI, 100
xor_loop:
    LOAD EDX, [ESI]
    XOR ECX, EDX
    INC ESI
    LOAD_IMM EDI, 121
    CMP ESI, EDI
    JL xor_loop

    .assert_reg ECX, 1
    .assert_reg ESI, 121
}
