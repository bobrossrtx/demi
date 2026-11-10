; ========================================
; Flag Manipulation Test Suite
; CLC/STC/CMC clear/set/complement carry;
; ADC adds with carry; CBW/CWD sign-extend.
; NOTE: assertions evaluate the FINAL machine
; state, so each check materializes its result
; into a distinct register.
; ========================================

.test "flag_ops_basic" {
    .description "Tests CLC/STC/CMC carry-flag manipulation"
    .author "DemiEngine Team"
    .category "Flags"
    .tag "flags"

    ; STC sets carry -> EBX = 1
    STC
    LOAD_IMM EBX, 0
    JC stc_taken
    LOAD_IMM EBX, 2
    JMP clc_check
stc_taken:
    LOAD_IMM EBX, 1
clc_check:

    ; CLC clears carry -> ESI = 2
    CLC
    LOAD_IMM ESI, 0
    JC clc_taken
    LOAD_IMM ESI, 2
    JMP cmc_check
clc_taken:
    LOAD_IMM ESI, 1
cmc_check:

    ; CMC: clear -> set -> EDI = 1
    CMC
    LOAD_IMM EDI, 0
    JC cmc1_taken
    LOAD_IMM EDI, 2
    JMP cmc2_check
cmc1_taken:
    LOAD_IMM EDI, 1
cmc2_check:

    ; CMC: set -> clear -> EBP = 2
    CMC
    LOAD_IMM EBP, 0
    JC cmc2_taken
    LOAD_IMM EBP, 2
    JMP done
cmc2_taken:
    LOAD_IMM EBP, 1
done:

    HALT

    .assert_reg EBX, 1   ; STC set carry
    .assert_reg ESI, 2   ; CLC cleared it
    .assert_reg EDI, 1   ; CMC set it again
    .assert_reg EBP, 2   ; CMC cleared it again
}

.test "adc_with_carry" {
    .description "Tests ADC: adds operands plus carry-in"
    .author "DemiEngine Team"
    .category "Flags"
    .tag "flags"

    ; carry set: ADC EAX, EBX where EAX=1, EBX=2 -> 4
    STC
    LOAD_IMM EAX, 1
    LOAD_IMM EBX, 2
    ADC EAX, EBX
    LOAD_IMM ESI, 0
    MOV ESI, EAX

    ; carry clear: ADC EAX, EBX where EAX=1, EBX=2 -> 3
    CLC
    LOAD_IMM EAX, 1
    LOAD_IMM EBX, 2
    ADC EAX, EBX
    LOAD_IMM EDI, 0
    MOV EDI, EAX

    HALT

    .assert_reg ESI, 4
    .assert_reg EDI, 3
}

.test "cbw_sign_extend" {
    .description "Tests CBW: AL sign-extended into AX"
    .author "DemiEngine Team"
    .category "Flags"
    .tag "flags"

    ; AL = 0x80 (-128) -> AX = 0xFF80
    LOAD_IMM EAX, 0x80
    CBW
    LOAD_IMM ESI, 0
    MOV ESI, EAX

    ; AL = 0x7F (+127) -> AX = 0x007F
    LOAD_IMM EAX, 0x7F
    CBW
    LOAD_IMM EDI, 0
    MOV EDI, EAX

    HALT

    .assert_reg ESI, 0xFF80
    .assert_reg EDI, 0x7F
}

.test "cwd_sign_extend" {
    .description "Tests CWD: AX sign bit spread into DX"
    .author "DemiEngine Team"
    .category "Flags"
    .tag "flags"

    ; AX = 0x8000 (negative) -> DX = 0xFFFF
    LOAD_IMM EAX, 0x8000
    CWD
    LOAD_IMM ESI, 0
    MOV ESI, EDX

    ; AX = 0x7FFF (positive) -> DX = 0x0000
    LOAD_IMM EAX, 0x7FFF
    CWD
    LOAD_IMM EDI, 0
    MOV EDI, EDX

    HALT

    .assert_reg ESI, 0xFFFF
    .assert_reg EDI, 0
}
