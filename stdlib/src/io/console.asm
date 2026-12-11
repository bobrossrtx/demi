; console.asm — console output: console.print / println / print_int /
; print_i32 / print_hex. String arguments are VM-space addresses.

.extern stdlib_emit

; console.print(s_vm) — print a NUL-terminated string
.global io_console_print
io_console_print:
    MOV R8, RDI
    ADD R8, R15             ; host pointer for the length scan
    XOR RCX, RCX
console_print_len:
    CMP byte [R8+RCX], 0
    JE console_print_emit
    INC RCX
    JMP console_print_len
console_print_emit:
    MOV RDI, RCX            ; length
    MOV RSI, R8             ; host pointer
    CALL stdlib_emit
    XOR EAX, EAX
    RET

; console.println(s_vm) — print a string, then a newline
.global io_console_println
io_console_println:
    MOV R8, RDI
    ADD R8, R15
    XOR RCX, RCX
console_println_len:
    CMP byte [R8+RCX], 0
    JE console_println_emit
    INC RCX
    JMP console_println_len
console_println_emit:
    MOV RDI, RCX
    MOV RSI, R8
    CALL stdlib_emit
    MOV RDI, 1              ; length 1
    LEA RAX, [stdlib_nl]    ; host address (PC-relative)
    MOV RSI, RAX
    CALL stdlib_emit
    XOR EAX, EAX
    RET

; console.print_int(n) — signed decimal. n arrives as a 32-bit i32
; zero-extended in RDI: bit 31 is the sign. Rotate the sign bit into RAX's
; high bit so TEST/NEG operate on the true 64-bit two's-complement value.
.global io_console_print_int
io_console_print_int:
    MOV RAX, RDI
    SHL RAX, 32
    SAR RAX, 32
    LEA R9, [stdlib_numbuf] ; host address; fill digits from the end
    ADD R9, 20
    MOV byte [R9], 0
    MOV R10, 0              ; negative flag
    TEST RAX, RAX
    JNS console_print_int_abs
    MOV R10, 1
    NEG RAX
console_print_int_abs:
    MOV R8, 10
console_print_int_digits:
    XOR EDX, EDX
    DIV R8
    ADD DX, 48              ; '0'
    DEC R9
    MOV [R9], DL
    TEST RAX, RAX
    JNZ console_print_int_digits
    TEST R10, R10
    JZ console_print_int_emit
    DEC R9
    MOV byte [R9], 45       ; '-'
console_print_int_emit:
    MOV RSI, R9
    LEA R8, [stdlib_numbuf]
    ADD R8, 20
    SUB R8, R9              ; length
    MOV RDI, R8
    CALL stdlib_emit
    XOR EAX, EAX
    RET

; console.print_i32(n) — low byte of n as one raw character
; console.print_char(c) — the same operation under a clearer name
.global io_console_print_i32
io_console_print_i32:
.global io_console_print_char
io_console_print_char:
    SUB RSP, 16
    MOV [RSP], EDI          ; low byte is the character (write 4, emit 1)
    MOV RDI, 1              ; length
    MOV RSI, RSP
    CALL stdlib_emit
    ADD RSP, 16
    XOR EAX, EAX
    RET

; console.print_hex(n) — 8 uppercase hex digits
.global io_console_print_hex
io_console_print_hex:
    MOV RAX, RDI
    LEA R9, [stdlib_numbuf]
    ADD R9, 8               ; write exactly 8 digits, left to right
    MOV R10, 8
console_print_hex_loop:
    DEC R9
    MOV RCX, RAX
    AND RCX, 15             ; nibble
    CMP RCX, 10
    JL console_print_hex_digit
    ADD RCX, 55             ; 'A' - 10
    JMP console_print_hex_store
console_print_hex_digit:
    ADD RCX, 48             ; '0'
console_print_hex_store:
    MOV [R9], CL
    SHR RAX, 4
    DEC R10
    JNZ console_print_hex_loop
    MOV RDI, 8
    LEA RAX, [stdlib_numbuf]
    MOV RSI, RAX
    CALL stdlib_emit
    XOR EAX, EAX
    RET

; console.print_bool(v) — prints "true" or "false" from the library's
; own data section (host addresses, no r15 translation needed).
.global io_console_print_bool
io_console_print_bool:
    TEST EDI, EDI
    JZ console_print_bool_false
    LEA RSI, [console_true]
    MOV RDX, 4
    JMP console_print_bool_go
console_print_bool_false:
    LEA RSI, [console_false]
    MOV RDX, 5
