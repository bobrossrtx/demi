; Control Flow Benchmark Suite
; Measures loop and branch machinery: counted loops, nesting, branch
; mixing, array walking, early exits, state machines and unrolling.

.test "bench_counted_loop" {
    .description "Benchmark: basic counted loop with DEC/JNZ backedge"
    .author "bobrossrtx"
    .category "Control Flow"
    .tag "benchmark"
    .tag "loop"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 0
    LOAD_IMM EBX, 2
    LOAD_IMM ECX, 1000
count_loop:
    ADD EAX, EBX
    DEC ECX
    JNZ count_loop

    .assert_reg EAX, 2000
    .assert_reg ECX, 0
}

.test "bench_nested_loop" {
    .description "Benchmark: nested loops (20 x 10 inner iterations)"
    .author "bobrossrtx"
    .category "Control Flow"
    .tag "benchmark"
    .tag "loop"
    .tag "nested"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 0
    LOAD_IMM ESI, 0
    LOAD_IMM EDX, 1
outer_loop:
    LOAD_IMM ECX, 10
inner_loop:
    ADD EAX, EDX
    DEC ECX
    JNZ inner_loop
    INC ESI
    LOAD_IMM EDI, 20
    CMP ESI, EDI
    JL outer_loop

    .assert_reg EAX, 200
    .assert_reg ESI, 20
}

.test "bench_branch_mix" {
    .description "Benchmark: alternating JZ/JNZ taken-not-taken pattern"
    .author "bobrossrtx"
    .category "Control Flow"
    .tag "benchmark"
    .tag "branch"
    .tag "jz"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 0
    LOAD_IMM EBX, 2
    LOAD_IMM ECX, 200
    LOAD_IMM EDI, 0
mix_loop:
    MOV EDX, ECX
    AND EDX, EBX
    CMP EDX, EDI
    JZ mix_was_zero
    ADD EAX, EBX
    JMP mix_step
mix_was_zero:
    ADD EAX, EBX
    ADD EAX, EBX
mix_step:
    DEC ECX
    JNZ mix_loop

    .assert_reg EAX, 600
    .assert_reg ECX, 0
}

.test "bench_array_walk" {
    .description "Benchmark: sequential LOAD walk over 50 fixed memory cells"
    .author "bobrossrtx"
    .category "Control Flow"
    .tag "benchmark"
    .tag "array"
    .tag "load"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 5
    STORE EAX, 300
    LOAD_IMM EAX, 10
    STORE EAX, 301
    LOAD_IMM EAX, 15
    STORE EAX, 302
    LOAD_IMM EAX, 20
    STORE EAX, 303
    LOAD_IMM EAX, 25
    STORE EAX, 304
    LOAD_IMM EAX, 30
    STORE EAX, 305
    LOAD_IMM EAX, 35
    STORE EAX, 306
    LOAD_IMM EAX, 40
    STORE EAX, 307
    LOAD_IMM EAX, 45
    STORE EAX, 308
    LOAD_IMM EAX, 50
    STORE EAX, 309
    LOAD_IMM EAX, 0
    LOAD_IMM ESI, 300
    LOAD EBX, [ESI]
    INC ESI
    LOAD EAX, [ESI]
    ADD EBX, EAX
    INC ESI
    LOAD EAX, [ESI]
    ADD EBX, EAX
    INC ESI
    LOAD EAX, [ESI]
    ADD EBX, EAX
    INC ESI
    LOAD EAX, [ESI]
    ADD EBX, EAX
    INC ESI
    LOAD EAX, [ESI]
    ADD EBX, EAX
    INC ESI
    LOAD EAX, [ESI]
    ADD EBX, EAX
    INC ESI
    LOAD EAX, [ESI]
    ADD EBX, EAX
    INC ESI
    LOAD EAX, [ESI]
    ADD EBX, EAX
    INC ESI
    LOAD EAX, [ESI]
    ADD EBX, EAX

    .assert_reg EBX, 275
    .assert_reg ESI, 309
}

