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
    XOR EDX, EDX
    DIV R8
    MOV EAX, EDX
    ADD EAX, 48
    DEC R9
    MOV [R9], AL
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

.data
stdlib_nl:  DB 10, 0
stdlib_numbuf: RESB 32
console_true:  DB 116, 114, 117, 101, 0      ; "true"
console_false: DB 102, 97, 108, 115, 101, 0  ; "false"
