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

; str.trim(dst_vm, src_vm) -> dst_vm. Copies src with leading and
; trailing whitespace (space, tab, \r, \n, \v, \f) removed.
.global text_str_trim
text_str_trim:
    MOV R8, RDI             ; dst VM value for the return
    ADD RDI, R15            ; dst host
    ADD RSI, R15            ; src host
    XOR RCX, RCX            ; read index
; skip leading whitespace
text_trim_lead:
    MOVZX EAX, byte [RSI+RCX]
    TEST EAX, EAX
    JE text_trim_empty
    CMP AL, 32              ; ' '
    JE text_trim_ws
    CMP AL, 9               ; \t
    JE text_trim_ws
    CMP AL, 10              ; \n
    JE text_trim_ws
    CMP AL, 13              ; \r
    JE text_trim_ws
    CMP AL, 11              ; \v
    JE text_trim_ws
    CMP AL, 12              ; \f
    JE text_trim_ws
    JMP text_trim_find_end
text_trim_ws:
    INC RCX
    JMP text_trim_lead
; find the end (NUL), then walk back over trailing whitespace
text_trim_find_end:
    MOV R9, RCX             ; first non-ws index
text_trim_end_scan:
    MOVZX EAX, byte [RSI+RCX]
    TEST EAX, EAX
    JE text_trim_copy
    INC RCX
    JMP text_trim_end_scan
text_trim_copy:
    MOV RDX, RCX            ; NUL index
text_trim_rws:
    CMP RDX, R9
    JBE text_trim_do_copy   ; nothing but whitespace → empty
    MOVZX EAX, byte [RSI+RDX-1]
    CMP AL, 32
    JE text_trim_rws_step
    CMP AL, 9
    JE text_trim_rws_step
    CMP AL, 10
    JE text_trim_rws_step
    CMP AL, 13
    JE text_trim_rws_step
    CMP AL, 11
    JE text_trim_rws_step
    CMP AL, 12
    JE text_trim_rws_step
    JMP text_trim_do_copy
text_trim_rws_step:
    DEC RDX
    JMP text_trim_rws
text_trim_do_copy:
    XOR R10, R10            ; write index
text_trim_copy_loop:
    CMP R9, RDX
    JGE text_trim_done
    MOV AL, byte [RSI+R9]
    MOV byte [RDI+R10], AL
    INC R9
    INC R10
    JMP text_trim_copy_loop
text_trim_done:
    MOV byte [RDI+R10], 0
    MOV RAX, R8
    RET
text_trim_empty:
    MOV byte [RDI], 0
    MOV RAX, R8
    RET

; str.contains(s_vm, needle_vm) -> 1 when needle occurs in s, else 0.
; The scan is inlined (an internal CALL text_str_index_of from inside the
; shared object jumps through an unresolved PC32 relocation — the DASM
; object emitter treats same-object .global calls as external).
.global text_str_contains
text_str_contains:
    ADD RDI, R15
    ADD RSI, R15
    XOR RCX, RCX            ; outer: s index
text_contains_outer:
    MOVZX EAX, byte [RDI+RCX]
    TEST EAX, EAX
    JZ text_contains_no
    XOR R8, R8              ; needle index
text_contains_inner:
    MOVZX EDX, byte [RSI+R8]
    TEST EDX, EDX
    JZ text_contains_yes
    MOV R9, RCX
    ADD R9, R8
    MOVZX EAX, byte [RDI+R9]
    CMP EAX, EDX
    JNE text_contains_next
    INC R8
    JMP text_contains_inner
text_contains_next:
    INC RCX
    JMP text_contains_outer
text_contains_yes:
    MOV EAX, 1
    RET
text_contains_no:
    XOR EAX, EAX
    RET

; str.count(s_vm, needle_vm) -> number of (non-overlapping) occurrences
; of needle in s.
.global text_str_count
text_str_count:
    ADD RDI, R15
    ADD RSI, R15
    XOR R8, R8              ; count
    XOR RCX, RCX            ; scan index
