; Edge Case Logic Benchmark Suite
; Bitwise edge behavior: maximal shifts, variable-amount shift emulation,
; all-ones masks, parity folding, rotate emulation, bit scanning,
; gray-code chains, popcount, mask widening and CMP flag cascades.

.test "bench_edge_shift31_loop" {
    .description "Benchmark: SHL by 31 and SHR by 31 round trips on a small value"
    .author "bobrossrtx"
    .category "Edge Logic"
    .tag "benchmark"
    .tag "shift"
    .tag "boundary"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 12345
    LOAD_IMM ECX, 100
sh31_loop:
    SHL EAX, 31
    SHR EAX, 31
    DEC ECX
    JNZ sh31_loop

    ; 12345 << 31 keeps only bit 0 (=1), >> 31 yields 1
    .assert_reg ECX, 0
    .assert_reg EAX, 1
}

.test "bench_edge_shift_var_emul" {
    .description "Benchmark: variable shift amount emulated with SHL-by-1 loops"
    .author "bobrossrtx"
    .category "Edge Logic"
    .tag "benchmark"
    .tag "shift"
    .tag "variable"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    ; shift 3 left by 10 using a counted SHL-by-1 loop, then SHR back by 10
    ; (the engine takes only immediate shift amounts, so counts live in regs)
    LOAD_IMM EAX, 3
    LOAD_IMM ECX, 10
shvar_lloop:
    SHL EAX, 1
    DEC ECX
    JNZ shvar_lloop
    LOAD_IMM EDX, 10
shvar_rloop:
    SHR EAX, 1
    DEC EDX
    JNZ shvar_rloop

    ; 3 << 10 = 3072, >> 10 restores 3
    .assert_reg EAX, 3
    .assert_reg EDX, 0
}

.test "bench_edge_allones_masks" {
    .description "Benchmark: AND/OR/XOR against the all-ones mask 0xFFFFFFFF"
    .author "bobrossrtx"
    .category "Edge Logic"
    .tag "benchmark"
    .tag "mask"
    .tag "allones"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 305419896
    LOAD_IMM EBX, 4294967295
    LOAD_IMM ECX, 200
allone_loop:
    AND EAX, EBX
    OR EAX, EBX
    XOR EAX, EBX
    DEC ECX
    JNZ allone_loop

    ; x AND ~0 = x; x OR ~0 = ~0; ~0 XOR ~0 = 0
    .assert_reg ECX, 0
    .assert_reg EAX, 0
}

.test "bench_edge_parity_fold" {
    .description "Benchmark: parity of 0x12345678 via XOR right-shift folding"
    .author "bobrossrtx"
    .category "Edge Logic"
    .tag "benchmark"
    .tag "parity"
    .tag "xor"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "instructions"
    .maxsteps 500000

    LOAD_IMM EAX, 305419896
    MOV EDX, EAX
    SHR EDX, 16
    XOR EAX, EDX
    MOV EDX, EAX
    SHR EDX, 8
    XOR EAX, EDX
    MOV EDX, EAX
    SHR EDX, 4
    XOR EAX, EDX
    MOV EDX, EAX
    SHR EDX, 2
    XOR EAX, EDX
    MOV EDX, EAX
    SHR EDX, 1
    XOR EAX, EDX
    LOAD_IMM EBX, 1
    AND EAX, EBX

    ; 0x12345678 has 13 set bits, odd parity -> 1
    .assert_reg EAX, 1
}

.test "bench_edge_rotate32_emul" {
    .description "Benchmark: 32-bit rotate-left by 1 emulated with SHL/SHR/OR, 96 rounds"
    .author "bobrossrtx"
    .category "Edge Logic"
    .tag "benchmark"
    .tag "rotate"
    .tag "shift"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 2147483649
    LOAD_IMM ECX, 96
rot32_loop:
    MOV EDX, EAX
    SHR EDX, 31
    SHL EAX, 1
    OR EAX, EDX
    DEC ECX
    JNZ rot32_loop

    ; 0x80000001 rotated left by 96 = 3 full rotations, returns to start
    .assert_reg ECX, 0
    .assert_reg EAX, 2147483649
}

.test "bench_edge_bitscan_emul" {
    .description "Benchmark: highest-set-bit scan via SHR/JZ until the register empties"
    .author "bobrossrtx"
    .category "Edge Logic"
    .tag "benchmark"
    .tag "bitscan"
    .tag "shr"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 4194304
    LOAD_IMM EBX, 0
    LOAD_IMM EDI, 0
scan_loop:
    CMP EAX, EDI
    JZ scan_done
    INC EBX
    SHR EAX, 1
    JMP scan_loop
scan_done:
    DEC EBX

    ; 2^22 takes 22 single shifts to reach zero
    .assert_reg EAX, 0
    .assert_reg EBX, 22
}

