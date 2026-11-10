; ========================================
; Test: .p2align directive
; Verifies power-of-2 alignment with fill
; Layout: 0x100=0x01, 0x101-0x10F=0xCC padding,
;         0x110=0xAA (aligned to 2^4=16)
; ========================================
.test "p2align_directive" {
    .description "Tests .p2align alignment"
    .category "Directives"

.section .data
.org 0x100
DB 0x01                  ; one byte at 0x100
.p2align 4, 0xCC         ; align to 2^4=16, fill with 0xCC
aligned: DB 0xAA         ; should be at 0x110 (aligned to 16)

.section .text
.global _start
_start:
    HALT

    ; one data byte at 0x100
    .assert_mem 0x100, 0x01
    ; padding bytes 0x101-0x10F are 0xCC
    .assert_mem 0x101, 0xCC
    .assert_mem 0x10F, 0xCC
    ; aligned marker at 0x110
    .assert_mem 0x110, 0xAA
}
