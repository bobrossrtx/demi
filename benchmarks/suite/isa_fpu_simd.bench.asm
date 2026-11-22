; FPU/SIMD Benchmark Suite
; Measures floating-point (x87-style) and packed SIMD throughput:
; FPU add/mul chains, load/store pressure, compare-and-branch loops,
; integer<->float conversion round trips, FPU division and sqrt chains,
; packed-single vector arithmetic and CMPPS compare patterns.

.test "bench_fpu_add_chain" {
    .description "Benchmark: FPU accumulation chain (300 adds of 3)"
    .author "bobrossrtx"
    .category "FPU/SIMD"
    .tag "benchmark"
    .tag "fpu"
    .tag "fadd"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    FINIT
    FILD 0
    LOAD_IMM ECX, 300
fadd_loop:
    FADD 3
    DEC ECX
    JNZ fadd_loop
    FISTP 2000

    ; 300 * 3 = 900 = 0x00000384 stored as int32 (bytes 84 03 00 00)
    .assert_reg ECX, 0
    .assert_mem 2000, 132
    .assert_mem 2001, 3
    .assert_mem 2002, 0
    .assert_mem 2003, 0
}

.test "bench_fpu_mul_chain" {
    .description "Benchmark: FPU multiplication chain (doubling 20 times)"
    .author "bobrossrtx"
    .category "FPU/SIMD"
    .tag "benchmark"
    .tag "fpu"
    .tag "fmul"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    FINIT
    FILD 1
    LOAD_IMM ECX, 20
fmul_loop:
    FMUL 2
    DEC ECX
    JNZ fmul_loop
    FISTP 2010

    ; 2^20 = 1048576 = 0x00100000
    .assert_reg ECX, 0
    .assert_mem 2010, 0
    .assert_mem 2011, 0
    .assert_mem 2012, 16
    .assert_mem 2013, 0
}

.test "bench_fpu_ldst" {
    .description "Benchmark: FPU store + GPR byte readback bridge (FST to memory, LOAD x8)"
    .author "bobrossrtx"
    .category "FPU/SIMD"
    .tag "benchmark"
    .tag "fpu"
    .tag "fld"
    .tag "fst"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    FINIT
    FILD 42
    LOAD_IMM ECX, 25
fldst_loop:
    ; store ST(0) as double to 2020, then read bytes back via legacy GPR loads
    FST 2020
    LOAD EAX, 2020
    LOAD EBX, 2021
    LOAD EDX, 2022
    LOAD ESI, 2023
    LOAD EDI, 2024
    LOAD EBP, 2026
    DEC ECX
    JNZ fldst_loop

    ; double 42.0 = 0x4045000000000000 -> bytes 00 00 00 00 00 00 45 40
    .assert_reg ECX, 0
    .assert_reg EAX, 0
    .assert_reg EBX, 0
    .assert_reg EDX, 0
    .assert_reg ESI, 0
    .assert_reg EDI, 0
    .assert_reg EBP, 69
}

.test "bench_fpu_cmp_branch" {
    .description "Benchmark: FPU compare (FCOMPP) driving CPU branch decisions"
    .author "bobrossrtx"
    .category "FPU/SIMD"
    .tag "benchmark"
    .tag "fpu"
    .tag "fcompp"
    .tag "branch"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    ; Each round pushes 100.0 and 50.0, compares via FCOMPP:
    ; ST(0)=50 < ST(1)=100 -> CF=1, ZF=0. Counts rounds where JNC would be taken.
    LOAD_IMM ECX, 40
    LOAD_IMM EBP, 0
fcmp_loop:
    FINIT
    FILD 100
    FILD 50
    FCOMPP
    JNC fcmp_greater
    JMP fcmp_step
fcmp_greater:
    INC EBP
fcmp_step:
    DEC ECX
    JNZ fcmp_loop

    ; CF=1 every round: JNC never taken, EBP stays 0
    .assert_reg EBP, 0
    .assert_reg ECX, 0
}