text_count_outer:
    MOVZX EAX, byte [RDI+RCX]
    TEST EAX, EAX
    JZ text_count_done
    XOR R9, R9              ; needle index
text_count_inner:
    MOVZX EDX, byte [RSI+R9]
    TEST EDX, EDX
    JZ text_count_hit       ; consumed the whole needle
    MOV RAX, RCX
    ADD RAX, R9
    MOVZX EAX, byte [RDI+RAX]
    CMP EAX, EDX
    JNE text_count_next
    INC R9
    JMP text_count_inner
text_count_hit:
    INC R8
    MOVZX EDX, byte [RSI]   ; empty needle counts once per position guard:
    TEST EDX, EDX
    JZ text_count_done      ; empty needle → stop (avoid infinite loop)
    ADD RCX, R9             ; skip past the match
    JMP text_count_outer
text_count_next:
    INC RCX
    JMP text_count_outer
text_count_done:
    MOV RAX, R8
    RET

; str.repeat(dst_vm, src_vm, n) -> dst_vm. Concatenates n copies of src
; into dst (n <= 0 → empty string).
.global text_str_repeat
text_str_repeat:
    MOV R8, RDI             ; dst VM value
    ADD RDI, R15            ; dst host
    ADD RSI, R15            ; src host
    XOR RCX, RCX            ; src length
text_rep_srclen:
    MOVZX EAX, byte [RSI+RCX]
    TEST EAX, EAX
    JE text_rep_start
    INC RCX
    JMP text_rep_srclen
text_rep_start:
    TEST RDX, RDX
    JLE text_rep_empty
    XOR R9, R9              ; copies done
    XOR R10, R10            ; write index
text_rep_loop:
    MOV R11, RCX            ; bytes this copy
    XOR RAX, RAX            ; byte index within the copy
text_rep_inner:
    CMP RAX, R11
    JGE text_rep_copied
    MOVZX EDX, byte [RSI+RAX]
    MOV byte [RDI+R10], DL
    INC RAX
    INC R10
    JMP text_rep_inner
text_rep_copied:
    INC R9
    CMP R9, RDX
    JL text_rep_loop
    MOV byte [RDI+R10], 0
    MOV RAX, R8
    RET
text_rep_empty:
    MOV byte [RDI], 0
    MOV RAX, R8
    RET

; str.pad_left(dst_vm, src_vm, total, pad_char) -> dst_vm. Left-pads src
; with pad_char's low byte until the content length reaches total
; (no-op when src is already >= total).
.global text_str_pad_left
text_str_pad_left:
    MOV R8, RDI             ; dst VM value
    ADD RDI, R15            ; dst host
    ADD RSI, R15            ; src host
    MOV R11, RCX            ; pad byte (arg 3) — saved before RCX is reused
    XOR RCX, RCX            ; src length
text_padl_srclen:
    MOVZX EAX, byte [RSI+RCX]
    TEST EAX, EAX
    JE text_padl_have
    INC RCX
    JMP text_padl_srclen
text_padl_have:
    MOV R9, RDX             ; total
    SUB R9, RCX             ; pad count
    JLE text_padl_copy      ; already long enough
    MOV EAX, R11D           ; pad byte
    AND AL, 0xFF
    XOR R10, R10            ; pad write index
text_padl_fill:
    CMP R10, R9
    JGE text_padl_copy
    MOV byte [RDI+R10], AL
    INC R10
    JMP text_padl_fill
text_padl_copy:
    XOR R9, R9
text_padl_loop:
    MOVZX EAX, byte [RSI+R9]
    MOV byte [RDI+R10], AL
    TEST EAX, EAX
    JE text_padl_done
    INC R9
    INC R10
    JMP text_padl_loop
text_padl_done:
    MOV RAX, R8
    RET

; str.pad_right(dst_vm, src_vm, total, pad_char) -> dst_vm. Right-pads
; src with pad_char's low byte until the length reaches total.
.global text_str_pad_right
text_str_pad_right:
    MOV R8, RDI             ; dst VM value
    ADD RDI, R15            ; dst host
    ADD RSI, R15            ; src host
    MOV R11, RCX            ; pad byte (arg 3) — saved before RCX is reused
    XOR RCX, RCX            ; write index (copy src first)
