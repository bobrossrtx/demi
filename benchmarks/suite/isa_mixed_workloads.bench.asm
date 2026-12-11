; Mixed Workloads Benchmark Suite
; Realistic mixed micro-kernels: string length scan, FNV-1a checksum
; over an in-memory table, a fixed sorting network on memory slots,
; 4x4 matrix multiply, pseudo-random walk with memory updates,
; run-length counting, binary search over sorted memory, an
; in-memory ring-buffer queue, a token-sum interpreter and a tiny
; byte-classification lexer.

.test "bench_strlen_scan" {
    .description "Benchmark: string length scan over memory until zero byte"
    .author "bobrossrtx"
    .category "Mixed Workloads"
    .tag "benchmark"
    .tag "string"
    .tag "scan"
    .tag "memory"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    ; 16 characters at 400..415, terminator at 416
    LOAD_IMM EAX, 65
    STORE EAX, 400
    LOAD_IMM EAX, 66
    STORE EAX, 401
    LOAD_IMM EAX, 67
    STORE EAX, 402
    LOAD_IMM EAX, 68
    STORE EAX, 403
    LOAD_IMM EAX, 69
    STORE EAX, 404
    LOAD_IMM EAX, 70
    STORE EAX, 405
    LOAD_IMM EAX, 71
    STORE EAX, 406
    LOAD_IMM EAX, 72
    STORE EAX, 407
    LOAD_IMM EAX, 73
    STORE EAX, 408
    LOAD_IMM EAX, 74
    STORE EAX, 409
    LOAD_IMM EAX, 75
    STORE EAX, 410
    LOAD_IMM EAX, 76
    STORE EAX, 411
    LOAD_IMM EAX, 77
    STORE EAX, 412
    LOAD_IMM EAX, 78
    STORE EAX, 413
    LOAD_IMM EAX, 79
    STORE EAX, 414
    LOAD_IMM EAX, 80
    STORE EAX, 415
    LOAD_IMM EAX, 0
    STORE EAX, 416

    LOAD_IMM ECX, 0
    LOAD_IMM ESI, 400
strlen_loop:
    LOAD EAX, [ESI]
    CMP EAX, 0
    JZ strlen_done
    INC ECX
    INC ESI
    JMP strlen_loop
strlen_done:
    .assert_reg ECX, 16
    .assert_reg ESI, 416
}

.test "bench_fnv_checksum" {
    .description "Benchmark: FNV-1a checksum over an 8-entry memory table"
    .author "bobrossrtx"
    .category "Mixed Workloads"
    .tag "benchmark"
    .tag "checksum"
    .tag "fnv"
    .tag "hash"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    LOAD_IMM EAX, 10
    STORE EAX, 500
    LOAD_IMM EAX, 20
    STORE EAX, 501
    LOAD_IMM EAX, 30
    STORE EAX, 502
    LOAD_IMM EAX, 40
    STORE EAX, 503
    LOAD_IMM EAX, 50
    STORE EAX, 504
    LOAD_IMM EAX, 60
    STORE EAX, 505
    LOAD_IMM EAX, 70
    STORE EAX, 506
    LOAD_IMM EAX, 80
    STORE EAX, 507

    LOAD_IMM EBP, 2166136261
    LOAD_IMM ESI, 500
    LOAD_IMM R8, 8
    LOAD_IMM EDX, 16777619
fnv_loop:
    LOAD EAX, [ESI]
    XOR EBP, EAX
    MUL EBP, EDX
    INC ESI
    DEC R8
    JNZ fnv_loop

    ; FNV-1a(10,20,30,40,50,60,70,80) with 32-bit wrap
    .assert_reg EBP, 2341112869
    .assert_reg R8, 0
    .assert_reg ESI, 508
}