console_print_bool_go:
    ; stdlib_emit(host, len) — rdi=len, rsi=host
    MOV RDI, RDX
    CALL stdlib_emit
    XOR EAX, EAX
    RET



; console.print_u32(n) — unsigned decimal
.global io_console_print_u32
io_console_print_u32:
    MOV RAX, RDI
    LEA R9, [stdlib_numbuf]
    ADD R9, 20
    MOV byte [R9], 0
    MOV R8, 10
io_print_u32_digits:
    XOR EDX, EDX
    DIV R8
    MOV EAX, EDX
    ADD EAX, 48
    DEC R9
    MOV [R9], AL
    TEST RAX, RAX
    JNZ io_print_u32_digits
    LEA RDI, [stdlib_numbuf]
    ADD RDI, 20
    SUB RDI, R9
    MOV RSI, R9
    CALL stdlib_emit
    XOR EAX, EAX
    RET

; console.print_i64(n) — signed 64-bit decimal
.global io_console_print_i64
io_console_print_i64:
    MOV RAX, RDI
    LEA R9, [stdlib_numbuf]
    ADD R9, 32
    MOV byte [R9], 0
    MOV R10, 0
    TEST RAX, RAX
    JNS io_print_i64_abs
    MOV R10, 1
    NEG RAX
io_print_i64_abs:
    MOV R8, 10
io_print_i64_digits:
    XOR RDX, RDX            ; 64-bit clear: DIV R8 divides RDX:RAX
    DIV R8
    ADD DL, 48              ; digit ('0' + remainder) — RAX keeps the
    DEC R9                  ; quotient for the loop test
    MOV [R9], DL
    TEST RAX, RAX
    JNZ io_print_i64_digits
    TEST R10, R10
    JZ io_print_i64_emit
    DEC R9
    MOV byte [R9], 45       ; '-'
io_print_i64_emit:
    LEA RDI, [stdlib_numbuf]
    ADD RDI, 32
    SUB RDI, R9
    MOV RSI, R9
    CALL stdlib_emit
    XOR EAX, EAX
    RET

; console.read_line(buf_vm, max_len) -> byte count written (excluding the
; NUL terminator; -1 on EOF with nothing read). Reads raw stdin bytes one
; at a time via read(2) until '\n' (consumed, not stored), EOF, or
; max_len bytes; always NUL-terminates the buffer. max_len <= 0 stores
; just the NUL and returns 0. A raw syscall is used (not the engine's
; SYS_READ path) so the function behaves identically in VM and native
; builds; embedded hosts driving stdin through the engine's stdin hook
; should keep feeding the process's real stdin.
.global io_console_read_line
io_console_read_line:
    MOV R8, RDI             ; buf's VM value for the return
    ADD RDI, R15            ; host pointer
    MOV R9, RSI             ; max_len (arg 1)
    CMP R9, 0
    JG console_rl_open
    MOV byte [RDI], 0
    XOR EAX, EAX
    RET
; SUB RSP, 16: [RSP] = the 1-byte read scratch (proper frame, not a
; below-RSP red-zone poke — a signal during the read would clobber it).
; Register plan (every SYS_read consumes RDI/RSI/RDX): the host
; buffer pointer parks in callee-saved R12 (pushed below), the byte
; count in R10, max_len stays in R9. [RSP] = the 1-byte read scratch
; (a real frame, not a below-RSP red-zone poke - a signal during the
; read would clobber it).
console_rl_open:
    PUSH R8                 ; preserve (caller-saved, unused here)
    PUSH R12                ; host buffer pointer home
    SUB RSP, 16
    MOV R12, RDI            ; host buffer pointer
    XOR R10, R10            ; bytes written
console_rl_loop:
    CMP R10, R9
    JGE console_rl_done     ; buffer full (no room for more)
    MOV RAX, 0              ; SYS_read
    MOV RDI, 0              ; fd = stdin
    MOV RSI, RSP            ; 1-byte scratch
    MOV RDX, 1
    SYSCALL
    CMP RAX, 1
    JL console_rl_eof
    MOV CL, [RSP]
    CMP CL, 10              ; newline: consumed, not stored
    JE console_rl_done
    MOV [R12+R10], CL
    INC R10
    JMP console_rl_loop
console_rl_done:
    MOV byte [R12+R10], 0   ; NUL-terminate
    MOV RAX, R10
    ADD RSP, 16
    POP R12
    POP R8
    RET