.test "bench_edge_gray_fold" {
    .description "Benchmark: XOR fold of gray codes x^(x>>1) for x = 0..49"
    .author "bobrossrtx"
    .category "Edge Logic"
    .tag "benchmark"
    .tag "gray"
    .tag "xor"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 0
    LOAD_IMM ESI, 0
    LOAD_IMM ECX, 50
gray_loop:
    MOV EBX, ESI
    SHR EBX, 1
    XOR EBX, ESI
    XOR EAX, EBX
    INC ESI
    DEC ECX
    JNZ gray_loop

    ; XOR of 50 gray-code values: even-index pairs cancel except 49
    .assert_reg ECX, 0
    .assert_reg EAX, 1
}

.test "bench_edge_popcount_small" {
    .description "Benchmark: popcount of five fixed values via SHR/AND bit counting, 20 rounds"
    .author "bobrossrtx"
    .category "Edge Logic"
    .tag "benchmark"
    .tag "popcount"
    .tag "bits"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 0
    LOAD_IMM ECX, 20
    LOAD_IMM EBP, 1
    LOAD_IMM EDI, 0
popc_rounds:
    LOAD_IMM ESI, 219
popc_c1:
    CMP ESI, EDI
    JZ popc_n1
    MOV EDX, ESI
    AND EDX, EBP
    CMP EDX, EDI
    JZ popc_s1
    INC EAX
popc_s1:
    SHR ESI, 1
    JMP popc_c1
popc_n1:
    LOAD_IMM ESI, 170
popc_c2:
    CMP ESI, EDI
    JZ popc_n2
    MOV EDX, ESI
    AND EDX, EBP
    CMP EDX, EDI
    JZ popc_s2
    INC EAX
popc_s2:
    SHR ESI, 1
    JMP popc_c2
popc_n2:
    LOAD_IMM ESI, 255
popc_c3:
    CMP ESI, EDI
    JZ popc_n3
    MOV EDX, ESI
    AND EDX, EBP
    CMP EDX, EDI
    JZ popc_s3
    INC EAX
popc_s3:
    SHR ESI, 1
    JMP popc_c3
popc_n3:
    LOAD_IMM ESI, 7
popc_c4:
    CMP ESI, EDI
    JZ popc_n4
    MOV EDX, ESI
    AND EDX, EBP
    CMP EDX, EDI
    JZ popc_s4
    INC EAX
popc_s4:
    SHR ESI, 1
    JMP popc_c4
popc_n4:
    LOAD_IMM ESI, 1
popc_c5:
    CMP ESI, EDI
    JZ popc_n5
    MOV EDX, ESI
    AND EDX, EBP
    CMP EDX, EDI
    JZ popc_s5
    INC EAX
popc_s5:
    SHR ESI, 1
    JMP popc_c5
popc_n5:
    DEC ECX
    JNZ popc_rounds

    ; 219=6 bits, 170=4, 255=8, 7=3, 1=1 -> 22 per round, 20 rounds = 440
    .assert_reg ECX, 0
    .assert_reg EAX, 440
}

.test "bench_edge_mask_widening" {
    .description "Benchmark: widening low-bit mask 1,3,7,... then AND against a fixed value"
    .author "bobrossrtx"
    .category "Edge Logic"
    .tag "benchmark"
    .tag "mask"
    .tag "widening"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 0
    LOAD_IMM EBX, 1
    LOAD_IMM ECX, 31
    LOAD_IMM ESI, 305419896
maskw_loop:
    OR EAX, EBX
    SHL EBX, 1
    INC EBX
    DEC ECX
    JNZ maskw_loop
    AND EAX, ESI

    ; 31 ones = 0x7FFFFFFF; 0x12345678 has bit31 clear so unchanged
    .assert_reg ECX, 0
    .assert_reg EAX, 305419896
}

.test "bench_edge_cmp_flag_cascade" {
    .description "Benchmark: CMP/JL/JZ/JG cascade over 1..200 with per-range weights"
    .author "bobrossrtx"
    .category "Edge Logic"
    .tag "benchmark"
    .tag "cmp"
    .tag "flags"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "instructions"
    .maxsteps 500000

    LOAD_IMM EAX, 0
    LOAD_IMM ESI, 1
    LOAD_IMM EDI, 100
    LOAD_IMM ECX, 201
cmpcas_loop:
    CMP ESI, EDI
    JL cmpcas_small
    JZ cmpcas_equal
    ADD EAX, ESI
    LOAD_IMM EDX, 3
    ADD EAX, EDX
    JMP cmpcas_next
cmpcas_small:
    ADD EAX, ESI
    INC EAX
    JMP cmpcas_next
cmpcas_equal:
    ADD EAX, ESI
    LOAD_IMM EDX, 2
    ADD EAX, EDX
cmpcas_next:
    INC ESI
    CMP ESI, ECX
    JNE cmpcas_loop

    ; weights over the shared base sum(1..200)=20100: +99*1 +1*2 +100*3
    ; = 20100 + 401 = 20501
    .assert_reg ESI, 201
    .assert_reg EAX, 20501
}
