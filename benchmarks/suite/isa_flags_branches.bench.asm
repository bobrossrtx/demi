; Flags & Branches Benchmark Suite
; Measures the flags/branch machinery: mostly-not-taken and
; branch-taken-dense loops, long CMP -> conditional chains, flag
; side-effect consumption, branchless select with arithmetic masks,
; nested conditional ladders, borrow/carry-sensitive comparisons,
; zero-flag exit scans, sign detection via compare-to-zero and a
; condition-code-heavy state machine.

.test "bench_branch_mostly_nt" {
    .description "Benchmark: mostly-not-taken conditional branch pattern"
    .author "bobrossrtx"
    .category "Flags & Branches"
    .tag "benchmark"
    .tag "branch"
    .tag "mispredict"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    ; branch taken only when counter hits a multiple of 64
    LOAD_IMM ECX, 512
    LOAD_IMM EBX, 0
    LOAD_IMM EDX, 63
    LOAD_IMM ESI, 1
    LOAD_IMM EBP, 0
    LOAD_IMM EDI, 1
mnt_loop:
    ADD EBX, ESI
    MOV EAX, EBX
    AND EAX, EDX
    CMP EAX, EDI
    JZ rare_taken
    DEC EBP
    JMP mnt_next
rare_taken:
    INC EBP
mnt_next:
    DEC ECX
    JNZ mnt_loop

    ; 512 iterations: 8 taken (+8), 504 not taken (-504) -> EBP = -496
    .assert_reg EBP, -496
    .assert_reg ECX, 0
}

.test "bench_branch_dense" {
    .description "Benchmark: branch-taken-dense loop (JNZ backedge always taken)"
    .author "bobrossrtx"
    .category "Flags & Branches"
    .tag "benchmark"
    .tag "branch"
    .tag "taken"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM ECX, 1000
    LOAD_IMM EAX, 0
    LOAD_IMM EBX, 2
dense_loop:
    ADD EAX, EBX
    DEC ECX
    JNZ dense_loop
    ; second always-taken forward-back structure
    LOAD_IMM ECX, 500
dense2_loop:
    ADD EAX, EBX
    DEC ECX
    JNZ dense2_loop

    ; (1000 + 500) * 2 = 3000
    .assert_reg EAX, 3000
    .assert_reg ECX, 0
}

.test "bench_cmp_chain_long" {
    .description "Benchmark: long CMP -> conditional-jump chain per iteration"
    .author "bobrossrtx"
    .category "Flags & Branches"
    .tag "benchmark"
    .tag "cmp"
    .tag "chain"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    ; five consecutive compares per round, each followed by a conditional jump
    ; and a complementary jump: all five conditions are "less than"
    LOAD_IMM ECX, 150
    LOAD_IMM EBX, 100
    LOAD_IMM EDX, 150
    LOAD_IMM ESI, 200
    LOAD_IMM EDI, 250
    LOAD_IMM EBP, 0
chain_loop:
    CMP EBX, EDX
    JL c1_less
    JMP c2
c1_less:
    INC EBP
c2:
    CMP EBX, ESI
    JL c2_less
    JMP c3
c2_less:
    INC EBP
c3:
    CMP EBX, EDI
    JL c3_less
    JMP c4
c3_less:
    INC EBP
c4:
    CMP EDX, ESI
    JL c4_less
    JMP c5
c4_less:
    INC EBP
c5:
    CMP ESI, EDI
    JL c5_less
    JMP c_next
c5_less:
    INC EBP
c_next:
    DEC ECX
    JNZ chain_loop

    ; all five compares are less-than: 5 hits per round, 150 rounds
    .assert_reg EBP, 750
    .assert_reg ECX, 0
}

