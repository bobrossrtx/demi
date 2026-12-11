; Memory Benchmark Suite
; Measures memory subsystem: store/load pairs, sequential fill and
; read sweeps, strided access, block copy emulation, zero fill,
; arithmetic-on-memory mixes, swap patterns, table building and
; reverse reads.

.test "bench_store_load" {
    .description "Benchmark: repeated STORE/LOAD round trips (instruction throughput)"
    .author "bobrossrtx"
    .category "Memory"
    .tag "benchmark"
    .tag "store"
    .tag "load"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "instructions"
    .maxsteps 500000

    LOAD_IMM EAX, 7
    LOAD_IMM ECX, 200
    LOAD_IMM EBX, 0
sl_loop:
    STORE EAX, 100
    LOAD EBX, 100
    DEC ECX
    JNZ sl_loop

    .assert_reg EBX, 7
    .assert_reg ECX, 0
}

.test "bench_seq_fill" {
    .description "Benchmark: sequential STORE fill of 100 memory cells (instruction throughput)"
    .author "bobrossrtx"
    .category "Memory"
    .tag "benchmark"
    .tag "fill"
    .tag "store"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "instructions"
    .maxsteps 500000

    LOAD_IMM EAX, 0
    LOAD_IMM ESI, 100
    LOAD_IMM ECX, 100
fill_loop:
    STORE EAX, [ESI]
    INC EAX
    INC ESI
    DEC ECX
    JNZ fill_loop

    .assert_reg EAX, 100
    .assert_reg ESI, 200
    .assert_reg ECX, 0
}

.test "bench_seq_read" {
    .description "Benchmark: sequential LOAD sweep over 100 memory cells with sum"
    .author "bobrossrtx"
    .category "Memory"
    .tag "benchmark"
    .tag "read"
    .tag "load"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 1
    LOAD_IMM ESI, 100
    LOAD_IMM ECX, 100
fill_loop:
    STORE EAX, [ESI]
    INC ESI
    DEC ECX
    JNZ fill_loop
    LOAD_IMM EAX, 0
    LOAD_IMM ESI, 100
    LOAD_IMM ECX, 100
read_loop:
    LOAD EDX, [ESI]
    ADD EAX, EDX
    INC ESI
    DEC ECX
    JNZ read_loop

    ; sum of 100 ones = 100
    .assert_reg EAX, 100
    .assert_reg ESI, 200
    .assert_reg ECX, 0
}

.test "bench_strided_access" {
    .description "Benchmark: strided (every 4th byte) store and load sweep"
    .author "bobrossrtx"
    .category "Memory"
    .tag "benchmark"
    .tag "strided"
    .tag "cache"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 5
    LOAD_IMM ESI, 100
    LOAD_IMM ECX, 25
    LOAD_IMM EDI, 4
stride_fill:
    STORE EAX, [ESI]
    ADD ESI, EDI
    DEC ECX
    JNZ stride_fill
    LOAD_IMM ESI, 100
    LOAD_IMM ECX, 25
    LOAD_IMM EBX, 0
stride_read:
    LOAD EDX, [ESI]
    ADD EBX, EDX
    ADD ESI, EDI
    DEC ECX
    JNZ stride_read

    .assert_reg EBX, 125
    .assert_reg ESI, 200
    .assert_reg ECX, 0
}

.test "bench_copy_emul" {
    .description "Benchmark: byte copy emulation of 20 cells via LOAD/STORE"
    .author "bobrossrtx"
    .category "Memory"
    .tag "benchmark"
    .tag "copy"
    .tag "block"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 1
    LOAD_IMM ESI, 100
    LOAD_IMM ECX, 20
src_fill:
    STORE EAX, [ESI]
    INC EAX
    INC ESI
    DEC ECX
    JNZ src_fill
    LOAD_IMM ESI, 100
    LOAD_IMM EDI, 150
    LOAD_IMM ECX, 20
copy_loop:
    LOAD EAX, [ESI]
    STORE EAX, [EDI]
    INC ESI
    INC EDI
    DEC ECX
    JNZ copy_loop
    LOAD EAX, [150]
    LOAD EBX, [169]

    .assert_reg EAX, 1
    .assert_reg EBX, 20
    .assert_reg ESI, 120
    .assert_reg EDI, 170
}

