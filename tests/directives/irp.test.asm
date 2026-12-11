; ========================================
; Test: .irp / .irpc directives (parameterized repeat)
; .irp param, v1, v2, ...  — expands body once per value
; .irpc param, "chars"     — expands body once per character
; Data layout: 0x100-0x102 = 0x10 0x20 0x30 (.irp)
;              0x103-0x105 = 'A' 'B' 'C'   (.irpc, quoted)
; ========================================
.test "irp_directive" {
    .description "Tests .irp parameter substitution"
    .category "Directives"

.section .data
.org 0x100
.irp val, 0x10, 0x20, 0x30
    DB \val
.endr

.irpc ch, "ABC"
    DB '\ch'
.endr

.section .text
.global _start
_start:
    HALT

    ; .irp expansion: three DB bytes
    .assert_mem 0x100, 0x10
    .assert_mem 0x101, 0x20
    .assert_mem 0x102, 0x30
    ; .irpc expansion: 'A' 'B' 'C'
    .assert_mem 0x103, 65
    .assert_mem 0x104, 66
    .assert_mem 0x105, 67
}