text_padr_copy:
    MOVZX EAX, byte [RSI+RCX]
    MOV byte [RDI+RCX], AL
    TEST EAX, EAX
    JE text_padr_copied
    INC RCX
    JMP text_padr_copy
text_padr_copied:
    MOV R9, RDX             ; total
    SUB R9, RCX             ; pad count
    JLE text_padr_done
    MOV EAX, R11D            ; pad byte
    AND AL, 0xFF
    XOR R10, R10
text_padr_fill:
    CMP R10, R9
    JGE text_padr_done
    MOV byte [RDI+RCX], AL
    INC RCX
    INC R10
    JMP text_padr_fill
text_padr_done:
    MOV RAX, R8
    RET

; str.split(dst_slice_vm, s_vm, sep_byte) -> element count. Splits s on
; every occurrence of sep_byte (a character) into the i32 slice at dst
; (each element = a copy of the field, NUL-terminated, packed at
; [dst_slice_data + i*64] with 64-byte stride — the caller sizes the
; backing store as count*64 + 4 header bytes when known, or over-allocates).
; Empty fields between separators produce empty strings; returns the
; field count (always >= 1).
; Layout: the slice value points at the element area; fields live there,
; 64 bytes each. The slice header at -4 is written with the field count.
.global text_str_split
text_str_split:
    MOV R8, RDI             ; slice VM value (element area base)
    ADD RDI, R15            ; element area host
    ADD RSI, R15            ; s host
    MOV R10, RDX            ; sep byte
    ; pass 1: count fields
    XOR RCX, RCX            ; scan index
    MOV R9, 1               ; field count (>= 1)
text_split_count:
    MOVZX EAX, byte [RSI+RCX]
    TEST EAX, EAX
    JE text_split_have_count
    CMP AL, R10B
    JNE text_split_count_next
    INC R9
text_split_count_next:
    INC RCX
    JMP text_split_count
text_split_have_count:
    ; write the slice header (len at element_base - 4)
    MOV dword [RDI-4], R9D
    ; pass 2: copy fields, 64-byte stride
    XOR RCX, RCX            ; scan index
    XOR R11, R11            ; field index
    LEA RDX, [RDI]          ; current field host address
text_split_copy:
    MOVZX EAX, byte [RSI+RCX]
    TEST EAX, EAX
    JE text_split_last
    CMP AL, R10B
    JE text_split_next_field
    MOV [RDX], AL
    INC RDX
    INC RCX
    JMP text_split_copy
text_split_next_field:
    MOV byte [RDX], 0       ; terminate this field
    ADD RDX, 64             ; stride
    SUB RDX, RDI            ; (keep RDX absolute: recompute below)
    MOV RDX, RDI
    MOV RAX, R11
    INC RAX
    IMUL RAX, RAX, 64
    ADD RDX, RAX            ; RDX = element_base + (field+1)*64
    INC R11
    INC RCX
    JMP text_split_copy
text_split_last:
    MOV byte [RDX], 0
    MOV RAX, R9
    RET

; str.join(dst_vm, slice_vm, sep_byte) -> dst_vm. Joins the slice's
; fields (64-byte stride, per str.split) with sep_byte between them.
.global text_str_join
text_str_join:
    MOV R8, RDI             ; dst VM value
    ADD RDI, R15            ; dst host
    ADD RSI, R15            ; slice VM value → element area (host)
    MOV R10, RDX            ; sep byte
    MOV RCX, QWORD [RSI-4]  ; the DASM loads 8 bytes (no 32-bit form):
    SHL RCX, 32             ; keep only the low dword = the count. The shift
    SHR RCX, 32             ; runs on RCX: the DASM drops the REX byte for
    MOV R9, RCX             ; shifts on R8-R15 (SHL R9 encodes as SHL RCX).
    CMP R9, 0
    JG text_join_have
    MOV byte [RDI], 0
    MOV RAX, R8
    RET
