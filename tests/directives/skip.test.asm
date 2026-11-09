# Test: .skip data directive
# Verifies byte skipping with fill pattern
# Data layout: 0x100=0xAA, 0x101-0x103=0xBB (skipped, filled), 0x104=0xCC

.test "skip_directive" {
    .description "Tests .skip with and without fill byte"
    .category "Directives"

.section .data
.org 0x100
before: DB 0xAA
.skip 3, 0xBB
after: DB 0xCC

.section .text
.global _start
_start:
    HALT

    .assert_mem 0x100, 0xAA   ; before marker
    .assert_mem 0x101, 0xBB   ; skip fill byte 1
    .assert_mem 0x102, 0xBB   ; skip fill byte 2
    .assert_mem 0x103, 0xBB   ; skip fill byte 3
    .assert_mem 0x104, 0xCC   ; after marker
}