.test "bench_zero_fill" {
    .description "Benchmark: zeroing 50 memory cells in a tight loop"
    .author "bobrossrtx"
    .category "Memory"
    .tag "benchmark"
    .tag "zero"
    .tag "fill"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 1
    LOAD_IMM ESI, 100
    LOAD_IMM ECX, 50
dirty_fill:
    STORE EAX, [ESI]
    INC ESI
    DEC ECX
    JNZ dirty_fill
    LOAD_IMM EAX, 0
    LOAD_IMM ESI, 100
    LOAD_IMM ECX, 50
zero_loop:
    STORE EAX, [ESI]
    INC ESI
    DEC ECX
    JNZ zero_loop
    LOAD EDX, 149

    .assert_reg EDX, 0
    .assert_reg ESI, 150
    .assert_reg ECX, 0
}

.test "bench_mem_arith_mix" {
    .description "Benchmark: arithmetic accumulated into a memory cell"
    .author "bobrossrtx"
    .category "Memory"
    .tag "benchmark"
    .tag "memory"
    .tag "arithmetic"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 0
    STORE EAX, 100
    LOAD_IMM EBX, 3
    LOAD_IMM ECX, 85
    LOAD_IMM ESI, 0
ma_loop:
    LOAD EAX, 100
    ADD EAX, EBX
    STORE EAX, 100
    INC ESI
    CMP ESI, ECX
    JL ma_loop
    LOAD EAX, 100

    .assert_reg EAX, 255
    .assert_reg ESI, 85
}

.test "bench_swap_pattern" {
    .description "Benchmark: repeated register-mediated swap of two memory cells"
    .author "bobrossrtx"
    .category "Memory"
    .tag "benchmark"
    .tag "swap"
    .tag "load"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 1
    STORE EAX, 100
    LOAD_IMM EAX, 2
    STORE EAX, 101
    LOAD_IMM ECX, 150
swap_loop:
    LOAD EBX, [100]
    LOAD EAX, [101]
    STORE EAX, [100]
    STORE EBX, [101]
    DEC ECX
    JNZ swap_loop
    LOAD EDX, [100]
    LOAD ESI, [101]

    .assert_reg EDX, 1
    .assert_reg ESI, 2
    .assert_reg ECX, 0
}

.test "bench_table_build" {
    .description "Benchmark: building a squares table i*i in memory"
    .author "bobrossrtx"
    .category "Memory"
    .tag "benchmark"
    .tag "table"
    .tag "mul"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM ESI, 100
    LOAD_IMM ECX, 12
    LOAD_IMM EDI, 0
table_loop:
    MOV EAX, EDI
    MUL EAX, EDI
    STORE EAX, [ESI]
    INC EDI
    INC ESI
    DEC ECX
    JNZ table_loop
    LOAD EAX, [105]

    .assert_reg EAX, 25
    .assert_reg EDI, 12
    .assert_reg ECX, 0
}

.test "bench_reverse_read" {
    .description "Benchmark: reverse-order read of memory cells"
    .author "bobrossrtx"
    .category "Memory"
    .tag "benchmark"
    .tag "reverse"
    .tag "read"
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 1
    STORE EAX, 200
    LOAD_IMM EAX, 2
    STORE EAX, 201
    LOAD_IMM EAX, 3
    STORE EAX, 202
    LOAD_IMM EAX, 4
    STORE EAX, 203
    LOAD_IMM EAX, 0
    LOAD_IMM ESI, 203
    LOAD EBX, [ESI]
    DEC ESI
    LOAD ECX, [ESI]
    DEC ESI
    LOAD EDX, [ESI]
    DEC ESI
    LOAD EDI, [ESI]
    ADD EAX, EBX
    ADD EAX, ECX
    ADD EAX, EDX
    ADD EAX, EDI

    .assert_reg EAX, 10
    .assert_reg ESI, 200
}