text_join_have:
    XOR RCX, RCX            ; field index
    XOR RDX, RDX            ; write index
text_join_field:
    ; copy field RCX's bytes (64-byte stride)
    MOV RAX, RCX
    IMUL RAX, RAX, 64
    ADD RAX, RSI            ; field host address
    XOR R11, R11
text_join_copy:
    MOVZX R13D, byte [RAX+R11]
    TEST R13D, R13D
    JE text_join_sep
    MOV byte [RDI+RDX], R13B
    INC RDX
    INC R11
    JMP text_join_copy
text_join_sep:
    INC RCX
    CMP RCX, R9
    JGE text_join_done
    MOV byte [RDI+RDX], R10B
    INC RDX
    JMP text_join_field
text_join_done:
    MOV byte [RDI+RDX], 0
    MOV RAX, R8
    RET

; str.replace(dst_vm, s_vm, from_vm, to_vm) -> dst_vm. Replaces each
; non-overlapping occurrence of `from` with `to` (lengths may differ;
; empty `from` copies s unchanged).
; Register map: R8 = dst VM (return), R9 = from base, R10 = to base,
; RCX = s index, RAX = write index, RDX/RSI/RDI = scratch. R12-R14 pushed
; (the match loop needs three temps). The `to` length is re-scanned per
; hit (its base stays in R10).
.global text_str_replace
text_str_replace:
    PUSH R12
    PUSH R13
    PUSH R14
    MOV R8, RDI             ; dst VM value
    ADD RDI, R15            ; dst host
    ADD RSI, R15            ; s host
    MOV R9, RDX
    ADD R9, R15             ; from host
    MOV R10, RCX
    ADD R10, R15            ; to host
    ; from len → R11
    XOR R11, R11
text_rep2_fromlen:
    MOVZX EDX, byte [R9+R11]
    TEST EDX, EDX
    JE text_rep2_have
    INC R11
    JMP text_rep2_fromlen
text_rep2_have:
    TEST R11, R11
    JZ text_rep2_plain
    XOR RCX, RCX            ; s index
    XOR RAX, RAX            ; write index
text_rep2_outer:
    MOVZX EDX, byte [RSI+RCX]
    TEST EDX, EDX
    JE text_rep2_tail
    ; match attempt at RCX
    XOR R12, R12
text_rep2_match:
    CMP R12, R11
    JGE text_rep2_hit
    MOV R13, RCX
    ADD R13, R12
    MOVZX EDX, byte [RSI+R13]
    MOV R14, R9
    ADD R14, R12
    MOVZX R14D, byte [R14]
    CMP EDX, R14D
    JNE text_rep2_nomatch
    INC R12
    JMP text_rep2_match
text_rep2_hit:
    ; copy `to` (scan its length from R10)
    XOR R12, R12
text_rep2_hit_copy:
    MOVZX EDX, byte [R10+R12]
    TEST EDX, EDX
    JE text_rep2_hit_done
    MOV byte [RDI+RAX], DL
    INC R12
    INC RAX
    JMP text_rep2_hit_copy
text_rep2_hit_done:
    ADD RCX, R11
    JMP text_rep2_outer
text_rep2_nomatch:
    MOVZX EDX, byte [RSI+RCX]
    MOV byte [RDI+RAX], DL
    INC RAX
    INC RCX
    JMP text_rep2_outer
text_rep2_tail:
    MOV byte [RDI+RAX], 0
    MOV RAX, R8
    POP R14
    POP R13
    POP R12
    RET
text_rep2_plain:
    XOR R12, R12
text_rep2_plain_loop:
    MOVZX EDX, byte [RSI+R12]
    MOV byte [RDI+R12], DL
    TEST EDX, EDX
    JE text_rep2_plain_done
    INC R12
    JMP text_rep2_plain_loop
text_rep2_plain_done:
    MOV RAX, R8
    POP R14
    POP R13
    POP R12
    RET

