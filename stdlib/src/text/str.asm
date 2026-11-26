.text
; str.asm — string helpers over NUL-terminated VM-space strings


; str.len(s_vm) -> length in bytes
.global text_str_len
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
text_str_eq:
    ADD RDI, R15
    ADD RSI, R15
    XOR RCX, RCX
text_str_eq_loop:
    MOVZX EAX, byte [RDI+RCX]
    MOVZX EDX, byte [RSI+RCX]
    CMP EAX, EDX
    JNE text_str_eq_no
    TEST EAX, EAX
    JZ text_str_eq_yes
    INC RCX
    JMP text_str_eq_loop
text_str_eq_yes:
    MOV EAX, 1
    RET
text_str_eq_no:
    XOR EAX, EAX
    RET

; str.copy(dst_vm, src_vm) -> dst_vm (copies src including the NUL)
.global text_str_copy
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

; str.index_of(s_vm, needle_vm) -> first index or -1
.global text_str_index_of
text_str_index_of:
    ADD RDI, R15
    ADD RSI, R15
    XOR RCX, RCX
text_index_outer:
    MOVZX EAX, byte [RDI+RCX]
    TEST EAX, EAX
    JZ text_index_notfound
    XOR R8, R8
text_index_inner:
    MOVZX EDX, byte [RSI+R8]
    TEST EDX, EDX
    JZ text_index_found
    MOV R9, RCX
    ADD R9, R8
    MOVZX R9D, byte [RDI+R9]
    CMP R9D, EDX
    JNE text_index_next
    INC R8
    JMP text_index_inner
text_index_next:
    INC RCX
    JMP text_index_outer
text_index_found:
    MOV RAX, RCX
    RET
text_index_notfound:
    MOV EAX, 0xFFFFFFFF
    RET

; str.starts_with(s_vm, prefix_vm) -> 1/0
.global text_str_starts_with
text_str_starts_with:
    ADD RDI, R15
    ADD RSI, R15
    XOR RCX, RCX
text_starts_loop:
    MOVZX EAX, byte [RSI+RCX]
    TEST EAX, EAX
    JZ text_starts_yes
    MOVZX EDX, byte [RDI+RCX]
    CMP EAX, EDX
    JNE text_starts_no
    INC RCX
    JMP text_starts_loop
text_starts_yes:
    MOV EAX, 1
    RET
text_starts_no:
    XOR EAX, EAX
    RET

; str.ends_with(s_vm, suffix_vm) -> 1/0
.global text_str_ends_with
text_str_ends_with:
    ADD RDI, R15
    ADD RSI, R15
    XOR R8, R8
text_ends_ls:
    CMP byte [RDI+R8], 0
    JE text_ends_le
    INC R8
    JMP text_ends_ls
text_ends_le:
    XOR R9, R9
text_ends_lp:
    CMP byte [RSI+R9], 0
    JE text_ends_cmp
    INC R9
    JMP text_ends_lp
text_ends_cmp:
    CMP R9, R8
    JA text_ends_no
    MOV RCX, R8
    SUB RCX, R9
    XOR RDX, RDX
text_ends_loop:
    CMP RDX, R9
    JGE text_ends_yes
    MOVZX EAX, byte [RDI+RCX]
    MOVZX R8D, byte [RSI+RDX]
    CMP EAX, R8D
    JNE text_ends_no
    INC RCX
    INC RDX
    JMP text_ends_loop
text_ends_yes:
    MOV EAX, 1
    RET
text_ends_no:
    XOR EAX, EAX
    RET

; str.to_upper(dst_vm, src_vm) -> dst (ASCII only)
.global text_str_to_upper
text_str_to_upper:
    MOV R8, RDI
    ADD RDI, R15
    ADD RSI, R15
text_upper_loop:
    MOVZX EAX, byte [RSI]
    CMP EAX, 97
    JL text_upper_keep
    CMP EAX, 122
    JG text_upper_keep
    SUB EAX, 32
text_upper_keep:
    MOV byte [RDI], AL
    TEST AL, AL
    JZ text_upper_done
    INC RDI
    INC RSI
    JMP text_upper_loop
text_upper_done:
    MOV RAX, R8
    RET