.test "bench_sorting_network" {
    .description "Benchmark: fixed 4-element sorting network on memory slots"
    .author "bobrossrtx"
    .category "Mixed Workloads"
    .tag "benchmark"
    .tag "sort"
    .tag "network"
    .tag "compare-exchange"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    ; run the 5-comparator network 40 times; array is already sorted after
    ; the first pass so later passes measure the compare path itself
    LOAD_IMM ECX, 40
sort_outer:
    ; reset data: [4, 2, 3, 1] at 600..603
    LOAD_IMM EAX, 4
    STORE EAX, 600
    LOAD_IMM EAX, 2
    STORE EAX, 601
    LOAD_IMM EAX, 3
    STORE EAX, 602
    LOAD_IMM EAX, 1
    STORE EAX, 603

    ; CE(0,1)
    LOAD EAX, [600]
    LOAD EBX, [601]
    CMP EAX, EBX
    JLE skip01
    STORE EBX, 600
    STORE EAX, 601
skip01:
    ; CE(2,3)
    LOAD EAX, [602]
    LOAD EBX, [603]
    CMP EAX, EBX
    JLE skip23
    STORE EBX, 602
    STORE EAX, 603
skip23:
    ; CE(0,2)
    LOAD EAX, [600]
    LOAD EBX, [602]
    CMP EAX, EBX
    JLE skip02
    STORE EBX, 600
    STORE EAX, 602
skip02:
    ; CE(1,3)
    LOAD EAX, [601]
    LOAD EBX, [603]
    CMP EAX, EBX
    JLE skip13
    STORE EBX, 601
    STORE EAX, 603
skip13:
    ; CE(1,2)
    LOAD EAX, [601]
    LOAD EBX, [602]
    CMP EAX, EBX
    JLE skip12
    STORE EBX, 601
    STORE EAX, 602
skip12:
    DEC ECX
    JNZ sort_outer

    LOAD EAX, [600]
    LOAD EBX, [601]
    LOAD ESI, [602]
    LOAD EDX, [603]
    .assert_reg EAX, 1
    .assert_reg EBX, 2
    .assert_reg ESI, 3
    .assert_reg EDX, 4
    .assert_reg ECX, 0
}

.test "bench_matrix4_mult" {
    .description "Benchmark: 4x4 matrix multiply A*B into memory"
    .author "bobrossrtx"
    .category "Mixed Workloads"
    .tag "benchmark"
    .tag "matrix"
    .tag "multiply"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    ; A at 800..815 = [[1..4],[5..8],[9..12],[13..16]]
    LOAD_IMM EAX, 1
    STORE EAX, 800
    LOAD_IMM EAX, 2
    STORE EAX, 801
    LOAD_IMM EAX, 3
    STORE EAX, 802
    LOAD_IMM EAX, 4
    STORE EAX, 803
    LOAD_IMM EAX, 5
    STORE EAX, 804
    LOAD_IMM EAX, 6
    STORE EAX, 805
    LOAD_IMM EAX, 7
    STORE EAX, 806
    LOAD_IMM EAX, 8
    STORE EAX, 807
    LOAD_IMM EAX, 9
    STORE EAX, 808
    LOAD_IMM EAX, 10
    STORE EAX, 809
    LOAD_IMM EAX, 11
    STORE EAX, 810
    LOAD_IMM EAX, 12
    STORE EAX, 811
    LOAD_IMM EAX, 13
    STORE EAX, 812
    LOAD_IMM EAX, 14
    STORE EAX, 813
    LOAD_IMM EAX, 15
    STORE EAX, 814
    LOAD_IMM EAX, 16
    STORE EAX, 815
    ; B = diag(2,2,2,2) at 840..855
    LOAD_IMM EAX, 2
    STORE EAX, 840
    STORE EAX, 845
    STORE EAX, 850
    STORE EAX, 855

    LOAD_IMM R12, 800      ; A base
    LOAD_IMM R14, 840      ; B base
    LOAD_IMM R15, 900      ; C base
    LOAD_IMM R8, 0         ; i
    LOAD_IMM EDX, 4
mm_i:
    LOAD_IMM R9, 0         ; j
mm_j:
    LOAD_IMM R10, 0        ; k
    LOAD_IMM R11, 0        ; sum
mm_k:
    MOV EAX, R8
    MUL EAX, EDX
    ADD EAX, R10
    ADD EAX, R12
    MOV EDI, EAX
    LOAD EAX, [EDI]
    MOV R13, EAX
    MOV EAX, R10
    MUL EAX, EDX
    ADD EAX, R9
    ADD EAX, R14
    MOV EDI, EAX
    LOAD EAX, [EDI]
    MUL R13, EAX
    ADD R11, R13
    INC R10
    CMP R10, EDX
    JL mm_k
    MOV EAX, R8
    MUL EAX, EDX
    ADD EAX, R9
    ADD EAX, R15
    MOV EDI, EAX
    MOV EAX, R11
    STORE EAX, [EDI]
    INC R9
    CMP R9, EDX
    JL mm_j
    INC R8
    CMP R8, EDX
    JL mm_i

    ; C = 2*A: C[0]=2, C[6]=14, C[15]=32
    LOAD EAX, 900
    LOAD EBX, 906
    LOAD ECX, 915
    .assert_reg EAX, 2
    .assert_reg EBX, 14
    .assert_reg ECX, 32
}

