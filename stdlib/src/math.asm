.text
; math.asm — integer arithmetic helpers: abs / min / max / clamp


; math.abs(n)
.global math_basic_abs
.function math_basic_abs
math_basic_abs:
    MOV RAX, RDI
    TEST RAX, RAX
    JNS math_abs_done
    NEG RAX
math_abs_done:
    RET

; math.min(a, b)
.global math_basic_min
.function math_basic_min
math_basic_min:
    MOV RAX, RDI
    CMP RAX, RSI
    JLE math_min_done
    MOV RAX, RSI
math_min_done:
    RET

; math.max(a, b)
.global math_basic_max
.function math_basic_max
math_basic_max:
    MOV RAX, RDI
    CMP RAX, RSI
    JGE math_max_done
    MOV RAX, RSI
math_max_done:
    RET

; math.clamp(x, lo, hi)
.global math_basic_clamp
.function math_basic_clamp
math_basic_clamp:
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

; math.pow(base, exp) -> base raised to exp (exp >= 0; 0^0 = 1)
.global math_basic_pow
.function math_basic_pow
math_basic_pow:
    MOV RAX, 1
    TEST RSI, RSI
    JZ math_pow_done
    MOV RCX, RSI             ; remaining exponent
    MOV R8, RDI              ; running base
math_pow_loop:
    TEST RCX, 1
    JZ math_pow_even
    IMUL RAX, R8
math_pow_even:
    SHR RCX, 1
    JZ math_pow_done
    IMUL R8, R8
    JMP math_pow_loop
math_pow_done:
    RET

; math.is_even(n) -> 1 when n is even, else 0
.global math_basic_is_even
.function math_basic_is_even
math_basic_is_even:
    MOV EAX, EDI
    AND EAX, 1
    XOR EAX, 1               ; even → bit0=0 → xor1 = 1
    RET

; math.is_odd(n) -> 1 when n is odd, else 0
.global math_basic_is_odd
.function math_basic_is_odd
math_basic_is_odd:
    MOV EAX, EDI
    AND EAX, 1
    RET

; math.digit_count(n) -> number of decimal digits (0 → 1; sign ignored)
.global math_basic_digit_count
.function math_basic_digit_count
math_basic_digit_count:
    MOV R9, 1                ; result: at least one digit
    MOV RCX, RDI
    TEST RCX, RCX
    JNS math_dc_loop
    NEG RCX                  ; count digits of the magnitude
math_dc_loop:
    CMP RCX, 10
    JL math_dc_done
    MOV R8, 10
    XOR RDX, RDX
    MOV RAX, RCX
    DIV R8                   ; RAX = quotient, RDX = remainder
    MOV RCX, RAX
    INC R9                   ; one more digit
    JMP math_dc_loop
math_dc_done:
    MOV RAX, R9
    RET