console_rl_eof:
    TEST R10, R10
    JZ console_rl_eof_empty
    MOV byte [R12+R10], 0
    MOV RAX, R10
    ADD RSP, 16
    POP R12
    POP R8
    RET
console_rl_eof_empty:
    MOV RAX, 0xFFFFFFFFFFFFFFFF
    ADD RSP, 16
    POP R12
    POP R8
    RET

; console.read_i32() -> the first integer parsed from one line of
; stdin. Reads up to 32 bytes into a stack scratch buffer via the same
; loop shape as read_line (line pointer in callee-saved R13, byte count
; in R10 - the syscall clobbers RCX and R11, so neither may hold state),
; NUL-terminates, then parses sign + decimal digits inline (the same
; grammar as str.to_int; str.to_int itself translates its argument with
; r15 and cannot be handed a host pointer). Returns 0 when the line has
; no digits or on EOF. The value accumulates in RAX (64-bit, like
; str.to_int); an i32 caller reads the low 32 bits.
.global io_console_read_i32
io_console_read_i32:
    PUSH R13                ; line cursor (callee-saved)
    PUSH R12                ; preserve
    SUB RSP, 40
    LEA R13, [RSP]          ; R13 = the line buffer (host)
    XOR R10, R10            ; bytes stored
io_ri32_loop:
    CMP R10, 31
    JGE io_ri32_term
    MOV RAX, 0              ; SYS_read
    MOV RDI, 0              ; fd = stdin
    LEA RSI, [RSP+48]       ; 1-byte scratch: [rsp+48] = above the 40-byte
                            ; frame (the two pushes live at rsp+40..56)
    MOV RDX, 1
    SYSCALL
    CMP RAX, 1
    JL io_ri32_term
    MOV CL, [RSP+48]
    CMP CL, 10              ; newline: consumed, ends the line
    JE io_ri32_term
    MOV [R13+R10], CL
    INC R10
    JMP io_ri32_loop
io_ri32_term:
    MOV byte [R13+R10], 0   ; NUL-terminate
    XOR RAX, RAX            ; accumulator
    XOR R8, R8              ; negative flag
    XOR RCX, RCX            ; parse index
    ; sign check via the SIB load form: a bare "MOV AL, [R13]" is
    ; mis-encoded by the DASM backend as an RIP-relative load.
    MOVZX RDX, byte [R13+RCX]
    CMP DL, 45              ; '-'
    JNE io_ri32_plus
    MOV R8, 1
    INC RCX
    JMP io_ri32_digits
io_ri32_plus:
    CMP DL, 43              ; '+'
    JNE io_ri32_digits
    INC RCX
io_ri32_digits:
    MOVZX RDX, byte [R13+RCX]
    TEST DL, DL
    JZ io_ri32_done
    CMP RDX, 48             ; '0'
    JL io_ri32_done
    CMP RDX, 57             ; '9'
    JG io_ri32_done
    IMUL RAX, RAX, 10
    SUB RDX, 48
    ADD RAX, RDX
    INC RCX
    JMP io_ri32_digits
io_ri32_done:
    TEST R8, R8
    JZ io_ri32_ret
    NEG RAX
io_ri32_ret:
    ADD RSP, 40
    POP R12
    POP R13
    RET

.global io_console_read_char
io_console_read_char:
    SUB RSP, 16
    MOV RAX, 0              ; SYS_read
    MOV RDI, 0              ; fd = stdin
    MOV RSI, RSP            ; 1-byte scratch
    MOV RDX, 1
    SYSCALL
    CMP RAX, 1
    JL io_rch_eof
    MOVZX EAX, byte [RSP]
    ADD RSP, 16
    RET
io_rch_eof:
    MOV RAX, 0xFFFFFFFFFFFFFFFF
    ADD RSP, 16
    RET