.test "bench_random_walk" {
    .description "Benchmark: LCG pseudo-random walk with memory histogram updates"
    .author "bobrossrtx"
    .category "Mixed Workloads"
    .tag "benchmark"
    .tag "random"
    .tag "walk"
    .tag "memory"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    ; LCG state = state * 1103515245 + 12345 (32-bit wrap)
    ; walk: idx = state & 31 within table 1000..1031; table[idx] += 1
    LOAD_IMM R8, 1
    LOAD_IMM R9, 100
    LOAD_IMM R10, 1103515245
    LOAD_IMM R11, 12345
    LOAD_IMM R12, 31
    LOAD_IMM R13, 1000
    LOAD_IMM EAX, 0
    STORE EAX, 1032
rw_loop:
    MUL R8, R10
    ADD R8, R11
    MOV EAX, R8
    AND EAX, R12
    ADD EAX, R13
    MOV EDI, EAX
    LOAD EBX, [EDI]
    INC EBX
    STORE EBX, [EDI]
    DEC R9
    JNZ rw_loop

    ; every visit incremented some cell: histogram total = 100
    LOAD_IMM EBP, 0
    LOAD_IMM ESI, 1000
    LOAD_IMM R9, 32
rw_sum:
    LOAD EAX, [ESI]
    ADD EBP, EAX
    INC ESI
    DEC R9
    JNZ rw_sum

    .assert_reg EBP, 100
    .assert_reg R9, 0
}

.test "bench_rle_count" {
    .description "Benchmark: run-length counting over fixed data"
    .author "bobrossrtx"
    .category "Mixed Workloads"
    .tag "benchmark"
    .tag "rle"
    .tag "runs"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    ; data: 1,1,1,2,2,3,3,3,3,5 at 1100..1109 (10 values, 4 runs)
    LOAD_IMM EAX, 1
    STORE EAX, 1100
    STORE EAX, 1101
    STORE EAX, 1102
    LOAD_IMM EAX, 2
    STORE EAX, 1103
    STORE EAX, 1104
    LOAD_IMM EAX, 3
    STORE EAX, 1105
    STORE EAX, 1106
    STORE EAX, 1107
    STORE EAX, 1108
    LOAD_IMM EAX, 5
    STORE EAX, 1109

    LOAD_IMM ESI, 1100
    LOAD_IMM R8, 10
    LOAD_IMM R9, 0
    LOAD_IMM R10, 999
rle_loop:
    LOAD EAX, [ESI]
    CMP EAX, R10
    JZ rle_same
    INC R9
    MOV R10, EAX
rle_same:
    INC ESI
    DEC R8
    JNZ rle_loop

    .assert_reg R9, 4
    .assert_reg ESI, 1110
    .assert_reg R10, 5
}