.test "bench_flags_consume" {
    .description "Benchmark: arithmetic flag side effects consumed by immediate JZ"
    .author "bobrossrtx"
    .category "Flags & Branches"
    .tag "benchmark"
    .tag "flags"
    .tag "zf"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    ; ADD results consumed by JZ right away (parity via AND 1, no intervening CMP)
    LOAD_IMM ECX, 200
    LOAD_IMM EAX, 0
    LOAD_IMM EBX, 1
    LOAD_IMM EDX, 1
    LOAD_IMM ESI, 0
    LOAD_IMM EDI, 0
flags_loop:
    ADD EAX, EBX
    MOV EBP, EAX
    AND EBP, EDX
    JZ was_even
    INC EDI
    JMP flags_next
was_even:
    INC ESI
flags_next:
    CMP EAX, ECX
    JL flags_loop

    ; EAX runs 1..200; odd values increment EDI (100), even increment ESI (100)
    .assert_reg EDI, 100
    .assert_reg ESI, 100
    .assert_reg EAX, 200
}

.test "bench_branchless_select" {
    .description "Benchmark: branchless select via arithmetic mask (0 - cond)"
    .author "bobrossrtx"
    .category "Flags & Branches"
    .tag "benchmark"
    .tag "branchless"
    .tag "mask"
    .tag "and"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    ; selected = a + ((0 - cond) & (b - a)) with a=100, b=200
    LOAD_IMM EAX, 100
    LOAD_IMM ECX, 200
    LOAD_IMM EBX, 0
    LOAD_IMM EDX, 1
    MOV ESI, ECX
    SUB ESI, EAX           ; diff = 100
    LOAD_IMM EBP, 0
    LOAD_IMM R8, 200
sel_loop:
    XOR EBX, EDX           ; toggle cond between 1 and 0
    XOR R9, R9
    SUB R9, EBX            ; mask = 0 - cond (all-ones when cond=1)
    AND R9, ESI            ; mask & diff
    MOV R10, EAX
    ADD R10, R9            ; selected = 100 or 200
    ADD EBP, R10
    DEC R8
    JNZ sel_loop

    ; 200 rounds alternating: 100*100 + 200*100 = 30000
    .assert_reg EBP, 30000
    .assert_reg EBX, 0
    .assert_reg R8, 0
}

.test "bench_cond_ladder_nested" {
    .description "Benchmark: nested conditional ladder (3 levels, mixed outcomes)"
    .author "bobrossrtx"
    .category "Flags & Branches"
    .tag "benchmark"
    .tag "branch"
    .tag "ladder"
    .tag "nested"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    ; inner counter walks 0..7; ladder classifies by ranges
    LOAD_IMM ECX, 30
    LOAD_IMM EBP, 0
    LOAD_IMM R8, 0
    LOAD_IMM R9, 8
    LOAD_IMM R10, 4
    LOAD_IMM R11, 2
ladder_loop:
    LOAD_IMM R12, 0
inner_walk:
    CMP R12, R11
    JL tier_low
    CMP R12, R10
    JL tier_mid
    INC EBP
    JMP tier_next
tier_mid:
    INC R13
    JMP tier_next
tier_low:
    INC R14
tier_next:
    INC R12
    CMP R12, R9
    JL inner_walk
    DEC ECX
    JNZ ladder_loop

    ; per outer round: 2 lows, 2 mids, 4 highs; 30 rounds
    .assert_reg EBP, 120
    .assert_reg R13, 60
    .assert_reg R14, 60
    .assert_reg ECX, 0
}

.test "bench_borrow_compare" {
    .description "Benchmark: borrow/carry-sensitive unsigned comparisons"
    .author "bobrossrtx"
    .category "Flags & Branches"
    .tag "benchmark"
    .tag "carry"
    .tag "borrow"
    .tag "jc"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    ; count values below 50 in a descending walk from 149
    LOAD_IMM ECX, 150
    LOAD_IMM EAX, 149
    LOAD_IMM EBX, 1
    LOAD_IMM EDX, 50
    LOAD_IMM EBP, 0
    LOAD_IMM ESI, 0
borrow_loop:
    CMP EAX, EDX
    JC below_50
    JMP borrow_next
below_50:
    INC EBP
borrow_next:
    SUB EAX, EBX
    DEC ECX
    JNZ borrow_loop

    ; values 149..0: those below 50 are 0..49 -> 50 hits; final SUB lands on -1
    .assert_reg EBP, 50
    .assert_reg EAX, 4294967295
    .assert_reg ECX, 0
}

