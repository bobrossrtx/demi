; gfx.test.asm — GFX syscall + GfxDevice tests (headless-safe)
;
; Exercises SYS_GFX_OPEN/PRESENT/POLL/CLOSE (218-221) end to end. Without
; X11 (or with a bad size) open fails with -1 and the tests assert that
; path; with a display the same program opens, blits, and closes. Run:
;   ./bin/demi-engine-debug -at tests/gfx.test.asm
;
; Each test stores its status at VM address 0x9000 (1 = pass) and asserts
; it with .assert_mem, so both headless and X11 runs are verifiable.
; sys_exit codes: 1 = pass, 90 = fail.

.test "gfx_open_bad_size" {
    .description "SYS_GFX_OPEN rejects zero dimensions with -1"
    .author  "bobrossrtx"
    .category "Graphics"
    .tag "gfx"
    .tag "syscall"
    MODE64
    LOAD_IMM RAX, 218
    LOAD_IMM RBX, 0          ; width 0 -> invalid
    LOAD_IMM RCX, 64
    INT 0x80
    XOR R12, R12
    NOT R12                   ; R12 = -1
    CMP RAX, R12
    JNZ gfxbs_fail
    LOAD_IMM RAX, 1
    STORE RAX, 0x9000
    LOAD_IMM RAX, 1
    INT 0x80
gfxbs_fail:
    STORE RAX, 0x9000
    LOAD_IMM RAX, 90
    INT 0x80
}

.test "gfx_open_oversize" {
    .description "SYS_GFX_OPEN rejects dimensions above 4096"
    .author  "bobrossrtx"
    .category "Graphics"
    .tag "gfx"
    .tag "syscall"
    MODE64
    LOAD_IMM RAX, 218
    LOAD_IMM RBX, 8192       ; > 4096 -> invalid
    LOAD_IMM RCX, 8192
    INT 0x80
    XOR R12, R12
    NOT R12                   ; R12 = -1
    CMP RAX, R12
    JNZ gfxos_fail
    LOAD_IMM RAX, 1
    STORE RAX, 0x9000
    LOAD_IMM RAX, 1
    INT 0x80
gfxos_fail:
    STORE RAX, 0x9000
    LOAD_IMM RAX, 90
    INT 0x80
}

.test "gfx_poll_without_window" {
    .description "SYS_GFX_POLL without a window reports quit (1)"
    .author  "bobrossrtx"
    .category "Graphics"
    .tag "gfx"
    .tag "syscall"
    MODE64
    LOAD_IMM RAX, 220
    INT 0x80
    CMP RAX, 1
    JNZ gfxpw_fail
    LOAD_IMM RAX, 1
    STORE RAX, 0x9000
    LOAD_IMM RAX, 1
    INT 0x80
gfxpw_fail:
    STORE RAX, 0x9000
    LOAD_IMM RAX, 90
    INT 0x80
}

.test "gfx_close_without_window" {
    .description "SYS_GFX_CLOSE without a window returns -1"
    .author  "bobrossrtx"
    .category "Graphics"
    .tag "gfx"
    .tag "syscall"
    MODE64
    LOAD_IMM RAX, 221
    INT 0x80
    XOR R12, R12
    NOT R12                   ; R12 = -1
    CMP RAX, R12
    JNZ gfxcw_fail
    LOAD_IMM RAX, 1
    STORE RAX, 0x9000
    LOAD_IMM RAX, 1
    INT 0x80
gfxcw_fail:
    STORE RAX, 0x9000
    LOAD_IMM RAX, 90
    INT 0x80
}

.test "gfx_open_present_close" {
    .description "Full open/blit/poll/close cycle on a 64x64 framebuffer"
    .author  "bobrossrtx"
    .category "Graphics"
    .tag "gfx"
    .tag "syscall"
    .tag "integration"
    MODE64
    ; open 64x64 (fails with -1 headless; both paths must be consistent)
    LOAD_IMM RAX, 218
    LOAD_IMM RBX, 64
    LOAD_IMM RCX, 64
    INT 0x80
    MOV R8, RAX              ; save the handle
    ; allocate the framebuffer either way so SYS_ALLOC is exercised too
    LOAD_IMM RDI, 16384
    LOAD_IMM RAX, 200        ; SYS_ALLOC
    INT 0x80
    CMP RAX, 0
    JL gfxop_fail
    MOV R9, RAX              ; fb VM address
    ; if the open failed (headless), present must report failure
    CMP R8, 0
    JL gfxop_headless
    ; fill red: every 4th byte of the fb = 0xFF (B,G,R,X layout)
    LOAD_IMM R12, 2
    MOV R10, R9
    ADD64 R10, R12           ; first R byte
    LOAD_IMM R11, 4
    MOV R13, 0
gfxop_fill:
    CMP R13, 4096
    JGE gfxop_fill_done
    MOV RAX, 255
    STORER R10, RAX
    ADD64 R10, R11
    INC R13
    JMP gfxop_fill
gfxop_fill_done:
    ; present: must succeed with a window
    LOAD_IMM RAX, 219
    MOV RBX, R9
    INT 0x80
    CMP RAX, 0
    JL gfxop_fail
    JMP gfxop_fin
gfxop_headless:
    ; present without a window must fail
    LOAD_IMM RAX, 219
    MOV RBX, R9
    INT 0x80
    CMP RAX, 0
    JGE gfxop_fail
gfxop_fin:
    ; poll: headless reports quit (1); with a window 0 or quit are fine
    LOAD_IMM RAX, 220
    INT 0x80
    CMP RAX, 1
    JZ gfxop_poll_ok
    CMP RAX, 0
    JZ gfxop_poll_ok
    JMP gfxop_fail
gfxop_poll_ok:
    ; close: 0 with a window, -1 headless
    LOAD_IMM RAX, 221
    INT 0x80
    CMP R8, 0
    JZ gfxop_ok              ; headless: close already returned -1
    CMP RAX, 0
    JL gfxop_fail
gfxop_ok:
    LOAD_IMM RAX, 1
    STORE RAX, 0x9000
    LOAD_IMM RAX, 1
    INT 0x80
gfxop_fail:
    STORE RAX, 0x9000
    LOAD_IMM RAX, 90
    INT 0x80
}

.assert_mem 0x9000, 1