.test "bench_binary_search" {
    .description "Benchmark: binary search over 16 sorted memory cells"
    .author "bobrossrtx"
    .category "Mixed Workloads"
    .tag "benchmark"
    .tag "search"
    .tag "binary"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    ; sorted array 1,3,5,...,31 at 1200..1215
    LOAD_IMM EAX, 1
    STORE EAX, 1200
    LOAD_IMM EAX, 3
    STORE EAX, 1201
    LOAD_IMM EAX, 5
    STORE EAX, 1202
    LOAD_IMM EAX, 7
    STORE EAX, 1203
    LOAD_IMM EAX, 9
    STORE EAX, 1204
    LOAD_IMM EAX, 11
    STORE EAX, 1205
    LOAD_IMM EAX, 13
    STORE EAX, 1206
    LOAD_IMM EAX, 15
    STORE EAX, 1207
    LOAD_IMM EAX, 17
    STORE EAX, 1208
    LOAD_IMM EAX, 19
    STORE EAX, 1209
    LOAD_IMM EAX, 21
    STORE EAX, 1210
    LOAD_IMM EAX, 23
    STORE EAX, 1211
    LOAD_IMM EAX, 25
    STORE EAX, 1212
    LOAD_IMM EAX, 27
    STORE EAX, 1213
    LOAD_IMM EAX, 29
    STORE EAX, 1214
    LOAD_IMM EAX, 31
    STORE EAX, 1215

    LOAD_IMM ECX, 0        ; lo
    LOAD_IMM EDX, 15       ; hi
    LOAD_IMM EBX, 23       ; target
    LOAD_IMM EDI, 0        ; found index
    LOAD_IMM EBP, 1200     ; base
bs_loop:
    CMP ECX, EDX
    JG bs_notfound
    MOV ESI, ECX
    ADD ESI, EDX
    SHR ESI, 1
    MOV R8, ESI
    ADD R8, EBP
    LOAD EAX, [R8]
    CMP EAX, EBX
    JZ bs_found
    JL bs_right
    MOV EDX, ESI
    DEC EDX
    JMP bs_loop
bs_right:
    MOV ECX, ESI
    INC ECX
    JMP bs_loop
bs_found:
    MOV EDI, ESI
    JMP bs_done
bs_notfound:
    LOAD_IMM EDI, 255
bs_done:
    ; 23 is the 12th element (index 11)
    .assert_reg EDI, 11
    .assert_reg EAX, 23
}

.test "bench_queue_wrap" {
    .description "Benchmark: in-memory ring-buffer queue with AND-mask wrap"
    .author "bobrossrtx"
    .category "Mixed Workloads"
    .tag "benchmark"
    .tag "queue"
    .tag "ring"
    .tag "wrap"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    ; 16-slot ring at 1300..1315; head/tail counters at 1400/1401
    LOAD_IMM EAX, 0
    STORE EAX, 1400
    STORE EAX, 1401
    LOAD_IMM R8, 0
    LOAD_IMM R9, 16
    LOAD_IMM R10, 15
    LOAD_IMM R11, 3
    LOAD_IMM R12, 1300
q_fill:
    MOV EAX, R8
    MUL EAX, R11
    INC EAX
    LOAD ECX, 1401
    AND ECX, R10
    ADD ECX, R12
    MOV EDI, ECX
    STORE EAX, [EDI]
    LOAD ECX, 1401
    INC ECX
    STORE ECX, 1401
    INC R8
    DEC R9
    JNZ q_fill

    LOAD_IMM EBP, 0
    LOAD_IMM R9, 16
q_drain:
    LOAD ECX, 1400
    AND ECX, R10
    ADD ECX, R12
    MOV EDI, ECX
    LOAD EAX, [EDI]
    ADD EBP, EAX
    LOAD ECX, 1400
    INC ECX
    STORE ECX, 1400
    DEC R9
    JNZ q_drain

    ; drained values 1,4,7,...,46 sum to 376
    .assert_reg EBP, 376
    .assert_reg R9, 0
}

