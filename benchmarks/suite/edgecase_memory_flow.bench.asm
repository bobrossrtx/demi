; Edge Case Memory / Control Flow Benchmark Suite
; Memory subsystem edges: strided store/load, reverse walks, overlapping
; copy patterns, zero-fill verify, moderate boundary addresses, nested
; loops with early exit, read-modify-write slots, alternating banks,
; branch-not-taken heavy mixes and stack-free recursion emulation.
;
; NOTE: the test/benchmark executor defaults to a 512-byte memory image,
; so this file declares a larger image up front. A .memory directive
; anywhere in the file applies file-wide.

.memory 131072

.test "bench_edge_strided_multi" {
    .description "Benchmark: strided store/load sweeps with stride 2 and stride 3"
    .author "bobrossrtx"
    .category "Edge Memory"
    .tag "benchmark"
    .tag "strided"
    .tag "memory"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM ESI, 4096
    LOAD_IMM EDI, 2
    LOAD_IMM ECX, 15
    LOAD_IMM EAX, 1
stride2_fill:
    STORE EAX, [ESI]
    INC EAX
    ADD ESI, EDI
    DEC ECX
    JNZ stride2_fill
    LOAD_IMM ESI, 4197
    LOAD_IMM EDI, 3
    LOAD_IMM ECX, 25
    LOAD_IMM EAX, 5
stride3_fill:
    STORE EAX, [ESI]
    ADD ESI, EDI
    DEC ECX
    JNZ stride3_fill
    LOAD_IMM ESI, 4096
    LOAD_IMM EDI, 2
    LOAD_IMM ECX, 15
    LOAD_IMM EBX, 0
stride2_read:
    LOAD EDX, [ESI]
    ADD EBX, EDX
    ADD ESI, EDI
    DEC ECX
    JNZ stride2_read
    LOAD_IMM ESI, 4197
    LOAD_IMM EDI, 3
    LOAD_IMM ECX, 25
stride3_read:
    LOAD EDX, [ESI]
    ADD EBX, EDX
    ADD ESI, EDI
    DEC ECX
    JNZ stride3_read

    ; stride-2 bank sum 1..15 = 120, stride-3 bank sum 25*5 = 125
    .assert_reg EBX, 245
    .assert_reg ECX, 0
}

.test "bench_edge_reverse_walk" {
    .description "Benchmark: reverse-order store then load walk over 40 cells"
    .author "bobrossrtx"
    .category "Edge Memory"
    .tag "benchmark"
    .tag "reverse"
    .tag "walk"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM ESI, 4135
    LOAD_IMM EAX, 1
    LOAD_IMM ECX, 40
rev_fill:
    STORE EAX, [ESI]
    INC EAX
    DEC ESI
    DEC ECX
    JNZ rev_fill
    LOAD_IMM EAX, 0
    LOAD_IMM ESI, 4096
    LOAD_IMM EBX, 0
    LOAD_IMM ECX, 40
rev_read:
    LOAD EDX, [ESI]
    ADD EBX, EDX
    INC ESI
    DEC ECX
    JNZ rev_read

    ; values 1..40 stored descending, summed back ascending = 820
    .assert_reg EBX, 820
    .assert_reg ESI, 4136
}

.test "bench_edge_copy_offset" {
    .description "Benchmark: overlapping copy pattern with dst ahead of src by 5"
    .author "bobrossrtx"
    .category "Edge Memory"
    .tag "benchmark"
    .tag "copy"
    .tag "overlap"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "instructions"
    .maxsteps 500000

    LOAD_IMM ESI, 4220
    LOAD_IMM EAX, 1
    LOAD_IMM ECX, 20
csrc_fill:
    STORE EAX, [ESI]
    INC EAX
    INC ESI
    DEC ECX
    JNZ csrc_fill
    LOAD_IMM ESI, 4220
    LOAD_IMM EDI, 4225
    LOAD_IMM ECX, 20
cofs_copy:
    LOAD EAX, [ESI]
    STORE EAX, [EDI]
    INC ESI
    INC EDI
    DEC ECX
    JNZ cofs_copy
    LOAD_IMM ESI, 4220
    LOAD_IMM EBX, 0
    LOAD_IMM ECX, 25
cofs_verify:
    LOAD EDX, [ESI]
    ADD EBX, EDX
    INC ESI
    DEC ECX
    JNZ cofs_verify

    ; overlapping forward copy repeats the 1..5 pattern across the window:
    ; 25-cell sum = 75
    .assert_reg EBX, 75
    .assert_reg ESI, 4245
}

