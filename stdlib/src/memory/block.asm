.text
; mem.asm — block memory operations over VM-space addresses


; mem.copy(dst_vm, src_vm, n) -> dst_vm
.global memory_block_copy
memory_block_copy:
    MOV R8, RDI
    ADD RDI, R15
    ADD RSI, R15
    XOR RCX, RCX
mem_copy_loop:
    CMP RCX, RDX
    JGE mem_copy_done
    MOV R9B, byte [RSI+RCX]
    MOV byte [RDI+RCX], R9B
    INC RCX
    JMP mem_copy_loop
mem_copy_done:
    MOV RAX, R8
    RET

; mem.zero(addr_vm, n)
.global memory_block_zero
memory_block_zero:
    ADD RDI, R15
    XOR RCX, RCX
    XOR RAX, RAX
mem_zero_loop:
    CMP RCX, RSI
    JGE mem_zero_done
    MOV byte [RDI+RCX], AL
    INC RCX
    JMP mem_zero_loop
mem_zero_done:
    XOR EAX, EAX
    RET

; mem.set(addr_vm, val, n) — fill n bytes with the low byte of val
.global memory_block_set
memory_block_set:
    ADD RDI, R15
    MOV R9, RSI
    AND R9, 0xFF             ; the fill byte (low byte of val)
    XOR RCX, RCX
mem_set_loop:
    CMP RCX, RDX
    JGE mem_set_done
    MOV byte [RDI+RCX], R9B
    INC RCX
    JMP mem_set_loop
mem_set_done:
    XOR EAX, EAX
    RET

; mem.compare(a_vm, b_vm, n) -> 0 equal, <0 a<b, >0 a>b (unsigned bytes)
.global memory_block_compare
memory_block_compare:
    ADD RDI, R15
    ADD RSI, R15
    XOR RCX, RCX
mem_compare_loop:
    CMP RCX, RDX
    JGE mem_compare_equal
    MOVZX R8D, byte [RDI+RCX]
    MOVZX R9D, byte [RSI+RCX]
    CMP R8D, R9D
    JNE mem_compare_diff
    INC RCX
    JMP mem_compare_loop
mem_compare_diff:
    MOV RAX, R8
    SUB RAX, R9
    RET
mem_compare_equal:
    XOR EAX, EAX
    RET

; mem.block.find_byte(buf_vm, n, byte) -> first index or -1
.global memory_block_find_byte
memory_block_find_byte:
    ADD RDI, R15
    XOR RCX, RCX
mem_find_loop:
    CMP RCX, RSI
    JGE mem_find_notfound
    MOVZX EAX, byte [RDI+RCX]
    CMP EAX, EDX
    JE mem_find_found
    INC RCX
    JMP mem_find_loop
mem_find_found:
    MOV RAX, RCX
    RET
mem_find_notfound:
    MOV EAX, 0xFFFFFFFF
    RET

; mem.block.move(dst_vm, src_vm, n) — overlap-safe copy
.global memory_block_move
memory_block_move:
    ADD RDI, R15
    ADD RSI, R15
    CMP RDI, RSI
    JBE mem_move_fwd
    MOV RCX, RDX
mem_move_back_loop:
    TEST RCX, RCX
    JZ mem_move_done
    DEC RCX
    MOV AL, byte [RSI+RCX]
    MOV byte [RDI+RCX], AL
    JMP mem_move_back_loop
mem_move_fwd:
    XOR RCX, RCX
mem_move_fwd_loop:
    CMP RCX, RDX
    JGE mem_move_done
    MOV AL, byte [RSI+RCX]
    MOV byte [RDI+RCX], AL
    INC RCX
    JMP mem_move_fwd_loop
mem_move_done:
    MOV RAX, RDI
    RET

; mem.block.read_u32(addr_vm) -> the 32-bit value at addr_vm
.global memory_block_read_u32
memory_block_read_u32:
    ADD RDI, R15
    MOV EAX, [RDI]
    RET

; mem.block.write_u32(addr_vm, val) — store a 32-bit value
.global memory_block_write_u32
memory_block_write_u32:
    ADD RDI, R15
    MOV [RDI], ESI
    RET

; mem.block.read_u8(addr_vm) -> the byte at addr_vm (zero-extended)
.global memory_block_read_u8
memory_block_read_u8:
    ADD RDI, R15
    MOVZX EAX, byte [RDI]
    RET

; mem.block.write_u8(addr_vm, val) — store the low byte
.global memory_block_write_u8
memory_block_write_u8:
    ADD RDI, R15
    MOV EAX, ESI
    MOV [RDI], AL
    RET

; block.read_u64(addr_vm) -> the 64-bit value at addr (two mem32 reads).
.global memory_block_read_u64
memory_block_read_u64:
    ADD RDI, R15
    MOV RAX, [RDI]
    RET

; block.write_u64(addr_vm, val) -> addr_vm (a 64-bit store).
.global memory_block_write_u64
memory_block_write_u64:
    MOV R8, RDI
    ADD RDI, R15
    MOV [RDI], RSI
    MOV RAX, R8
    RET
