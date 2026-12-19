; ==========================================
; DASM Stage 2 Operations (x64 64-bit)
; ==========================================
; The four routable mnemonics that previously had no assembler encoder:
;   PUSH_ARG R / POP_ARG R  -- 0x1C/0x1D reg; standalone context pushes
;                               and pops 32-bit values on the VM stack
;   WIDE                    -- 0xDF 1-byte prefix: the next LOAD/STORE
;                               accesses a 4-byte little-endian dword
;   LEA_RODATA R, imm32     -- 0xDE reg imm32; the VM zeroes the register
;                               (rodata exists only in native images)
;
; Expected Output: Stage 2 ops: all verified ops passed

.data
.org 0x50
msg: DB "Stage 2 ops: all verified ops passed", 10, 0
buf: RESB 8

.text
.org 0x280

_start:
    ; PUSH_ARG/POP_ARG: standalone pop context (no CALL frame)
    LOAD_IMM R0, 7
    PUSH_ARG R0
    LOAD_IMM R1, 0
    POP_ARG R1
    LOAD_IMM R2, 7
    CMP R1, R2
    JNZ fail

    ; LEA_RODATA: VM contract is reg = 0, skip
    LEA_RODATA R3, 4
    LOAD_IMM R4, 0
    CMP R3, R4
    JNZ fail

    ; WIDE: dword store + load roundtrip through buf
    LOAD_IMM R5, 0x12345678
    WIDE
    STORE R5, buf
    WIDE
    LOAD R6, buf
    CMP R6, R5
    JNZ fail
    ; without the prefix the same address reads one byte (0x78)
    LOAD R7, buf
    LOAD_IMM R8, 0x78
    CMP R7, R8
    JNZ fail

    LOAD_IMM RAX, msg
    OUTSTR RAX, 1
    HALT

fail:
    HALT
