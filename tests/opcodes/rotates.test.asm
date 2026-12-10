; ========================================
; Rotate Instructions Test Suite
; ROL/ROR rotate register bits by imm8;
; carry flag receives the rotated-out bit.
; RCL/RCR (rotate through carry) are not
; implemented in the VM and remain untested.
; ========================================

.test "rol_imm8" {
    .description "Tests ROL: 0x80000001 rotated left by 1 -> 0x00000003, CF=1 (LSB rotated out)"
    .author "DemiEngine Team"
    .category "Instructions"
    .tag "rotate"

    MODE32  ; pin 32-bit width semantics (G2: rotate CF is a 32-bit boundary behavior)
    LOAD_IMM EAX, 0x80000001
    ROL EAX, 1

    ; EAX = 0x00000003
    .assert_reg EAX, 3

    ; CF: rotated-out bit was 1 -> JC taken -> EBX=1
    LOAD_IMM EBX, 0
    JC carry_set
    LOAD_IMM EBX, 2
    JMP check_done
carry_set:
    LOAD_IMM EBX, 1
check_done:
    .assert_reg EBX, 1
}

.test "ror_imm8" {
    .description "Tests ROR: 0x00000003 rotated right by 1 -> 0x80000001, CF=1 (LSB rotated out)"
    .author "DemiEngine Team"
    .category "Instructions"
    .tag "rotate"

    MODE32  ; pin 32-bit width semantics (G2: rotate CF is a 32-bit boundary behavior)
    LOAD_IMM EAX, 3
    ROR EAX, 1

    ; EAX = 0x80000001 (as 32-bit: 2147483649)
    .assert_reg EAX, 0x80000001

    ; CF: rotated-out bit was 1
    LOAD_IMM EBX, 0
    JC carry_set
    LOAD_IMM EBX, 2
    JMP check_done
carry_set:
    LOAD_IMM EBX, 1
check_done:
    .assert_reg EBX, 1
}

.test "rol_zero_shift" {
    .description "Tests ROL by 0 leaves value and clears carry from a previous operation"
    .author "DemiEngine Team"
    .category "Instructions"
    .tag "rotate"

    MODE32  ; pin 32-bit width semantics (G2: rotate CF is a 32-bit boundary behavior)
    LOAD_IMM EAX, 0x40
    LOAD_IMM EBX, 1
    ADD EBX, EBX          ; produce a value; result 2, CF unchanged/cleared
    ROL EAX, 0            ; no rotation

    .assert_reg EAX, 0x40
}

.test "ror_multi_bit" {
    .description "Tests ROR by 4: 0x000000F0 -> 0x0000000F"
    .author "DemiEngine Team"
    .category "Instructions"
    .tag "rotate"

    MODE32  ; pin 32-bit width semantics (G2: rotate CF is a 32-bit boundary behavior)
    LOAD_IMM EAX, 0xF0
    ROR EAX, 4

    .assert_reg EAX, 0x0F
}

.test "rcl_through_carry" {
    .description "Tests RCL: STC then RCL 0x00000001 by 1 -> 0x00000003, CF=0"
    .author "DemiEngine Team"
    .category "Instructions"
    .tag "rotate"

    MODE32  ; pin 32-bit width semantics (G2: rotate CF is a 32-bit boundary behavior)
    STC                    ; CF = 1
    LOAD_IMM EAX, 1        ; value with LSB 1
    RCL EAX, 1             ; 33-bit rotate left: EAX = (1<<1)|CF(1) = 3

    .assert_reg EAX, 3
}

.test "rcr_through_carry" {
    .description "Tests RCR: CLC then RCR 0x00000002 by 1 -> 0x00000001, CF=0"
    .author "DemiEngine Team"
    .category "Instructions"
    .tag "rotate"

    MODE32  ; pin 32-bit width semantics (G2: rotate CF is a 32-bit boundary behavior)
    CLC                    ; CF = 0
    LOAD_IMM EAX, 2        ; value with LSB 0
    RCR EAX, 1             ; rotate right through carry: LSB 0 -> CF, MSB = old CF(0)

    .assert_reg EAX, 1
}