.test "bench_edge_zero_verify" {
    .description "Benchmark: dirty fill, zero fill, then verification read sweep"
    .author "bobrossrtx"
    .category "Edge Memory"
    .tag "benchmark"
    .tag "zero"
    .tag "fill"
    .tag "verify"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM ESI, 4300
    LOAD_IMM EAX, 55
    LOAD_IMM ECX, 30
zv_dirty:
    STORE EAX, [ESI]
    INC ESI
    DEC ECX
    JNZ zv_dirty
    LOAD_IMM ESI, 4300
    LOAD_IMM EAX, 0
    LOAD_IMM ECX, 30
zv_zero:
    STORE EAX, [ESI]
    INC ESI
    DEC ECX
    JNZ zv_zero
    LOAD_IMM ESI, 4300
    LOAD_IMM EBX, 0
    LOAD_IMM ECX, 30
zv_verify:
    LOAD EDX, [ESI]
    ADD EBX, EDX
    INC ESI
    DEC ECX
    JNZ zv_verify

    ; all 30 cells zeroed: verification sum is 0
    .assert_reg EBX, 0
    .assert_reg ESI, 4330
}

.test "bench_edge_boundary_1mb" {
    .description "Benchmark: memory traffic near the 0x10000 boundary of the image"
    .author "bobrossrtx"
    .category "Edge Memory"
    .tag "benchmark"
    .tag "boundary"
    .tag "addressing"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM ESI, 130944
    LOAD_IMM EAX, 7
    LOAD_IMM ECX, 32
bnd_fill:
    STORE EAX, [ESI]
    INC ESI
    DEC ECX
    JNZ bnd_fill
    LOAD_IMM ESI, 130944
    LOAD_IMM EBX, 0
    LOAD_IMM ECX, 32
bnd_read:
    LOAD EDX, [ESI]
    ADD EBX, EDX
    INC ESI
    DEC ECX
    JNZ bnd_read
    LOAD EDX, 130975

    ; 32 cells of 7 at the 0x1FFE0..0x1FFF range near the declared image end
    .assert_reg EDX, 7
    .assert_reg EBX, 224
}

.test "bench_edge_nested_early_exit" {
    .description "Benchmark: nested loops with an early-exit break through the inner body"
    .author "bobrossrtx"
    .category "Edge Memory"
    .tag "benchmark"
    .tag "nested"
    .tag "early-exit"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 0
    LOAD_IMM ESI, 0
    LOAD_IMM EBP, 30
    LOAD_IMM EDI, 15
    LOAD_IMM EDX, 0
nested_outer:
    LOAD_IMM ECX, 30
    LOAD_IMM EDX, 0
nested_inner:
    INC EAX
    INC EDX
    CMP EDX, EDI
    JZ nested_break
    DEC ECX
    JNZ nested_inner
nested_break:
    INC ESI
    CMP ESI, EBP
    JNE nested_outer

    ; outer runs 30 times, inner exits at count 15 each time: EAX = 450
    .assert_reg EAX, 450
    .assert_reg ESI, 30
}

.test "bench_edge_rmw_slot" {
    .description "Benchmark: loop-carried read-modify-write dependency on one memory slot"
    .author "bobrossrtx"
    .category "Edge Memory"
    .tag "benchmark"
    .tag "rmw"
    .tag "dependency"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "instructions"
    .maxsteps 500000

    LOAD_IMM EAX, 0
    STORE EAX, 4400
    LOAD_IMM EBX, 3
    LOAD_IMM ECX, 80
rmw_loop:
    LOAD EAX, 4400
    ADD EAX, EBX
    STORE EAX, 4400
    DEC ECX
    JNZ rmw_loop
    LOAD EAX, 4400

    ; 80 iterations of +3 through one byte cell = 240
    .assert_reg EAX, 240
    .assert_reg ECX, 0
}