.test "bench_token_interp" {
    .description "Benchmark: token-sum interpreter with compare-ladder dispatch"
    .author "bobrossrtx"
    .category "Mixed Workloads"
    .tag "benchmark"
    .tag "interpreter"
    .tag "dispatch"
    .tag "tokens"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "instructions"
    .maxsteps 500000

    ; program at 1500: 1,10  2,3  3,4  1,5  0  (op 1=add, 2=sub, 3=mul, 0=halt)
    LOAD_IMM EAX, 1
    STORE EAX, 1500
    LOAD_IMM EAX, 10
    STORE EAX, 1501
    LOAD_IMM EAX, 2
    STORE EAX, 1502
    LOAD_IMM EAX, 3
    STORE EAX, 1503
    LOAD_IMM EAX, 3
    STORE EAX, 1504
    LOAD_IMM EAX, 4
    STORE EAX, 1505
    LOAD_IMM EAX, 1
    STORE EAX, 1506
    LOAD_IMM EAX, 5
    STORE EAX, 1507
    LOAD_IMM EAX, 0
    STORE EAX, 1508

    LOAD_IMM ESI, 1500     ; pc
    LOAD_IMM EBP, 0        ; accumulator
interp_loop:
    MOV EDI, ESI
    LOAD ECX, [EDI]
    CMP ECX, 0
    JZ interp_done
    INC ESI
    MOV EDI, ESI
    LOAD EAX, [EDI]
    INC ESI
    LOAD_IMM EDX, 1
    CMP ECX, EDX
    JZ op_add
    LOAD_IMM EDX, 2
    CMP ECX, EDX
    JZ op_sub
    LOAD_IMM EDX, 3
    CMP ECX, EDX
    JZ op_mul
    JMP interp_loop
op_add:
    ADD EBP, EAX
    JMP interp_loop
op_sub:
    SUB EBP, EAX
    JMP interp_loop
op_mul:
    MUL EBP, EAX
    JMP interp_loop
interp_done:
    ; 0 +10 =10; -3 =7; *4 =28; +5 =33
    .assert_reg EBP, 33
    HALT
}

.test "bench_tiny_lexer" {
    .description "Benchmark: tiny lexer classifying bytes via range compares"
    .author "bobrossrtx"
    .category "Mixed Workloads"
    .tag "benchmark"
    .tag "lexer"
    .tag "classify"
    .memory 4096
    .benchmark
    .warmup 3
    .iterations 10
    .measure "time"
    .maxsteps 500000

    ; input "aZ9 _k7!P q" at 1600..1610, terminator at 1611
    LOAD_IMM EAX, 97
    STORE EAX, 1600
    LOAD_IMM EAX, 90
    STORE EAX, 1601
    LOAD_IMM EAX, 57
    STORE EAX, 1602
    LOAD_IMM EAX, 32
    STORE EAX, 1603
    LOAD_IMM EAX, 107
    STORE EAX, 1604
    LOAD_IMM EAX, 55
    STORE EAX, 1605
    LOAD_IMM EAX, 33
    STORE EAX, 1606
    LOAD_IMM EAX, 80
    STORE EAX, 1607
    LOAD_IMM EAX, 32
    STORE EAX, 1608
    LOAD_IMM EAX, 113
    STORE EAX, 1609
    LOAD_IMM EAX, 0
    STORE EAX, 1610
    LOAD_IMM EAX, 0
    STORE EAX, 1611

    LOAD_IMM ESI, 1600
    LOAD_IMM EBX, 0        ; digits
    LOAD_IMM ECX, 0        ; letters
    LOAD_IMM EDX, 0        ; spaces
    LOAD_IMM EDI, 0        ; other
lex_loop:
    LOAD EAX, [ESI]
    CMP EAX, 0
    JZ lex_done
    LOAD_IMM R8, 48
    CMP EAX, R8
    JL lex_not_digit
    LOAD_IMM R8, 57
    CMP EAX, R8
    JG lex_not_digit
    INC EBX
    JMP lex_next
lex_not_digit:
    LOAD_IMM R8, 65
    CMP EAX, R8
    JL lex_check_lower
    LOAD_IMM R8, 90
    CMP EAX, R8
    JG lex_check_lower
    INC ECX
    JMP lex_next
lex_check_lower:
    LOAD_IMM R8, 97
    CMP EAX, R8
    JL lex_check_space
    LOAD_IMM R8, 122
    CMP EAX, R8
    JG lex_check_space
    INC ECX
    JMP lex_next
lex_check_space:
    LOAD_IMM R8, 32
    CMP EAX, R8
    JZ lex_space
    INC EDI
    JMP lex_next
lex_space:
    INC EDX
lex_next:
    INC ESI
    JMP lex_loop
lex_done:
    ; a,Z,k,P,q = 5 letters; 9,7 = 2 digits; 2 spaces; ! = 1 other
    .assert_reg EBX, 2
    .assert_reg ECX, 5
    .assert_reg EDX, 2
    .assert_reg EDI, 1
}
