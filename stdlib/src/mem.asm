.text
; mem.asm — block memory operations over VM-space addresses


; mem.copy(dst_vm, src_vm, n) -> dst_vm
.global mem_copy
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