.test "bench_edge_bank_alternation" {
    .description "Benchmark: alternating read-modify-write across two memory banks"
    .author "bobrossrtx"
    .category "Edge Memory"
    .tag "benchmark"
    .tag "banks"
    .tag "alternation"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM ESI, 4420
    LOAD_IMM EDI, 4460
    LOAD_IMM ECX, 30
    LOAD_IMM EBP, 0
    LOAD_IMM EDX, 0
    LOAD_IMM EAX, 1
bank_loop:
    LOAD EBX, [ESI]
    INC EBX
    STORE EBX, [ESI]
    ADD EBP, EBX
    LOAD EBX, [EDI]
    ADD EBX, EAX
    ADD EBX, EAX
    STORE EBX, [EDI]
    ADD EDX, EBX
    INC ESI
    INC EDI
    DEC ECX
    JNZ bank_loop
    LOAD_IMM ESI, 4420
    LOAD_IMM EDI, 4460
    LOAD_IMM ECX, 30
bank_loop2:
    LOAD EBX, [ESI]
    INC EBX
    STORE EBX, [ESI]
    ADD EBP, EBX
    LOAD EBX, [EDI]
    ADD EBX, EAX
    ADD EBX, EAX
    STORE EBX, [EDI]
    ADD EDX, EBX
    INC ESI
    INC EDI
    DEC ECX
    JNZ bank_loop2

    ; two RMW passes per bank: pass 1 lifts A cells 0->1 (sum 30) and B
    ; cells 0->2 (sum 60); pass 2 lifts A 1->2 (sum 60) and B 2->4 (sum 120)
    .assert_reg EBP, 90
    .assert_reg EDX, 180
    .assert_reg ECX, 0
}

.test "bench_edge_not_taken_heavy" {
    .description "Benchmark: conditional jump that is never taken inside a tight loop"
    .author "bobrossrtx"
    .category "Edge Memory"
    .tag "benchmark"
    .tag "branch"
    .tag "not-taken"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 0
    LOAD_IMM EBX, 5
    LOAD_IMM ECX, 300
    LOAD_IMM EDI, 999
nt_loop:
    ADD EAX, EBX
    CMP EAX, EDI
    JZ nt_skipped
    DEC ECX
    JNZ nt_loop
nt_skipped:
    ; EAX = 1500 never matches the 999 guard: 300 not-taken JZ executions
    .assert_reg EAX, 1500
    .assert_reg ECX, 0
}

.test "bench_edge_stack_free_recursion" {
    .description "Benchmark: factorial recursion shape emulated with a loop and memory depth slot"
    .author "bobrossrtx"
    .category "Edge Memory"
    .tag "benchmark"
    .tag "recursion"
    .tag "emulation"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    ; emulate fact(8): depth counter in a memory slot, product in a register
    LOAD_IMM EAX, 1
    LOAD_IMM ECX, 8
    LOAD_IMM ESI, 0
    LOAD_IMM EDI, 8
sf_rec_loop:
    INC ESI
    STORE ESI, 4500
    MUL EAX, ESI
    LOAD EDX, 4500
    CMP EDX, EDI
    JNE sf_rec_loop

    ; 8! = 40320
    .assert_reg EAX, 40320
    .assert_reg ESI, 8
}

.test "bench_edge_push_pop_pairs" {
    .description "Benchmark: PUSH/POP pairs saving and restoring a working register"
    .author "bobrossrtx"
    .category "Edge Memory"
    .tag "benchmark"
    .tag "stack"
    .tag "push"
    .tag "pop"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 0
    LOAD_IMM EBX, 1
    LOAD_IMM ECX, 50
    LOAD_IMM ESI, 2
pp_loop:
    ADD EAX, EBX
    PUSH EAX
    MUL EAX, ESI
    POP EAX
    INC EBX
    DEC ECX
    JNZ pp_loop

    ; accumulates 1..50, scratch doubling discarded by each POP
    .assert_reg EAX, 1275
    .assert_reg ECX, 0
}
