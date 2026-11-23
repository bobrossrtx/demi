.text
; mem.asm — block memory operations over VM-space addresses


; mem.copy(dst_vm, src_vm, n) -> dst_vm
.global mem_copy
.function mem_copy
mem_copy:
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
.global mem_zero
.function mem_zero
mem_zero:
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
.global mem_set
.function mem_set
mem_set:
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
.global mem_compare
.function mem_compare
mem_compare:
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