; str.to_lower(dst_vm, src_vm) -> dst (ASCII only)
.global text_str_to_lower
text_str_to_lower:
    MOV R8, RDI
    ADD RDI, R15
    ADD RSI, R15
text_lower_loop:
    MOVZX EAX, byte [RSI]
    CMP EAX, 65
    JL text_lower_keep
    CMP EAX, 90
    JG text_lower_keep
    ADD EAX, 32
text_lower_keep:
    MOV byte [RDI], AL
    TEST AL, AL
    JZ text_lower_done
    INC RDI
    INC RSI
    JMP text_lower_loop
text_lower_done:
    MOV RAX, R8
    RET

; str.reverse(dst_vm, src_vm) -> dst
.global text_str_reverse
text_str_reverse:
    MOV R8, RDI
    ADD RDI, R15
    ADD RSI, R15
    XOR RCX, RCX
text_rev_len:
    CMP byte [RSI+RCX], 0
    JE text_rev_copy
    INC RCX
    JMP text_rev_len
text_rev_copy:
    XOR RDX, RDX
text_rev_loop:
    TEST RCX, RCX
    JZ text_rev_done
    DEC RCX
    MOV AL, byte [RSI+RCX]
    MOV byte [RDI+RDX], AL
    INC RDX
    JMP text_rev_loop
text_rev_done:
    MOV byte [RDI+RDX], 0
    MOV RAX, R8
    RET

; str.substring(dst_vm, src_vm, start, n) -> dst (bounded)
.global text_str_substring
text_str_substring:
    MOV R8, RDI
    ADD RDI, R15
    ADD RSI, R15
    TEST RCX, RCX
    JL text_sub_empty
text_sub_len:
    CMP byte [RSI+RCX], 0
    JE text_sub_zero_n
    INC RCX
    JMP text_sub_len
text_sub_zero_n:
    CMP RDX, RCX
    JLE text_sub_copy
    MOV RDX, RCX
text_sub_copy:
    XOR R9, R9
text_sub_loop:
    CMP R9, RDX
    JGE text_sub_done
    MOV AL, byte [RSI+RCX]
    MOV byte [RDI+R9], AL
    INC R9
    INC RCX
    JMP text_sub_loop
text_sub_done:
    MOV byte [RDI+R9], 0
    MOV RAX, R8
    RET
text_sub_empty:
    MOV byte [RDI], 0
    MOV RAX, R8
    RET

; str.from_int(n_vm_in_rdi, buf_vm_in_rsi) -> buf_vm. The header
; declares from_int(n, dst): rdi = the integer, rsi = the buffer.
; Writes the signed decimal representation of n (including '-') followed
; by a NUL into buf. Room for 12 bytes required (10 digits, sign, NUL;
; INT32_MIN fits).
.global text_str_from_int
text_str_from_int:
    MOV R8, RSI             ; keep buf's VM value for the return
    ADD RSI, R15            ; host pointer
    MOV RAX, RDI
    ; sign-extend the 32-bit i32 argument: bit 31 is the sign
    SHL RAX, 32
    SAR RAX, 32
    XOR R9, R9              ; negative flag
    TEST RAX, RAX
    JNS text_fi_abs
    MOV R9, 1
    NEG RAX
text_fi_abs:
    ; build digits right to left from buf+11, then shift left
    LEA RCX, [RSI+11]
    MOV byte [RCX], 0       ; NUL terminator
    MOV R10, 10
text_fi_digits:
    XOR EDX, EDX
    DIV R10                 ; RAX = quotient, RDX = remainder
    ADD DL, 48              ; '0'
    DEC RCX
    MOV [RCX], DL
    TEST RAX, RAX
    JNZ text_fi_digits
    TEST R9, R9
    JZ text_fi_ret
    DEC RCX
    MOV byte [RCX], 45      ; '-'
text_fi_ret:
    ; copy from the first digit down to the NUL into the buffer start
    XOR R10, R10            ; write index
text_fi_copy:
    MOV AL, [RCX]
    MOV [RSI+R10], AL
    TEST AL, AL
    JZ text_fi_done
    INC R10
    INC RCX
    JMP text_fi_copy
text_fi_done:
    MOV RAX, R8
    RET