.test "bench_fpu_convert" {
    .description "Benchmark: int->float->int conversion round trips (FILD/FISTP)"
    .author "bobrossrtx"
    .category "FPU/SIMD"
    .tag "benchmark"
    .tag "fpu"
    .tag "convert"
    .tag "fild"
    .tag "fistp"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "instructions"
    .maxsteps 500000

    LOAD_IMM ECX, 200
    LOAD_IMM EAX, 1
conv_loop:
    FILD 7
    FADD 1
    FISTP 2050
    INC EAX
    DEC ECX
    JNZ conv_loop

    ; last stored value: 7 + 1 = 8 (single conversion each round)
    .assert_reg ECX, 0
    .assert_reg EAX, 201
    .assert_mem 2050, 8
    .assert_mem 2051, 0
    .assert_mem 2052, 0
    .assert_mem 2053, 0
}

.test "bench_fpu_div_chain" {
    .description "Benchmark: FPU division chain (repeated halving plus exact division)"
    .author "bobrossrtx"
    .category "FPU/SIMD"
    .tag "benchmark"
    .tag "fpu"
    .tag "fdiv"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    ; 1,000,000 halved 10 times = 976.5625; FISTP truncates to 976 = 0x000003D0
    FINIT
    FILD 1000000
    LOAD_IMM ECX, 10
fdiv_loop:
    FDIV 2
    DEC ECX
    JNZ fdiv_loop
    FISTP 2060

    .assert_reg ECX, 0
    .assert_mem 2060, 208
    .assert_mem 2061, 3
    .assert_mem 2062, 0
    .assert_mem 2063, 0

    ; second chain: 1000/8/5 = 25 exactly
    FINIT
    FILD 1000
    FDIV 8
    FDIV 5
    FISTP 2064
    .assert_mem 2064, 25
    .assert_mem 2065, 0
    .assert_mem 2066, 0
    .assert_mem 2067, 0
}

.test "bench_fpu_sqrt_chain" {
    .description "Benchmark: repeated FSQRT chain (1024 down to ~1)"
    .author "bobrossrtx"
    .category "FPU/SIMD"
    .tag "benchmark"
    .tag "fpu"
    .tag "fsqrt"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    FINIT
    FILD 1024
    LOAD_IMM ECX, 8
fsqrt_loop:
    FSQRT
    DEC ECX
    JNZ fsqrt_loop
    FISTP 2070

    ; 1024 -> 32 -> 5.66 -> 2.38 -> 1.54 -> 1.24 -> 1.11 -> 1.06 -> 1.03
    ; FISTP truncates to 1
    .assert_reg ECX, 0
    .assert_mem 2070, 1
    .assert_mem 2071, 0
    .assert_mem 2072, 0
    .assert_mem 2073, 0

    ; sqrt of exact square for a clean double byte check: sqrt(1024) = 32.0
    ; double 32.0 = 0x4040000000000000 -> bytes 00 00 00 00 00 00 40 40
    FINIT
    FILD 1024
    FSQRT
    FST 2074
    .assert_mem 2074, 0
    .assert_mem 2075, 0
    .assert_mem 2076, 0
    .assert_mem 2077, 0
    .assert_mem 2078, 0
    .assert_mem 2079, 0
    .assert_mem 2080, 64
    .assert_mem 2081, 64
}

.test "bench_simd_addps_loop" {
    .description "Benchmark: packed-single ADDPS accumulation loop over XMM"
    .author "bobrossrtx"
    .category "FPU/SIMD"
    .tag "benchmark"
    .tag "simd"
    .tag "addps"
    .tag "xmm"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    ; XMM0 = [1.0, 2.0, 3.0, 4.0], XMM1 = [10.0, 10.0, 10.0, 10.0]
    LOAD_IMM64 XMM0,      0x400000003F800000
    LOAD_IMM64 XMM0_HIGH, 0x4080000040400000
    LOAD_IMM64 XMM1,      0x4120000041200000
    LOAD_IMM64 XMM1_HIGH, 0x4120000041200000

    LOAD_IMM ECX, 50
simd_add_loop:
    ADDPS XMM0, XMM1
    DEC ECX
    JNZ simd_add_loop

    ; [501, 502, 503, 504] as packed floats
    ; 501.0f=0x43FA8000, 502.0f=0x43FB0000, 503.0f=0x43FB8000, 504.0f=0x43FC0000
    .assert_reg XMM0,      0x43FB000043FA8000
    .assert_reg XMM0_HIGH, 0x43FC000043FB8000
    .assert_reg ECX, 0
}