.test "bench_early_exit" {
    .description "Benchmark: loop that exits early once a threshold is reached"
    .author "bobrossrtx"
    .category "Control Flow"
    .tag "benchmark"
    .tag "loop"
    .tag "early-exit"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 0
    LOAD_IMM EBX, 1
    LOAD_IMM ECX, 1000
early_loop:
    ADD EAX, EBX
    LOAD_IMM EDI, 500
    CMP EAX, EDI
    JGE early_done
    DEC ECX
    JNZ early_loop
early_done:
    .assert_reg EAX, 500
    .assert_reg ECX, 501
}

.test "bench_fizzbuzz_mix" {
    .description "Benchmark: FizzBuzz-style MOD test over 100 numbers"
    .author "bobrossrtx"
    .category "Control Flow"
    .tag "benchmark"
    .tag "fizzbuzz"
    .tag "mod"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM ESI, 1
    LOAD_IMM ECX, 100
    LOAD_IMM EAX, 0
    LOAD_IMM EBX, 3
    LOAD_IMM EDI, 5
    LOAD_IMM EBP, 0
fb_loop:
    MOV EDX, ESI
    MOD EDX, EBX
    CMP EDX, EBP
    JZ fb_hit
    MOV EDX, ESI
    MOD EDX, EDI
    CMP EDX, EBP
    JZ fb_hit
    JMP fb_next
fb_hit:
    INC EAX
fb_next:
    INC ESI
    DEC ECX
    JNZ fb_loop

    ; numbers 1..100 divisible by 3 or 5 = 47
    .assert_reg EAX, 47
    .assert_reg ESI, 101
}

.test "bench_countdown" {
    .description "Benchmark: descending countdown loop with CMP/JG guard"
    .author "bobrossrtx"
    .category "Control Flow"
    .tag "benchmark"
    .tag "loop"
    .tag "countdown"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 1000
    LOAD_IMM EBX, 0
down_loop:
    DEC EAX
    CMP EAX, EBX
    JG down_loop

    .assert_reg EAX, 0
}

.test "bench_while_loop" {
    .description "Benchmark: while-style loop with CMP/JL guard at the top"
    .author "bobrossrtx"
    .category "Control Flow"
    .tag "benchmark"
    .tag "loop"
    .tag "while"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 0
    LOAD_IMM ECX, 0
while_loop:
    ADD EAX, ECX
    INC ECX
    LOAD_IMM EDI, 100
    CMP ECX, EDI
    JL while_loop

    .assert_reg EAX, 4950
    .assert_reg ECX, 100
}

.test "bench_state_machine" {
    .description "Benchmark: 3-state finite state machine with CMP chains"
    .author "bobrossrtx"
    .category "Control Flow"
    .tag "benchmark"
    .tag "state"
    .tag "cmp"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 0
    LOAD_IMM ECX, 300
    LOAD_IMM ESI, 1
    LOAD_IMM EDI, 0
sm_loop:
    LOAD_IMM EDX, 2
    CMP EAX, EDX
    JZ sm_state2
    CMP EAX, ESI
    JZ sm_state1
    MOV EAX, ESI
    JMP sm_next
sm_state2:
    MOV EAX, EDI
    JMP sm_next
sm_state1:
    MOV EAX, EDX
sm_next:
    DEC ECX
    JNZ sm_loop

    ; 2-state cycle 0 -> 1 -> 2 -> 0...; 300 mod 3 == 0, ends at 0
    .assert_reg EAX, 0
    .assert_reg ECX, 0
}

.test "bench_loop_unroll" {
    .description "Benchmark: manually unrolled 4x loop body"
    .author "bobrossrtx"
    .category "Control Flow"
    .tag "benchmark"
    .tag "loop"
    .tag "unroll"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 0
    LOAD_IMM EBX, 1
    LOAD_IMM ECX, 250
unroll_loop:
    ADD EAX, EBX
    ADD EAX, EBX
    ADD EAX, EBX
    ADD EAX, EBX
    DEC ECX
    JNZ unroll_loop

    .assert_reg EAX, 1000
    .assert_reg ECX, 0
}
