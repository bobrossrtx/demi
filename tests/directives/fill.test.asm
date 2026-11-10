; ========================================
; Test: .fill directive
; Verifies multi-byte fill with repeat
; .fill count, size, value — size bytes per
; repeat, little-endian, value truncated to size
; ========================================
.test "fill_directive" {
    .description "Tests .fill count,size,value"
    .category "Directives"

.section .data
.org 0x100
start:  DB 0xFF
.fill 2, 4, 0xDEADBEEF   ; 2 repeats of 4-byte value
mid:    DB 0x00
.fill 3, 1, 0x42         ; 3 repeats of 1-byte value
end:    DB 0xCC

.section .text
.global _start
_start:
    HALT

    ; start marker at 0x100
    .assert_mem 0x100, 0xFF
    ; first fill: 2 repeats of 4-byte DEADBEEF at 0x101-0x108
    ; (little-endian per repeat: EF BE AD DE EF BE AD DE)
    .assert_mem 0x101, 0xEF
    .assert_mem 0x102, 0xBE
    .assert_mem 0x103, 0xAD
    .assert_mem 0x104, 0xDE
    .assert_mem 0x105, 0xEF
    .assert_mem 0x106, 0xBE
    .assert_mem 0x107, 0xAD
    .assert_mem 0x108, 0xDE
    ; mid marker at 0x109
    .assert_mem 0x109, 0x00
    ; 1-byte fills at 0x10A-0x10C
    .assert_mem 0x10A, 0x42
    .assert_mem 0x10B, 0x42
    .assert_mem 0x10C, 0x42
    ; end marker at 0x10D
    .assert_mem 0x10D, 0xCC
}
