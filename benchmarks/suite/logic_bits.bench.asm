; Logic / Bitwise Benchmark Suite
; Measures bitwise ALU throughput: AND, OR, XOR, NOT, shifts,
; rotate emulation, bit testing, mask building and compare chains.

.test "bench_and_loop" {
    .description "Benchmark: repeated bitwise AND on registers"
    .author "bobrossrtx"
    .category "Logic/Bitwise"
    .tag "benchmark"
    .tag "and"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 4294967295
    LOAD_IMM EBX, 65535
    LOAD_IMM ECX, 300
and_loop:
    AND EAX, EBX
    DEC ECX
    JNZ and_loop

    .assert_reg EAX, 65535
    .assert_reg ECX, 0
}

.test "bench_or_loop" {
    .description "Benchmark: repeated bitwise OR on registers"
    .author "bobrossrtx"
    .category "Logic/Bitwise"
    .tag "benchmark"
    .tag "or"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 0
    LOAD_IMM EBX, 1
    LOAD_IMM ECX, 16
or_loop:
    OR EAX, EBX
    SHL EBX, 1
    DEC ECX
    JNZ or_loop

    ; builds 0xFFFF one bit at a time
    .assert_reg EAX, 65535
    .assert_reg ECX, 0
}

.test "bench_xor_loop" {
    .description "Benchmark: repeated bitwise XOR on registers"
    .author "bobrossrtx"
    .category "Logic/Bitwise"
    .tag "benchmark"
    .tag "xor"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 255
    LOAD_IMM EBX, 128
    LOAD_IMM ECX, 100
xor_loop:
    XOR EAX, EBX
    XOR EBX, EAX
    XOR EAX, EBX
    DEC ECX
    JNZ xor_loop

    ; full triple XOR-swap each iteration restores the pair;
    ; even iteration count ends with original values
    .assert_reg ECX, 0
    .assert_reg EAX, 255
    .assert_reg EBX, 128
}

.test "bench_not_loop" {
    .description "Benchmark: repeated bitwise NOT on a register"
    .author "bobrossrtx"
    .category "Logic/Bitwise"
    .tag "benchmark"
    .tag "not"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 170
    LOAD_IMM ECX, 500
not_loop:
    NOT EAX
    DEC ECX
    JNZ not_loop

    ; even iteration count: NOT NOT x = x
    .assert_reg EAX, 170
    .assert_reg ECX, 0
}

.test "bench_shift_left" {
    .description "Benchmark: repeated SHL doubling chain"
    .author "bobrossrtx"
    .category "Logic/Bitwise"
    .tag "benchmark"
    .tag "shift"
    .tag "shl"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 1
    LOAD_IMM ECX, 16
shl_loop:
    SHL EAX, 1
    DEC ECX
    JNZ shl_loop

    .assert_reg EAX, 65536
    .assert_reg ECX, 0
}

.test "bench_shift_right" {
    .description "Benchmark: repeated SHR halving chain"
    .author "bobrossrtx"
    .category "Logic/Bitwise"
    .tag "benchmark"
    .tag "shift"
    .tag "shr"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 1048576
    LOAD_IMM ECX, 20
shr_loop:
    SHR EAX, 1
    DEC ECX
    JNZ shr_loop

    .assert_reg EAX, 1
    .assert_reg ECX, 0
}

.test "bench_rotate_emul" {
    .description "Benchmark: rotate-left emulation using SHL, SHR and OR"
    .author "bobrossrtx"
    .category "Logic/Bitwise"
    .tag "benchmark"
    .tag "rotate"
    .tag "shift"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    ; rotate a 16-bit pattern left by 1 inside a 16-bit window
    LOAD_IMM EAX, 40961
    LOAD_IMM ECX, 100
    LOAD_IMM ESI, 65535
rot_loop:
    MOV EDX, EAX
    SHL EDX, 1
    MOV EBX, EAX
    SHR EBX, 15
    OR EDX, EBX
    AND EDX, ESI
    MOV EAX, EDX
    DEC ECX
    JNZ rot_loop

    ; 16-bit rotate-left by 100 of 0xA001 lands on 0x1A
    .assert_reg ECX, 0
    .assert_reg EAX, 26
}

.test "bench_bit_test" {
    .description "Benchmark: bit testing via AND with a shifting mask"
    .author "bobrossrtx"
    .category "Logic/Bitwise"
    .tag "benchmark"
    .tag "bit"
    .tag "and"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 0
    LOAD_IMM ESI, 341
    LOAD_IMM EDI, 1
    LOAD_IMM ECX, 10
bt_loop:
    MOV EDX, ESI
    AND EDX, EDI
    ADD EAX, EDX
    SHL EDI, 1
    DEC ECX
    JNZ bt_loop

    ; 341 = 0b101010101, sum of set bits weighted by shifting mask = 341
    .assert_reg EAX, 341
    .assert_reg ECX, 0
}

.test "bench_mask_build" {
    .description "Benchmark: building bit masks with OR and SHL"
    .author "bobrossrtx"
    .category "Logic/Bitwise"
    .tag "benchmark"
    .tag "mask"
    .tag "or"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 0
    LOAD_IMM EBX, 1
    LOAD_IMM ECX, 24
mask_loop:
    OR EAX, EBX
    SHL EBX, 1
    DEC ECX
    JNZ mask_loop

    ; 24 one-bits = 0xFFFFFF
    .assert_reg EAX, 16777215
    .assert_reg ECX, 0
}

.test "bench_cmp_chain" {
    .description "Benchmark: CMP + conditional branch chains (flags throughput)"
    .author "bobrossrtx"
    .category "Logic/Bitwise"
    .tag "benchmark"
    .tag "cmp"
    .tag "flags"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 0
    LOAD_IMM ESI, 0
    LOAD_IMM EBX, 1
    LOAD_IMM ECX, 200
    LOAD_IMM EDI, 0
cmp_loop:
    MOV EDX, ESI
    AND EDX, EBX
    CMP EDX, EDI
    JZ cmp_even
    ADD EAX, EBX
    JMP cmp_step
cmp_even:
    ADD EAX, EBX
    ADD EAX, EBX
cmp_step:
    INC ESI
    DEC ECX
    JNZ cmp_loop

    ; alternating even/odd weighting over 200 iterations
    .assert_reg EAX, 300
    .assert_reg ESI, 200
}
