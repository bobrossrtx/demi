.text
; str.asm — string helpers over NUL-terminated VM-space strings


; str.len(s_vm) -> length in bytes
.global text_str_len
.function text_str_len
text_str_len:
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

; str.cmp(a_vm, b_vm) -> 0 if equal, <0 if a<b, >0 if a>b
.global text_str_cmp
.function text_str_cmp
text_str_cmp:
    ADD RDI, R15
    ADD RSI, R15
    XOR RCX, RCX
str_cmp_loop:
    MOVZX R8D, byte [RDI+RCX]
    MOVZX R9D, byte [RSI+RCX]
    CMP R8D, R9D
    JNE str_cmp_diff
    TEST R8D, R8D           ; both zero → equal terminators
    JE str_cmp_equal
    INC RCX
    JMP str_cmp_loop
str_cmp_diff:
    MOV RAX, R8
    SUB RAX, R9             ; byte difference (unsigned, sign in RAX)
    RET
str_cmp_equal:
    XOR EAX, EAX
    RET

; str.eq(a_vm, b_vm) -> 1 if equal, 0 otherwise
.global text_str_eq
.function text_str_eq
text_str_eq:
    CALL text_str_cmp            ; RDI/RSI already the VM args
    TEST EAX, EAX
    JNE str_eq_no
    MOV EAX, 1
    RET
str_eq_no:
    XOR EAX, EAX
    RET

; str.copy(dst_vm, src_vm) -> dst_vm (copies src including the NUL)
.global text_str_copy
.function text_str_copy
text_str_copy:
    MOV R8, RDI             ; remember dst (VM address)
    ADD RDI, R15
    ADD RSI, R15
str_copy_loop:
    MOVZX EAX, byte [RSI]   ; zero-extend — upper bits must be clean
    MOV byte [RDI], AL
    INC RDI
    INC RSI
    TEST EAX, EAX
    JNZ str_copy_loop
    MOV RAX, R8
    RET

; str.concat(dst_vm, a_vm, b_vm) -> dst_vm
; dst must have room for len(a)+len(b)+1 bytes.
.global text_str_concat
.function text_str_concat
text_str_concat:
    MOV R8, RDI             ; dst (VM)
    ADD RDI, R15            ; dst host
    MOV R9, RSI
    ADD R9, R15             ; a host
    MOV R10, RDX
    ADD R10, R15            ; b host
    XOR RCX, RCX
str_concat_a:
    MOVZX EAX, byte [R9+RCX]
    MOV byte [RDI+RCX], AL
    TEST EAX, EAX
    JE str_concat_b_start
    INC RCX
    JMP str_concat_a
str_concat_b_start:
    XOR RDX, RDX            ; b index (the NUL slot is overwritten by b)
str_concat_b:
    MOVZX EAX, byte [R10+RDX]
    MOV byte [RDI+RCX], AL
    TEST EAX, EAX
    JE str_concat_done
    INC RCX
    INC RDX
    JMP str_concat_b
str_concat_done:
    MOV RAX, R8
    RET

; str.char_at(s_vm, i) -> the i-th byte (0 when out of range)
.global text_str_char_at
.function text_str_char_at
text_str_char_at:
    MOV R8, RDI
    ADD R8, R15
    XOR RAX, RAX
    CMP RSI, 0
    JL str_char_at_done
str_char_at_scan:
    CMP byte [R8+RSI], 0
    JE str_char_at_done
    MOVZX EAX, byte [R8+RSI]
    RET
str_char_at_done:
    XOR EAX, EAX
    RET

; str.to_int(s_vm) -> signed 64-bit parsed value (0 when the first
; character after an optional sign is not a digit). Handles '-' / '+'.
.global text_str_to_int
.function text_str_to_int
text_str_to_int:
    ADD RDI, R15
    XOR RAX, RAX            ; accumulator
    XOR R8, R8              ; negative flag
    XOR RCX, RCX            ; index
    MOV AL, byte [RDI]
    CMP AL, 45   ; '-'
    JNE str_to_int_plus
    MOV R8, 1
    INC RCX
    JMP str_to_int_init
str_to_int_plus:
    CMP AL, 43   ; '+'
    JNE str_to_int_init
    INC RCX
str_to_int_init:
    XOR EAX, EAX             ; clear the sign-check leftover ONCE
str_to_int_digits:
    MOVZX RDX, byte [RDI+RCX]   ; load without clobbering the accumulator
    CMP RDX, 48  ; '0'
    JL str_to_int_done
    CMP RDX, 57  ; '9'
    JG str_to_int_done
    IMUL RAX, RAX, 10
    SUB RDX, 48  ; '0'
    ADD RAX, RDX
    INC RCX
    JMP str_to_int_digits
str_to_int_done:
    TEST R8, R8
    JZ str_to_int_ret
    NEG RAX
str_to_int_ret:
    RET

; === net.socket exports live in net.asm ===