.global io_f32_to_str
io_f32_to_str:
    ; rdi = the f32 bit pattern (receiver), rsi = the caller's VM-space
    ; scratch buf (SYS_ALLOC'd, 16 bytes). The result string is written
    ; into the scratch and the VM address is returned, matching the
    ; text_str_from_int contract.
    CMP R14, 0
    JE io_f32_fb
    MOV R10, [R14+8]        ; format fn: (uint32 bits, char* buf, size_t n)
    TEST R10, R10
    JE io_f32_fb
    MOV RDI, RDI            ; bits (arg 1)
    ADD RSI, R15            ; buf VM -> host
    MOV RDX, 16             ; capacity (SYS_ALLOC'd 16)
    MOV R12, RSI            ; buf host — callee-saved; RSI/RCX die in
                            ; the C call
    PUSH RAX                ; align: entry has rsp%16==8; push makes the
                            ; call site %16==0 as System V requires for
                            ; calls into C (snprintf uses aligned SSE)
    CALL R10
    MOV R13, RAX            ; save the formatter's byte count first — the
                            ; POP below restores the pre-call RAX junk
    POP RAX
    MOV byte [R12 + R13], 0 ; NUL after the written digits
    MOV RAX, R12
    SUB RAX, R15            ; buf VM address (the string)
    RET
io_f32_fb:
    ; No engine ABI block (native blob, r14 = NULL): format the integer
    ; part + ".0" into the caller's SYS_ALLOC'd 16-byte scratch (rsi =
    ; its VM address; the result is VM-space like text_str_from_int).
    ; rdi = the f32 bits (the high 32 bits may carry garbage from the
    ; native LOAD — mask to 32 bits). r8 = scratch cursor.
    MOV RAX, RDI            ; bits
    SHL RAX, 32             ; the DASM widens 32-bit MOV reg,reg to 64
    SHR RAX, 32             ; bits — mask the high half via shifts
    MOV R8, RSI             ; buf VM address
    ADD R8, R15             ; buf host
    MOV R9, R8              ; fill pointer
    MOV byte [R9], 0        ; safety NUL
    TEST RAX, RAX
    JNS io_f32_fb_pos
    MOV byte [R9], 45       ; '-'
    INC R9
    AND RAX, 0x7FFFFFFF
io_f32_fb_pos:
    MOV RCX, RAX
    SHR RCX, 23
    AND ECX, 0xFF
    SUB ECX, 127
    JLE io_f32_fb_frac0     ; unbiased <= 0: integer part is 0
    MOV RDX, RAX
    AND RDX, 0x7FFFFF
    OR RDX, 0x800000
    MOV R10, RCX
    SUB R10, 23
    JGE io_f32_fb_sh_ok     ; unbiased >= 23: int part = mant << (e-23)
    ; 0 <= unbiased < 23: int part = mant >> (23 - unbiased)
    NEG R10                 ; r10 = 23 - unbiased (1..23)
    MOV R11, 0
io_f32_fb_shr_loop:
    CMP R11, R10
    JGE io_f32_fb_sh_done   ; int part complete — join the digit setup
    SHR RDX, 1
    INC R11
    JMP io_f32_fb_shr_loop
io_f32_fb_sh_ok:
    CMP R10, 32
    JL io_f32_fb_shl_ok
    MOV R10, 32             ; saturate: huge exponents overflow the scratch
io_f32_fb_shl_ok:
    MOV R11, 0              ; shift counter (r11 is caller-saved here)
io_f32_fb_sh_loop:
    CMP R11, R10
    JGE io_f32_fb_sh_done
    SHL RDX, 1
    INC R11
    JMP io_f32_fb_sh_loop
io_f32_fb_sh_done:
    ; decimal digits of RDX, filled right-to-left from buf+15
    MOV RAX, RDX
    LEA R9, [R8+15]         ; reverse-fill end (host)
    MOV R10, 10
io_f32_fb_digits:
    XOR RDX, RDX
    DIV R10
    ADD DL, 48
    DEC R9
    MOV [R9], DL
    TEST RAX, RAX
    JNZ io_f32_fb_digits
    MOV byte [R8+15], 0     ; NUL after the digit run ends the copy
                            ; (the run is copied forward toward the front)
    ; move the digit run down to the sign position
io_f32_fb_move:
    MOV AL, [R9]
    MOV byte [R8], AL
    TEST AL, AL
    JZ io_f32_fb_nul        ; copied the NUL — done
    INC R8
    INC R9
    JMP io_f32_fb_move
io_f32_fb_frac0:
    MOV byte [R8], 48       ; '0' — integer part is zero
    INC R8
io_f32_fb_nul:
    MOV byte [R8], 46       ; '.'
    MOV byte [R8+1], 48     ; '0'
    MOV byte [R8+2], 0
io_f32_fb_ret:
    MOV RAX, RSI            ; the string = the caller's scratch (VM)
    RET

.data
stdlib_nl:  DB 10, 0
stdlib_numbuf: DB 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0
               DB 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0
               DB 0,0,0,0,0,0,0,0
io_f32_buf: RESB 48
console_true:  DB 116, 114, 117, 101, 0      ; "true"
console_false: DB 102, 97, 108, 115, 101, 0  ; "false"
