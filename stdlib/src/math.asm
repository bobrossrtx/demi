.text
; math.asm — integer arithmetic helpers: abs / min / max / clamp


; math.abs(n)
.global math_abs
math_abs:
    MOV RAX, RDI
    TEST RAX, RAX
    JNS math_abs_done
    NEG RAX
math_abs_done:
    RET

; math.min(a, b)
.global math_min
math_min:
    MOV RAX, RDI
    CMP RAX, RSI
    JLE math_min_done
    MOV RAX, RSI
math_min_done:
    RET

; math.max(a, b)
.global math_max
math_max:
    MOV RAX, RDI
    CMP RAX, RSI
    JGE math_max_done
    MOV RAX, RSI
math_max_done:
    RET

; math.clamp(x, lo, hi)
.global math_clamp
math_clamp:
    MOV RAX, RDI
    CMP RAX, RSI
    JGE math_clamp_hi
    MOV RAX, RSI
    JMP math_clamp_check_hi
math_clamp_hi:
    CMP RAX, RDX
    JLE math_clamp_done
math_clamp_check_hi:
    CMP RDX, RAX
    JGE math_clamp_done
    MOV RAX, RDX
math_clamp_done:
    RET
