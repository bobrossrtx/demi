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

; math.pow(base, exp) -> base raised to exp (exp >= 0; 0^0 = 1)
.global math_pow
math_pow:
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
.global math_is_even
math_is_even:
    MOV EAX, EDI
    AND EAX, 1
    XOR EAX, 1               ; even → bit0=0 → xor1 = 1
    RET

; math.is_odd(n) -> 1 when n is odd, else 0
.global math_is_odd
math_is_odd:
    MOV EAX, EDI
    AND EAX, 1
    RET

; math.digit_count(n) -> number of decimal digits (0 → 1; sign ignored)
.global math_digit_count
math_digit_count:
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

; math.random_range(lo, hi) -> a pseudo-random integer in [lo, hi]
; (inclusive; lo > hi yields lo). Entropy comes from getrandom(2)
; (SYS_getrandom = 318, GRND_NONBLOCK = 1 - never blocks for small
; sizes); when the syscall is unavailable the result falls back to lo.
; A uniform 64-bit draw is reduced with modulo-bias correction: draws
; below (2^64-1 mod span) are rejected and re-drawn.
; Stack layout at [RSP..RSP+16): [RSP] = the 8-byte draw,
; [RSP+8] = saved lo. Range lives in R12 and the bias cut in R13 —
; both callee-saved AND pushed here, because the SYSCALL clobbers
; RCX and R11 (kernel semantics), which rules out R11 for the range.
.global math_random_range
math_random_range:
    MOV RAX, RDI            ; lo - also the fallback result
    MOV R10, RSI            ; hi
    CMP R10, RAX
    JGE math_rr_go
    XCHG RAX, R10           ; lo > hi: normalize via swap
math_rr_go:
    SUB R10, RAX            ; range = hi - lo (>= 0)
    JNZ math_rr_draw
    RET                     ; lo == hi: constant
math_rr_draw:
    PUSH R8
    PUSH R12
    PUSH R13
    SUB RSP, 16
    MOV [RSP+8], RAX        ; save lo
    MOV R12, R10            ; range (survives the syscall)
    LEA R13, [R12+1]        ; inclusive span
    MOV RAX, 0xFFFFFFFFFFFFFFFF
    XOR RDX, RDX
    DIV R13                 ; RDX = (2^64-1) mod span - the biased tail
    MOV R13, RDX
math_rr_retry:
    MOV RAX, 318            ; SYS_getrandom
    MOV RDI, RSP            ; 8-byte host scratch
    MOV RSI, 8
    MOV RDX, 1              ; GRND_NONBLOCK
    SYSCALL
    CMP RAX, 8
    JL math_rr_fail
    MOV RAX, [RSP]
    CMP RAX, R13
    JL math_rr_retry        ; reject the biased tail, redraw
    XOR RDX, RDX
    DIV R12
    MOV RAX, RDX
    ADD RAX, [RSP+8]        ; lo + (draw % range)
    ADD RSP, 16
    POP R13
    POP R12
    POP R8
    RET
math_rr_fail:
    MOV RAX, [RSP+8]        ; getrandom unavailable: return lo
    ADD RSP, 16
    POP R13
    POP R12
    POP R8
    RET

; math.sqrt_i(n) -> floor(sqrt(n)) for n >= 0 (Newton's method).
; Negative n returns 0.
.global math_sqrt_i
math_sqrt_i:
    MOV EAX, EDI
    TEST EAX, EAX
    JNS math_sq_pos
    XOR EAX, EAX            ; negative -> 0
    RET
math_sq_pos:
    CMP RDI, 1
    JBE math_sq_small       ; 0 -> 0, 1 -> 1
    MOV RCX, RDI            ; x
    MOV R8, RDI
    SHR R8, 1               ; initial guess = n/2
math_sq_loop:
    ; next = (x + n/x) / 2 — guard x==0 (never, x >= initial/2 >= 1 after
    ; the first pass for n >= 2, but keep the test for safety)
    TEST RCX, RCX
    JZ math_sq_done
    MOV RAX, R8
    XOR RDX, RDX
    DIV RCX
    ADD RAX, RCX
    SHR RAX, 1
    CMP RAX, RCX
    JGE math_sq_done        ; converged
    MOV RCX, RAX
    JMP math_sq_loop
math_sq_small:
    MOV EAX, EDI
    RET
math_sq_done:
    MOV EAX, ECX
    RET

; math.gcd(a, b) -> gcd(|a|, |b|) (Euclid; gcd(x, 0) = |x|).
.global math_gcd
math_gcd:
    MOV RAX, RDI
    TEST RAX, RAX
    JNS math_gcd_a_ok
    NEG RAX
math_gcd_a_ok:
    MOV RCX, RSI
    TEST RCX, RCX
    JNS math_gcd_b_ok
    NEG RCX
math_gcd_b_ok:
math_gcd_loop:
    TEST RCX, RCX
    JZ math_gcd_done
    XOR RDX, RDX
    DIV RCX
    MOV RAX, RCX
    MOV RCX, RDX
    JMP math_gcd_loop
math_gcd_done:
    RET

; math.lcm(a, b) -> |a*b| / gcd(a, b); 0 when either is 0.
.global math_lcm
math_lcm:
    MOV RAX, RDI
    TEST RAX, RAX
    JZ math_lcm_zero
    MOV RAX, RSI
    TEST RAX, RAX
    JZ math_lcm_zero
    CALL math_gcd           ; args already in rdi/rsi
    MOV RCX, RAX            ; gcd
    MOV RAX, RDI
    IMUL RAX, RSI           ; a*b (64-bit product of the i32 args)
    TEST RAX, RAX
    JNS math_lcm_ok
    NEG RAX
math_lcm_ok:
    XOR RDX, RDX
    TEST RCX, RCX
    JZ math_lcm_zero
    DIV RCX
    RET
math_lcm_zero:
    XOR EAX, EAX
    RET

; math.srand(seed) — seeds the library's LCG (static .data state). Returns 0.
; math.rand() -> the next LCG value (the same recurrence as the VM's
; SYS_RANDOM: seed = seed*1103515245 + 12345).
.global math_srand
math_srand:
    LEA R8, [math_rand_seed]   ; host address of the seed (PC-relative)
    MOV [R8], EDI
    XOR EAX, EAX
    RET

.global math_rand
math_rand:
    LEA R8, [math_rand_seed]
    MOV EAX, [R8]
    IMUL EAX, EAX, 1103515245
    ADD EAX, 12345
    MOV [R8], EAX
    RET

.data
math_rand_seed: RESB 4
