; core.asm — gfx state block, colors, pixel, clear
;
; A framebuffer is a plain VM-memory byte range of w*h little-endian u32
; pixels (0xRRGGBB; in memory B,G,R,X — the X11 ZPixmap LSBFirst layout the
; GfxDevice blits). The program allocates it (sys.alloc(w*h*4) in .dem, a
; static buffer in .asm). Window control (open/present/poll/close) lives in
; the gfx.* compiler intrinsics (GFX syscalls 218-221); everything here
; only touches VM memory, so these routines work in VM mode and native
; builds alike.
;
; State block v1 (20 bytes, VM address passed as the first argument):
;   [0]  u32 fb    framebuffer address
;   [4]  u32 w     width in pixels
;   [8]  u32 h     height in pixels
;   [12] u32 fg    foreground 0xRRGGBB (draw color)
;   [16] u32 bg    background 0xRRGGBB (clear color)
; gfx.state_init(state, fb, w, h) fills it with white fg / black bg.
;
; The 4-argument stdlib ABI (rdi/rsi/rdx/rcx, rax = return) shapes these
; signatures: the state block carries what does not fit. 32-bit args
; arrive zero-extended, so negative values never appear — clipping uses
; unsigned compares against w/h.
;
; Offsets: "[R8+ST_FB]" (base + symbol) is not supported by the DASM x86
; backend — use the numeric form [R8+4] or load the .equ into a register
; and index ([R8+RAX]).

.text
; gfx.state_init(state, fb, w, h) fills it with white fg / black bg;
; gfx.set_fg / gfx.set_bg update the colors; every draw routine reads the
; block so call sites pass one pointer instead of five arguments.
;
; The 4-argument stdlib ABI (rdi/rsi/rdx/rcx, rax = return) shapes these
; signatures: the state block carries what does not fit. 32-bit args
; arrive zero-extended, so negative values never appear — clipping uses
; unsigned compares against w/h.

; ---------------------------------------------------------------------------
; gfx.state_init(state_vm, fb_vm, w, h)
; Fill a 20-byte state block: address, size, white fg, black bg.
.global gfx_state_init
gfx_state_init:
    MOV R8, RDI
    ADD R8, R15              ; host address of the state block
    MOV dword [R8], ESI      ; fb
    MOV dword [R8+4], EDX    ; w
    MOV dword [R8+8], ECX    ; h
    MOV dword [R8+12], 0x00FFFFFF   ; fg = white
    MOV dword [R8+16], 0x00000000   ; bg = black
    XOR EAX, EAX
    RET

; ---------------------------------------------------------------------------
; gfx.set_fg(state_vm, color)
.global gfx_set_fg
gfx_set_fg:
    MOV RAX, RDI
    ADD RAX, R15
    MOV dword [RAX+12], ESI
    XOR EAX, EAX
    RET

; ---------------------------------------------------------------------------
; gfx.set_bg(state_vm, color)
.global gfx_set_bg
gfx_set_bg:
    MOV RAX, RDI
    ADD RAX, R15
    MOV dword [RAX+16], ESI
    XOR EAX, EAX
    RET

; ---------------------------------------------------------------------------
; gfx.get_fg(state_vm) -> u32
.global gfx_get_fg
gfx_get_fg:
    MOV RAX, RDI
    ADD RAX, R15
    MOV EAX, dword [RAX+12]
    RET

; ---------------------------------------------------------------------------
; gfx.color(r, g, b) -> 0xRRGGBB
.global gfx_color
gfx_color:
    MOV EAX, EDI
    AND EAX, 0xFF
    SHL EAX, 16
    MOV R9D, ESI
    AND R9D, 0xFF
    SHL R9D, 8
    OR EAX, R9D
    MOV R9D, EDX
    AND R9D, 0xFF
    OR EAX, R9D
    RET

; ---------------------------------------------------------------------------
; gfx.px(state_vm, x, y, color) -> 0 drawn, -1 clipped
; Color < 0 means "use the state fg".
.global gfx_px
gfx_px:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    ; load state: R8 = fb, R9 = w, R10 = h, R11 = fg
    MOV RBX, RDI
    ADD RBX, R15
    MOV R8d, dword [RBX]
    MOV R9d, dword [RBX+4]
    MOV R10d, dword [RBX+8]
    MOV R11d, dword [RBX+12]
    ; args: RSI = x, RDX = y, RCX = color (or -1 for the state fg)
    TEST ECX, ECX
    JNS gfx_px_have_color
    MOV ECX, R11D
gfx_px_have_color:
    ; unsigned bounds check (args are zero-extended i32)
    CMP RSI, R9
    JAE gfx_px_oob           ; x >= w
    CMP RDX, R10
    JAE gfx_px_oob           ; y >= h
    MOV RAX, R8              ; host fb base
    ADD RAX, R15
    MOV RDI, RDX
    IMUL RDI, R9             ; y * w
    ADD RDI, RSI             ; + x
    SHL RDI, 2
    MOV dword [RAX+RDI], ECX
    XOR EAX, EAX
    POP RBX
    POP RBP
    RET
gfx_px_oob:
    MOV EAX, 1
    NEG EAX
    POP RBX
    POP RBP
    RET

; ---------------------------------------------------------------------------
; gfx.clear(state_vm) — fill the whole framebuffer with the state bg
.global gfx_clear
gfx_clear:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    MOV RBX, RDI
    ADD RBX, R15
    MOV R8d, dword [RBX]     ; fb
    MOV R9d, dword [RBX+4]   ; w
    MOV R10d, dword [RBX+8]  ; h
    MOV R11d, dword [RBX+16] ; bg
    MOV RAX, R8
    ADD RAX, R15             ; host fb base
    MOV RDI, R9
    IMUL RDI, R10            ; w*h pixels
    XOR RCX, RCX
gfx_clear_loop:
    CMP RCX, RDI
    JAE gfx_clear_done
    MOV dword [RAX+RCX*4], R11D
    INC RCX
    JMP gfx_clear_loop
gfx_clear_done:
    XOR EAX, EAX
    POP RBX
    POP RBP
    RET

; ---------------------------------------------------------------------------