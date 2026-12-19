; ==========================================
; FPU Constant Loads (x64 64-bit)
; ==========================================
; Float literals (FLD/FADD <float>) and the constant mnemonics
; FLDZ/FLD1/FLDPI, which lower to the FLD-imm64 encoding.
;
; The fractional cases pin FISTP truncation parity: the VM converts
; with C-cast semantics, and the native x87 path switches the control
; word to truncate around the store (round-to-nearest would differ).
;
; Expected Output: FPU constants: all verified ops passed

.data
.org 0x50
msg: DB "FPU constants: all verified ops passed", 10, 0

.org 0x200
; LOAD reg, label is a 64-bit load while FISTP stores 32 bits: 8-byte
; buffers keep the upper half zero so LOAD returns the stored integer.
val1: RESB 8
val2: RESB 8

.text
.org 0x280

_start:
    FINIT

    ; Float literals: 3.5 + 2.5 = 6
    FLD 3.5
    FADD 2.5
    FISTP val1
    LOAD RAX, val1
    LOAD_IMM RBX, 6
    CMP RAX, RBX
    JNZ fail

    ; Truncation: 1.25 + 1.25 = 2.5 -> FISTP must store 2 (not 3)
    FLD 1.25
    FADD 1.25
    FISTP val1
    LOAD RAX, val1
    LOAD_IMM RBX, 2
    CMP RAX, RBX
    JNZ fail

    ; FLDPI: pi*1e6 = 3141592.65 -> 3141592 truncated; loading the
    ; stored integer back and subtracting the expected value leaves 0
    ; only if the store truncated (rounding would leave 1).
    FLDPI
    FMUL 1000000
    FISTP val2
    FILD val2
    FSUB 3141592
    FISTP val1
    LOAD RAX, val1
    LOAD_IMM RBX, 0
    CMP RAX, RBX
    JNZ fail

    ; FLDZ / FLD1
    FLDZ
    FISTP val1
    LOAD RAX, val1
    LOAD_IMM RBX, 0
    CMP RAX, RBX
    JNZ fail

    FLD1
    FISTP val1
    LOAD RAX, val1
    LOAD_IMM RBX, 1
    CMP RAX, RBX
    JNZ fail

    LOAD_IMM RAX, msg
    OUTSTR RAX, 1
    HALT

fail:
    HALT
