; ==========================================
; NOT64 Opcode Test Suite
; Regression tests: dispatch_opcode's `case Opcode::NOT64`
; was accidentally reduced to a no-op (empty break) — the
; inlined dispatcher still worked, masking the bug in unit
; tests. These tests exercise the assembly-mode dispatch path.
; ==========================================

.test "not64 basic bitwise complement" {
    .description "Tests NOT64 inverts all 64 bits of a register"
    .author "DemiEngine Team"
    .category "64-bit Operations"
    .tag "not64"
    .tag "bitwise"
    .tag "regression"

    LOAD_IMM64 RAX, 0x00000000FFFFFFFF
    NOT64 RAX

    .assert_reg RAX, 0xFFFFFFFF00000000
}

.test "not64 of zero is all ones" {
    .description "Tests NOT64 of 0 produces 0xFFFFFFFFFFFFFFFF"
    .author "DemiEngine Team"
    .category "64-bit Operations"
    .tag "not64"
    .tag "zero"
    .tag "regression"

    LOAD_IMM64 RBX, 0
    NOT64 RBX

    .assert_reg RBX, 0xFFFFFFFFFFFFFFFF
}

.test "not64 double negation identity" {
    .description "Tests NOT64 NOT64 restores the original value"
    .author "DemiEngine Team"
    .category "64-bit Operations"
    .tag "not64"
    .tag "idempotent"
    .tag "regression"

    LOAD_IMM64 RCX, 0x0F0F0F0F0F0F0F0F
    NOT64 RCX
    NOT64 RCX

    .assert_reg RCX, 0x0F0F0F0F0F0F0F0F
}

.test "not64 high bits only" {
    .description "Tests NOT64 flips the upper 32 bits while clearing the lower 32"
    .author "DemiEngine Team"
    .category "64-bit Operations"
    .tag "not64"
    .tag "high-bits"
    .tag "regression"

    LOAD_IMM64 RDX, 0xFFFFFFFF00000000
    NOT64 RDX

    .assert_reg RDX, 0x00000000FFFFFFFF
}

.test "not64 extended register" {
    .description "Tests NOT64 on extended register R9"
    .author "DemiEngine Team"
    .category "64-bit Operations"
    .tag "not64"
    .tag "extended-registers"
    .tag "regression"

    LOAD_IMM64 R9, 0x0F0F
    NOT64 R9

    .assert_reg R9, 0xFFFFFFFFFFFFF0F0
}