.test "bench_simd_mulps_dot" {
    .description "Benchmark: MULPS pipeline emulating a 4-lane scaling kernel"
    .author "bobrossrtx"
    .category "FPU/SIMD"
    .tag "benchmark"
    .tag "simd"
    .tag "mulps"
    .tag "dot-product"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    ; lanes = [1,2,3,4]; multiply by [2,2,2,2] ten times => lane *= 1024
    LOAD_IMM64 XMM0,      0x400000003F800000
    LOAD_IMM64 XMM0_HIGH, 0x4080000040400000
    LOAD_IMM64 XMM2,      0x4000000040000000
    LOAD_IMM64 XMM2_HIGH, 0x4000000040000000

    LOAD_IMM ECX, 10
simd_mul_loop:
    MULPS XMM0, XMM2
    DEC ECX
    JNZ simd_mul_loop

    ; [1024.0, 2048.0, 3072.0, 4096.0]
    ; 1024.0f=0x44800000, 2048.0f=0x45000000, 3072.0f=0x45400000, 4096.0f=0x45800000
    .assert_reg XMM0,      0x4500000044800000
    .assert_reg XMM0_HIGH, 0x4580000045400000

    ; dot-product reduction of [1,2,3,4]*[5,6,7,8] = 70 via VDOT
    LOAD_IMM R0, 1
    LOAD_IMM R1, 2
    LOAD_IMM R2, 3
    LOAD_IMM R3, 4
    LOAD_IMM R4, 5
    LOAD_IMM R5, 6
    LOAD_IMM R6, 7
    LOAD_IMM R7, 8
    VDOT
    .assert_reg R0, 70
}

.test "bench_simd_cmpps_mask" {
    .description "Benchmark: CMPPS compare-mask pattern loop"
    .author "bobrossrtx"
    .category "FPU/SIMD"
    .tag "benchmark"
    .tag "simd"
    .tag "cmpps"
    .tag "mask"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "instructions"
    .maxsteps 500000

    ; XMM3 = [3.0, 2.0, 0.0, 0.0], XMM4 = [2.0, 2.0, 0.0, 0.0]
    LOAD_IMM64 XMM3,      0x4000000040400000
    LOAD_IMM64 XMM3_HIGH, 0
    LOAD_IMM64 XMM4,      0x4000000040000000
    LOAD_IMM64 XMM4_HIGH, 0

    LOAD_IMM ECX, 60
    LOAD_IMM EBP, 0
    LOAD_IMM EDI, 0
simd_cmp_loop:
    ; copy XMM3 into XMM5, compare EQ against XMM4 (overwrite mask each round)
    MOVAPS XMM5, XMM3
    CMPPS XMM5, XMM4, 0
    CMP EBP, EDI
    INC EBP
    DEC ECX
    JNZ simd_cmp_loop

    ; EQ([3,2,0,0],[2,2,0,0]) = [false,true,true,true]
    ; low  = (lane1 << 32) | lane0 = 0xFFFFFFFF00000000
    ; high = (lane3 << 32) | lane2 = 0xFFFFFFFFFFFFFFFF
    .assert_reg XMM5, 0xFFFFFFFF00000000
    .assert_reg XMM5_HIGH, -1
    .assert_reg EBP, 60
    .assert_reg ECX, 0
}

.test "bench_simd_sqrtps" {
    .description "Benchmark: SQRTPS on a 4-lane vector repeatedly restored from XMM7"
    .author "bobrossrtx"
    .category "FPU/SIMD"
    .tag "benchmark"
    .tag "simd"
    .tag "sqrtps"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    ; XMM7 = [4.0, 16.0, 64.0, 256.0]
    LOAD_IMM64 XMM7,      0x4180000040800000
    LOAD_IMM64 XMM7_HIGH, 0x4380000042800000

    LOAD_IMM ECX, 30
simd_sqrt_loop:
    ; restore operand and sqrt into XMM0
    MOVAPS XMM0, XMM7
    SQRTPS XMM0, XMM0
    DEC ECX
    JNZ simd_sqrt_loop

    ; final verify: sqrt([4,16,64,256]) = [2,4,8,16]
    ; 2.0f=0x40000000, 4.0f=0x40800000, 8.0f=0x41000000, 16.0f=0x41800000
    .assert_reg XMM0,      0x4080000040000000
    .assert_reg XMM0_HIGH, 0x4180000041000000
    .assert_reg XMM7,      0x4180000040800000
    .assert_reg XMM7_HIGH, 0x4380000042800000
    .assert_reg ECX, 0
}
