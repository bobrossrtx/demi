.text
; str.asm — string helpers over NUL-terminated VM-space strings


; str.len(s_vm) -> length in bytes
.global str_len
str_len:
    ADD RDI, R15            ; host pointer
    XOR RCX, RCX
str_len_loop:
    CMP byte [RDI+RCX], 0
    JE str_len_done
    INC RCX
    JMP str_len_loop
str_len_done:
    MOV RAX, RCX
    RET