.test "bench_zf_exit_scan" {
    .description "Benchmark: zero-flag exit scan over memory cells"
    .author "bobrossrtx"
    .category "Flags & Branches"
    .tag "benchmark"
    .tag "zf"
    .tag "scan"
    .tag "memory"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "instructions"
    .maxsteps 500000

    ; 40 non-zero cells at 3200..3239, terminator at 3240
    LOAD_IMM EAX, 7
    STORE EAX, 3200
    STORE EAX, 3201
    STORE EAX, 3202
    STORE EAX, 3203
    STORE EAX, 3204
    STORE EAX, 3205
    STORE EAX, 3206
    STORE EAX, 3207
    STORE EAX, 3208
    STORE EAX, 3209
    STORE EAX, 3210
    STORE EAX, 3211
    STORE EAX, 3212
    STORE EAX, 3213
    STORE EAX, 3214
    STORE EAX, 3215
    STORE EAX, 3216
    STORE EAX, 3217
    STORE EAX, 3218
    STORE EAX, 3219
    STORE EAX, 3220
    STORE EAX, 3221
    STORE EAX, 3222
    STORE EAX, 3223
    STORE EAX, 3224
    STORE EAX, 3225
    STORE EAX, 3226
    STORE EAX, 3227
    STORE EAX, 3228
    STORE EAX, 3229
    STORE EAX, 3230
    STORE EAX, 3231
    STORE EAX, 3232
    STORE EAX, 3233
    STORE EAX, 3234
    STORE EAX, 3235
    STORE EAX, 3236
    STORE EAX, 3237
    STORE EAX, 3238
    STORE EAX, 3239
    LOAD_IMM EAX, 0
    STORE EAX, 3240

    LOAD_IMM ESI, 3200
    LOAD_IMM EBX, 0
zs_loop:
    LOAD EAX, [ESI]
    INC ESI
    CMP EAX, 0
    JZ zs_done
    INC EBX
    JMP zs_loop
zs_done:
    .assert_reg EBX, 40
    .assert_reg ESI, 3241
}

.test "bench_sign_detect" {
    .description "Benchmark: sign detection via compare-to-zero and JS"
    .author "bobrossrtx"
    .category "Flags & Branches"
    .tag "benchmark"
    .tag "sign"
    .tag "js"
    .tag "cmp"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    ; walk a signed value from +150 down to -150 in steps of 1, count negatives
    ; (SUB does not set SF on this engine; CMP to zero does, so compare after SUB)
    LOAD_IMM EAX, 150
    LOAD_IMM ECX, 300
    LOAD_IMM EBX, 1
    LOAD_IMM EBP, 0
    LOAD_IMM ESI, 0
sign_loop:
    SUB EAX, EBX
    CMP EAX, ESI
    JS is_neg
    JMP sign_next
is_neg:
    INC EBP
sign_next:
    DEC ECX
    JNZ sign_loop

    ; 150 negatives (-1 .. -150)
    .assert_reg EBP, 150
    .assert_reg EAX, 4294967146
    .assert_reg ECX, 0
}

.test "bench_cc_state_machine" {
    .description "Benchmark: condition-code-heavy 3-state machine"
    .author "bobrossrtx"
    .category "Flags & Branches"
    .tag "benchmark"
    .tag "state"
    .tag "cmp"
    .tag "jz"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 0
    LOAD_IMM ECX, 300
    LOAD_IMM ESI, 1
    LOAD_IMM EDX, 2
    LOAD_IMM EDI, 0
    LOAD_IMM EBP, 0
sm_loop:
    CMP EAX, EDX
    JZ sm_state2
    CMP EAX, ESI
    JZ sm_state1
    MOV EAX, ESI
    INC EBP
    JMP sm_next
sm_state2:
    MOV EAX, EDI
    INC EBP
    JMP sm_next
sm_state1:
    MOV EAX, EDX
    INC EBP
sm_next:
    DEC ECX
    JNZ sm_loop

    ; cycle 0 -> 1 -> 2 -> 0...; 300 mod 3 == 0, ends at state 0; every round is a
    ; state transition so EBP counts 300
    .assert_reg EAX, 0
    .assert_reg EBP, 300
    .assert_reg ECX, 0
}
