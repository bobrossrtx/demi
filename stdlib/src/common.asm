; common.asm — shared plumbing for the Demi standard library
;
; Native ABI used by every stdlib function:
;   rdi, rsi, rdx, rcx = up to four arguments
;   rax                = return value
;   r14                = pointer to the ABI block (NULL when standalone):
;                        [r14 + 0] = void (*emit_stdout)(const void*, u64)
;   r15                = VM memory base — VM addresses in arguments are
;                        offsets from r15. Callee preserves r14/r15.
; Only caller-saved registers (rax, rcx, rdx, rsi, rdi, r8-r11) are used.

.text

; stdlib_emit(host_ptr, len)
; Sends len bytes at host_ptr to stdout: through the engine callback when
; one is registered, else via a raw write(2) syscall.
; clobbers: rax, rdi, rsi, rdx, r10, r11
.global stdlib_emit
.function stdlib_emit
stdlib_emit:
    TEST R14, R14
    JZ stdlib_emit_raw
    MOV R10, [R14]          ; engine callback: void (*out)(const void*, u64)
    TEST R10, R10
    JZ stdlib_emit_raw
    ; swap: rdi=len, rsi=host  ->  rdi=host, rsi=len
    XCHG RDI, RSI
    ; the auto-inserted prologue pushed rbp — undo it so the callback's
    ; RET returns to OUR caller with a balanced stack
    POP RBP
    JMP R10
stdlib_emit_raw:
    MOV RDX, RDI            ; count
    MOV RDI, 1              ; fd = stdout
    MOV RAX, 1              ; SYS_write
    SYSCALL
    RET
