; ==========================================
; Unattached I/O Ports (x64 64-bit)
; ==========================================
; Pins native/VM parity for I/O on ports with no attached device:
; - OUT to an unattached port is ignored (no trap natively)
; - IN from an unattached port yields 0
; - PUSHed values are readable through VM stack addresses
; Runs identically in -A (VM) and -o (native) modes; the regression
; suite (tests/regression_x64.sh) asserts the combined output.
;
; Expected output:
;   IO-PARITY 0
; ==========================================

.org 0x100

marker:
    DB 'IO-PARITY ', 0

_start:
    LOAD_IMM RAX, marker
    OUTSTR RAX, 1

    ; OUT to unattached port 0x7F: ignored, execution continues
    LOAD_IMM RBX, 99
    OUT RBX, 0x7F

    ; IN from unattached port 0x7F: yields 0 -> '0'
    IN RAX, 0x7F
    LOAD_IMM RCX, 48
    ADD RAX, RCX

    ; Write the digit through the VM stack: PUSH + RSP-addressed buffer
    PUSH RAX
    MOV RCX, RSP
    LOAD_IMM RAX, 4
    LOAD_IMM RBX, 1
    LOAD_IMM RDX, 1
    INT 0x80
    POP RCX

    ; newline
    LOAD_IMM RAX, 10
    PUSH RAX
    MOV RCX, RSP
    LOAD_IMM RAX, 4
    LOAD_IMM RBX, 1
    LOAD_IMM RDX, 1
    INT 0x80
    POP RCX

    LOAD_IMM RAX, 1
    LOAD_IMM RBX, 0
    INT 0x80
    HALT
