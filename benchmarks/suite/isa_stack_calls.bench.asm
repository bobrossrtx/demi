; Stack & Calls Benchmark Suite
; Measures the stack machine and call machinery: PUSH/POP pressure,
; CALL/RET-heavy small-subroutine loops, frame save/restore emulation,
; register and memory parameter passing, deep-but-bounded call chains,
; balanced push/pop with net-zero stack effect and iterative
; stack-disciplined accumulation.

.test "bench_stack_pressure" {
    .description "Benchmark: PUSH/POP pressure loop with net-zero stack effect"
    .author "bobrossrtx"
    .category "Stack & Calls"
    .tag "benchmark"
    .tag "stack"
    .tag "push"
    .tag "pop"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM ECX, 150
    LOAD_IMM EAX, 11
    LOAD_IMM EBX, 22
    LOAD_IMM EDX, 33
sp_loop:
    PUSH EAX
    PUSH EBX
    PUSH EDX
    POP EDX
    POP EBX
    POP EAX
    DEC ECX
    JNZ sp_loop

    .assert_reg EAX, 11
    .assert_reg EBX, 22
    .assert_reg EDX, 33
    .assert_reg ECX, 0
}

.test "bench_call_ret_heavy" {
    .description "Benchmark: many small CALL/RET subroutine invocations"
    .author "bobrossrtx"
    .category "Stack & Calls"
    .tag "benchmark"
    .tag "call"
    .tag "ret"
    .tag "subroutine"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM ESI, 250
    LOAD_IMM EAX, 0
    LOAD_IMM EDI, 7
call_loop:
    CALL add7
    DEC ESI
    JNZ call_loop

    .assert_reg EAX, 1750
    .assert_reg ESI, 0
    HALT

add7:
    ADD EAX, EDI
    RET
}

.test "bench_frame_save_restore" {
    .description "Benchmark: frame save/restore emulation (push 3, mutate, pop 3)"
    .author "bobrossrtx"
    .category "Stack & Calls"
    .tag "benchmark"
    .tag "stack"
    .tag "frame"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM ECX, 120
    LOAD_IMM EAX, 111
    LOAD_IMM EBX, 222
    LOAD_IMM EDX, 333
frame_loop:
    ; emulate prologue: save 3 registers
    PUSH EAX
    PUSH EBX
    PUSH EDX
    ; clobber them
    LOAD_IMM EAX, 1
    LOAD_IMM EBX, 2
    LOAD_IMM EDX, 3
    ; emulate epilogue: restore
    POP EDX
    POP EBX
    POP EAX
    DEC ECX
    JNZ frame_loop

    .assert_reg EAX, 111
    .assert_reg EBX, 222
    .assert_reg EDX, 333
    .assert_reg ECX, 0
}

.test "bench_reg_params" {
    .description "Benchmark: register parameter passing into a called function"
    .author "bobrossrtx"
    .category "Stack & Calls"
    .tag "benchmark"
    .tag "call"
    .tag "parameters"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    ; callee computes (EBX * EDX) + ESI into EAX; caller varies EBX
    LOAD_IMM ECX, 60
    LOAD_IMM ESI, 5
    LOAD_IMM EDX, 4
    LOAD_IMM EBP, 0
    LOAD_IMM EBX, 0
rp_loop:
    CALL scale_add
    ADD EBP, EAX
    INC EBX
    DEC ECX
    JNZ rp_loop

    ; sum_{b=0..59} (b*4 + 5) = 4*1770 + 300 = 7380
    .assert_reg EBP, 7380
    .assert_reg ECX, 0
    .assert_reg EBX, 60
    HALT

scale_add:
    MOV EAX, EBX
    MUL EAX, EDX
    ADD EAX, ESI
    RET
}

.test "bench_mem_params" {
    .description "Benchmark: memory-slot parameter passing into a called function"
    .author "bobrossrtx"
    .category "Stack & Calls"
    .tag "benchmark"
    .tag "call"
    .tag "memory"
    .tag "parameters"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    ; args in fixed slots 3000 (x) and 3004 (y); result in 3008
    LOAD_IMM ESI, 100
    LOAD_IMM EBP, 0
    LOAD_IMM EDX, 10
    LOAD_IMM ECX, 3
    LOAD_IMM EDI, 0
mp_loop:
    MOV EDI, EDX
    STORE EDI, 3000
    MOV EDI, ECX
    STORE EDI, 3004
    CALL sum2mem
    LOAD EAX, 3008
    ADD EBP, EAX
    DEC ESI
    JNZ mp_loop

    .assert_reg EBP, 1300
    .assert_reg ESI, 0
    HALT

sum2mem:
    LOAD EAX, 3000
    LOAD EBX, 3004
    ADD EAX, EBX
    STORE EAX, 3008
    RET
}

