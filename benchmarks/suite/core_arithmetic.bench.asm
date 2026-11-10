; Core Arithmetic Benchmark Suite
; Measures raw ALU throughput: add, sub, mul, div, mod, inc/dec and
; chained arithmetic in tight register-only loops.

.test "bench_add_loop" {
    .description "Benchmark: repeated 32-bit ADD on registers (instruction throughput)"
    .author "bobrossrtx"
    .category "Arithmetic"
    .tag "benchmark"
    .tag "add"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "instructions"
    .maxsteps 500000

    LOAD_IMM EAX, 0
    LOAD_IMM EBX, 3
    LOAD_IMM ECX, 1000
add_loop:
    ADD EAX, EBX
    DEC ECX
    JNZ add_loop

    .assert_reg EAX, 3000
    .assert_reg ECX, 0
}

.test "bench_sub_loop" {
    .description "Benchmark: repeated 32-bit SUB on registers (instruction throughput)"
    .author "bobrossrtx"
    .category "Arithmetic"
    .tag "benchmark"
    .tag "sub"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 10000
    LOAD_IMM EBX, 1
    LOAD_IMM ECX, 500
sub_loop:
    SUB EAX, EBX
    DEC ECX
    JNZ sub_loop

    .assert_reg EAX, 9500
    .assert_reg ECX, 0
}

.test "bench_mul_loop" {
    .description "Benchmark: repeated 32-bit MUL on registers (instruction throughput)"
    .author "bobrossrtx"
    .category "Arithmetic"
    .tag "benchmark"
    .tag "mul"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "instructions"
    .maxsteps 500000

    LOAD_IMM EAX, 1
    LOAD_IMM EBX, 2
    LOAD_IMM ECX, 16
mul_loop:
    MUL EAX, EBX
    DEC ECX
    JNZ mul_loop

    .assert_reg EAX, 65536
    .assert_reg ECX, 0
}

.test "bench_div_loop" {
    .description "Benchmark: repeated 32-bit DIV on registers (division latency)"
    .author "bobrossrtx"
    .category "Arithmetic"
    .tag "benchmark"
    .tag "div"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 1000
    LOAD_IMM EBX, 2
    LOAD_IMM ECX, 50
div_loop:
    DIV EAX, EBX
    DEC ECX
    JNZ div_loop

    .assert_reg EAX, 0
    .assert_reg ECX, 0
}

.test "bench_mod_loop" {
    .description "Benchmark: repeated 32-bit MOD on registers (modulo latency)"
    .author "bobrossrtx"
    .category "Arithmetic"
    .tag "benchmark"
    .tag "mod"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 7
    LOAD_IMM EBX, 97
    LOAD_IMM ECX, 100
mod_loop:
    MOD EAX, EBX
    ADD EAX, EBX
    DEC ECX
    JNZ mod_loop

    ; invariant: EAX cycles in 7..103 and lands on a deterministic value
    .assert_reg ECX, 0
    .assert_reg EBX, 97
    .assert_reg EAX, 104
}

.test "bench_mixed_arith" {
    .description "Benchmark: mixed MUL/ADD/SUB pipeline on registers"
    .author "bobrossrtx"
    .category "Arithmetic"
    .tag "benchmark"
    .tag "mixed"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 7
    LOAD_IMM EBX, 3
    LOAD_IMM ECX, 100
mix_loop:
    MUL EAX, EBX
    ADD EAX, EBX
    SUB EAX, EBX
    DEC ECX
    JNZ mix_loop

    ; 7 * 3 + 3 - 3 = 21 per iteration, grows multiplicatively each pass
    .assert_reg EAX, 183
    .assert_reg ECX, 0
}

.test "bench_inc_dec" {
    .description "Benchmark: paired INC/DEC pressure on a register"
    .author "bobrossrtx"
    .category "Arithmetic"
    .tag "benchmark"
    .tag "inc"
    .tag "dec"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 0
    LOAD_IMM EBX, 1
    LOAD_IMM ECX, 500
id_loop:
    INC EAX
    INC EAX
    SUB EAX, EBX
    DEC ECX
    JNZ id_loop

    .assert_reg EAX, 500
    .assert_reg ECX, 0
}

.test "bench_wide_add" {
    .description "Benchmark: wide (large 32-bit) immediate ADD values"
    .author "bobrossrtx"
    .category "Arithmetic"
    .tag "benchmark"
    .tag "wide"
    .tag "overflow"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 2000000000
    LOAD_IMM EBX, 2000000000
    LOAD_IMM ECX, 50
wide_loop:
    ADD EAX, EBX
    DEC ECX
    JNZ wide_loop

    ; wraps through 32-bit modulo, deterministic: (2e9 * 51) mod 2^32
    .assert_reg ECX, 0
    .assert_reg EAX, 3215752192
}

.test "bench_negate_chain" {
    .description "Benchmark: subtract-from-zero negation chain"
    .author "bobrossrtx"
    .category "Arithmetic"
    .tag "benchmark"
    .tag "neg"
    .tag "sub"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 0
    LOAD_IMM EBX, 200
    LOAD_IMM ECX, 100
neg_loop:
    SUB EAX, EBX
    DEC ECX
    JNZ neg_loop

    ; 100 * -200 wraps in 32-bit two's complement representation
    .assert_reg EAX, 4294947296
    .assert_reg ECX, 0
}

.test "bench_chained_arith" {
    .description "Benchmark: long dependency chain of ADD/SUB/MUL ops"
    .author "bobrossrtx"
    .category "Arithmetic"
    .tag "benchmark"
    .tag "chain"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 1
    LOAD_IMM EBX, 2
    LOAD_IMM ECX, 200
chain_loop:
    ADD EAX, EBX
    ADD EAX, EBX
    ADD EAX, EBX
    SUB EAX, EBX
    SUB EAX, EBX
    ADD EAX, EAX
    DEC ECX
    JNZ chain_loop

    ; net per iteration: +2 then *2 -> doubling chain, deterministic final value
    .assert_reg ECX, 0
    .assert_reg EAX, 252
}
