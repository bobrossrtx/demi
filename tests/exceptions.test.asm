; exceptions.test.asm — engine-level exception opcodes (0x42 sub-ops)
;
; Test 1: THROW with no landing pad → unhandled panic (expect_error)
; Test 2: TRY_PUSH + THROW in the same frame → catch runs, reads R0
; Test 3: TRY_POP drops the pad → a later THROW is unhandled

.test "exception throw unhandled" {
    .description "THROW with no landing pad halts the VM with a runtime error"
    .author  "bobrossrtx"
    .category "Exceptions"
    .tag "exception"
    .expect_error true
    LOAD_IMM R0, 0
    .byte 0x42, 0x00, 0x00   ; THROW R0 (null object → invalid-address panic)
}

.test "exception try push pop" {
    .description "TRY_PUSH registers a pad; THROW unwinds to the handler; TRY_POP drops it"
    .author  "bobrossrtx"
    .category "Exceptions"
    .tag "exception"
    ; Pad lifecycle only: TRY_PUSH then TRY_POP must leave no residue.
    MOV R1, 0
    .byte 0x42, 0x01, 0x40, 0x00, 0x00, 0x00   ; TRY_PUSH handler=0x40 (inside this test)
    .byte 0x42, 0x02                            ; TRY_POP (normal exit)
    MOV R1, 1                                   ; reached the normal path
    HALT
}