.test "bench_call_chain_deep" {
    .description "Benchmark: deep-but-bounded 3-level call chain per iteration"
    .author "bobrossrtx"
    .category "Stack & Calls"
    .tag "benchmark"
    .tag "call"
    .tag "depth"
    .tag "recursion"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM ECX, 40
    LOAD_IMM EAX, 0
chain_loop:
    CALL lvl1
    DEC ECX
    JNZ chain_loop

    ; each round adds 5 (one INC per level entry and per unwind step)
    .assert_reg EAX, 200
    .assert_reg ECX, 0
    HALT

lvl1:
    INC EAX
    CALL lvl2
    INC EAX
    RET
lvl2:
    INC EAX
    CALL lvl3
    INC EAX
    RET
lvl3:
    INC EAX
    RET
}

.test "bench_stack_balance" {
    .description "Benchmark: balanced push/pop with ESP baseline verification"
    .author "bobrossrtx"
    .category "Stack & Calls"
    .tag "benchmark"
    .tag "stack"
    .tag "balance"
    .tag "esp"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    ; baseline SP in EBP; loop pushes/pops pairs; verify SP restored at end
    MOV EBP, ESP
    LOAD_IMM ECX, 100
    LOAD_IMM EDI, 0
bal_loop:
    PUSH EAX
    PUSH EBX
    POP EBX
    POP EAX
    DEC ECX
    JNZ bal_loop

    MOV EAX, ESP
    CMP EAX, EBP
    JZ balanced
    LOAD_IMM EDI, 0
    JMP bal_done
balanced:
    LOAD_IMM EDI, 1
bal_done:
    .assert_reg EDI, 1
    .assert_reg ECX, 0
}

.test "bench_stack_fib_accum" {
    .description "Benchmark: iterative fib-like accumulation through stack pushes"
    .author "bobrossrtx"
    .category "Stack & Calls"
    .tag "benchmark"
    .tag "stack"
    .tag "fibonacci"
    .tag "iteration"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    ; push fib pairs, pop-and-sum: stack holds previous two values
    LOAD_IMM EAX, 0
    LOAD_IMM EBX, 1
    LOAD_IMM ECX, 24
    LOAD_IMM EBP, 0
sfib_loop:
    PUSH EBX
    MOV ESI, EBX
    ADD EBX, EAX
    MOV EAX, ESI
    POP ESI
    ADD EBP, ESI
    DEC ECX
    JNZ sfib_loop

    ; fib(1..24) pushed and summed: sum = fib(26) - 1 = 121392
    .assert_reg EBP, 121392
    .assert_reg ECX, 0
}

.test "bench_call_flags_preserve" {
    .description "Benchmark: PUSH_FLAG/POP_FLAG save/restore around CALLs"
    .author "bobrossrtx"
    .category "Stack & Calls"
    .tag "benchmark"
    .tag "flags"
    .tag "call"
    .tag "pushflag"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM ECX, 80
    LOAD_IMM EAX, 10
    LOAD_IMM EBX, 5
    LOAD_IMM EDI, 0
    LOAD_IMM ESI, 1
cmp_loop:
    CMP EAX, EBX
    PUSH_FLAG
    CALL touch_flags
    POP_FLAG
    JG was_greater
    DEC EDI
    JMP cmp_step
was_greater:
    INC EDI
cmp_step:
    DEC ECX
    JNZ cmp_loop

    ; JG based on pre-call flags: 80 increments, no decrements
    .assert_reg EDI, 80
    .assert_reg ECX, 0
    HALT

touch_flags:
    LOAD_IMM EAX, 1
    LOAD_IMM EBX, 2
    CMP EAX, EBX
    ; restore caller's EAX/EBX so the loop comparison stays valid
    LOAD_IMM EAX, 10
    LOAD_IMM EBX, 5
    RET
}

.test "bench_stack_arg_bridge" {
    .description "Benchmark: stack-bridge accumulation (push partials, pop totals)"
    .author "bobrossrtx"
    .category "Stack & Calls"
    .tag "benchmark"
    .tag "stack"
    .tag "accumulation"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "instructions"
    .maxsteps 500000

    ; push running partials of 1..60, then pop and add all into EBP
    LOAD_IMM ECX, 60
    LOAD_IMM EAX, 0
    LOAD_IMM EBP, 0
push_part:
    ADD EAX, ECX
    PUSH EAX
    DEC ECX
    JNZ push_part

    ; 60 partials on stack; pop and accumulate
    LOAD_IMM ECX, 60
pop_part:
    POP EAX
    ADD EBP, EAX
    DEC ECX
    JNZ pop_part

    ; 60 partials pushed (60, 119, 177, ...); their total is 73810
    .assert_reg EBP, 73810
    .assert_reg ECX, 0
    HALT
}
