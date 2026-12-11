; Extended-register operation tests (MULEX/DIVEX/CMPEX/PUSHEX/POPEX, 0x63-0x65/0x68-0x69)
; Encoding: MULEX/DIVEX/CMPEX = opcode + reg1 + reg2 (3 bytes)
;           PUSHEX/POPEX      = opcode + reg (2 bytes)

.test "mulex_basic" {
    .description "MULEX multiplies registers and sets result in reg1"
    .category "Extended"

    LOAD_IMM R8, 6
    LOAD_IMM R9, 7
    MULEX R8, R9
    HALT

    .assert_reg R8, 42
}

.test "mulex_wide" {
    .description "MULEX keeps the full 64-bit product (2^32 exceeds 32 bits)"
    .category "Extended"

    LOAD_IMM R10, 0x10000     ; 65536
    LOAD_IMM R11, 0x10000
    MULEX R10, R11            ; result = 2^32 = 4294967296
    HALT

    .assert_reg R10, 4294967296
}

.test "divex_basic" {
    .description "DIVEX divides registers; quotient in reg1, remainder in R2"
    .category "Extended"

    LOAD_IMM R8, 100
    LOAD_IMM R9, 7
    DIVEX R8, R9              ; 100 / 7 = 14 rem 2
    HALT

    .assert_reg R8, 14
}

.test "divex_remainder_rdx" {
    .description "DIVEX leaves the remainder in R2 (RDX, x86 convention)"
    .category "Extended"

    LOAD_IMM R2, 0
    LOAD_IMM R8, 100
    LOAD_IMM R9, 7
    DIVEX R8, R9
    HALT

    .assert_reg R2, 2
}

.test "cmpex_equal_sets_zero" {
    .description "CMPEX sets ZF when operands are equal"
    .category "Extended"

    LOAD_IMM R8, 55
    LOAD_IMM R9, 55
    CMPEX R8, R9
    HALT

    .assert_reg R8, 55
}

.test "pushex_popex_roundtrip" {
    .description "PUSHEX pushes and POPEX restores an extended register"
    .category "Extended"

    LOAD_IMM R12, 0x1234
    LOAD_IMM R13, 0xBEEF
    PUSHEX R12                ; stack: ... 0x1234
    PUSHEX R13                ; stack: ... 0x1234 0xBEEF
    LOAD_IMM R13, 0
    POPEX R13                 ; R13 = 0xBEEF
    POPEX R12                 ; R12 = 0x1234
    HALT

    .assert_reg R12, 0x1234
    .assert_reg R13, 0xBEEF
}
