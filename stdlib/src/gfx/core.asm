; core.asm — gfx state block v2, colors, pixel, clear
;
; A framebuffer is a plain VM-memory byte range of w*h little-endian u32
; pixels (0xRRGGBB; in memory B,G,R,X — the X11 ZPixmap LSBFirst layout the
; GfxDevice blits). The program allocates it (sys.alloc(w*h*4) in .dem, a
; static buffer in .asm). Window control (open/present/poll/close) lives in
; the gfx.* compiler intrinsics (GFX syscalls 218-221); everything here
; only touches VM memory, so these routines work in VM mode and native
; builds alike.
;
; ---------------------------------------------------------------------------
; State block v2 — 80 bytes. Field offsets as .equ constants; the DASM x86
; backend does NOT support "[base+symbol]" displacement forms, so routines
; use the numeric form [R8+4] for hot fixed offsets, or load an .equ into a
; register and index ([R8+RAX]) for computed access. See the Phase-0 spike
; in the session notes.
;   [0]  u32 magic    'GSB2' = 0x32425347 (validated by state_init callers)
;   [4]  u32 fb       framebuffer address (VM space)
;   [8]  u32 w        width in pixels
;   [12] u32 h        height in pixels
;   [16] u32 fg       foreground 0xRRGGBB (draw color)
;   [20] u32 bg       background 0xRRGGBB (clear color)
;   [24] u32 clip_x   clip rect origin x
;   [28] u32 clip_y   clip rect origin y
;   [32] u32 clip_w   clip rect width
;   [36] u32 clip_h   clip rect height
;   [40] u32 font_id  reserved for the font registry (0 = built-in 8x8)
;   [44] u32 mouse_x  updated by the engine on SYS_GFX_POLL
;   [48] u32 mouse_y
;   [52] u32 buttons  bit 0 = left, 1 = right, 2 = middle
;   [56] u32 last_key keysym of the last KeyPress event
;   [60] u32 reserved (5 x u32, must stay zero)
;
; The 4-argument stdlib ABI (rdi/rsi/rdx/rcx, rax = return) shapes these
; signatures: the state block carries what does not fit. 32-bit args
; arrive zero-extended, so negative values never appear — clipping uses
; unsigned compares against w/h.

.equ ST_MAGIC,   0
.equ ST_FB,      4
.equ ST_W,       8
.equ ST_H,       12
.equ ST_FG,      16
.equ ST_BG,      20
.equ ST_CLIP_X,  24
.equ ST_CLIP_Y,  28
.equ ST_CLIP_W,  32
.equ ST_CLIP_H,  36
.equ ST_FONT,    40
.equ ST_MX,      44
.equ ST_MY,      48
.equ ST_BTN,     52
.equ ST_KEY,     56
.equ ST_MAGIC_V, 0x32425347

.text
; ---------------------------------------------------------------------------
; gfx.state_init(state_vm, fb_vm, w, h)
; Fill an 80-byte state block v2: magic, address, size, white fg, black
; bg, clip = full surface, font 0, input fields zero.
.global gfx_state_init
gfx_state_init:
    MOV R8, RDI
    ADD R8, R15              ; host address of the state block
    MOV dword [R8], ST_MAGIC_V
    MOV dword [R8+4], ESI      ; fb
    MOV dword [R8+8], EDX       ; w
    MOV dword [R8+12], ECX       ; h
    MOV dword [R8+16], 0x00FFFFFF
    MOV dword [R8+20], 0x00000000
    ; clip rect = the whole surface
    XOR R9D, R9D
    MOV dword [R8+24], R9D
    MOV dword [R8+28], R9D
    MOV dword [R8+32], EDX  ; = w
    MOV dword [R8+36], ECX  ; = h
    MOV dword [R8+40], R9D
    MOV dword [R8+44], R9D
    MOV dword [R8+48], R9D
    MOV dword [R8+52], R9D
    MOV dword [R8+56], R9D
    ; zero the 5 reserved u32s at [60..79]
    MOV dword [R8+60], R9D
    MOV dword [R8+64], R9D
    MOV dword [R8+68], R9D
    MOV dword [R8+72], R9D
    MOV dword [R8+76], R9D
    XOR EAX, EAX
    RET

; ---------------------------------------------------------------------------
; gfx.set_fg(state_vm, color)
.global gfx_set_fg
gfx_set_fg:
    MOV RAX, RDI
    ADD RAX, R15
    MOV dword [RAX+16], ESI
    XOR EAX, EAX
    RET

; ---------------------------------------------------------------------------
; gfx.set_bg(state_vm, color)
.global gfx_set_bg
gfx_set_bg:
    MOV RAX, RDI
    ADD RAX, R15
    MOV dword [RAX+20], ESI
    XOR EAX, EAX
    RET

; ---------------------------------------------------------------------------
; gfx.get_fg(state_vm) -> u32
.global gfx_get_fg
gfx_get_fg:
    MOV RAX, RDI
    ADD RAX, R15
    MOV EAX, dword [RAX+16]
    RET

; ---------------------------------------------------------------------------
; gfx.get_bg(state_vm) -> u32
.global gfx_get_bg
gfx_get_bg:
    MOV RAX, RDI
    ADD RAX, R15
    MOV EAX, dword [RAX+20]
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
; gfx.set_clip(state_vm, x, y, w) — h comes from the Demi layer call 2
; (the 4-arg ABI cannot carry 5 args); this entry sets x/y/w and keeps
; the existing h. gfx.set_clip_h(state, h) completes it. The header
; composes set_clip(x,y,w,h) = set_clip(x,y,w) + set_clip_h(h).
; Args: RDI state, RSI x, RDX y, RCX w
.global gfx_set_clip
gfx_set_clip:
    MOV RAX, RDI
    ADD RAX, R15
    MOV dword [RAX+24], ESI
    MOV dword [RAX+28], EDX
    MOV dword [RAX+32], ECX
    XOR EAX, EAX
    RET

; ---------------------------------------------------------------------------
; gfx.set_clip_h(state_vm, h) — the height half of set_clip.
.global gfx_set_clip_h
gfx_set_clip_h:
    MOV RAX, RDI
    ADD RAX, R15
    MOV dword [RAX+36], ESI
    XOR EAX, EAX
    RET

; ---------------------------------------------------------------------------
; gfx.reset_clip(state_vm) — clip = full surface (0,0,w,h).
.global gfx_reset_clip
gfx_reset_clip:
    MOV RAX, RDI
    ADD RAX, R15
    XOR R9D, R9D
    MOV dword [RAX+24], R9D
    MOV dword [RAX+28], R9D
    MOV R9D, dword [RAX+8]
    MOV dword [RAX+32], R9D
    MOV R9D, dword [RAX+12]
    MOV dword [RAX+36], R9D
    XOR EAX, EAX
    RET

; ---------------------------------------------------------------------------
; gfx.get_clip(state_vm, out_vm) — writes x, y, w, h (4 dwords) to out_vm.
.global gfx_get_clip
gfx_get_clip:
    MOV RAX, RDI
    ADD RAX, R15
    MOV R8d, dword [RAX+24]
    MOV R9d, dword [RAX+28]
    MOV R10d, dword [RAX+32]
    MOV R11d, dword [RAX+36]
    MOV RCX, RSI
    ADD RCX, R15             ; host out address
    MOV dword [RCX], R8D
    MOV dword [RCX+4], R9D
    MOV dword [RCX+8], R10D
    MOV dword [RCX+12], R11D
    XOR EAX, EAX
    RET

; ---------------------------------------------------------------------------
; gfx.px(state_vm, x, y, color) -> 0 drawn, -1 clipped
; Color < 0 means "use the state fg". Honors the clip rect.
.global gfx_px
gfx_px:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    ; state: R8 fb, R9 w, R10 h, R11 fg; clip in R12d/R13d/R14d (loaded after)
    MOV RBX, RDI
    ADD RBX, R15
    MOV R8d, dword [RBX+4]
    MOV R9d, dword [RBX+8]
    MOV R10d, dword [RBX+12]
    MOV R11d, dword [RBX+16]
    ; args: RSI = x, RDX = y, RCX = color (or -1 for the state fg)
    TEST ECX, ECX
    JNS gfx_px_have_color
    MOV ECX, R11D
gfx_px_have_color:
    ; clip rect test: x >= clip_x && x < clip_x+clip_w (unsigned)
    MOV R12d, dword [RBX+24]
    MOV R13d, dword [RBX+32]
    CMP RSI, R12
    JB gfx_px_oob            ; x < clip_x
    MOV RAX, R12
    ADD RAX, R13             ; clip_x + clip_w
    CMP RSI, RAX
    JAE gfx_px_oob           ; x >= clip right
    MOV R12d, dword [RBX+28]
    MOV R13d, dword [RBX+36]
    CMP RDX, R12
    JB gfx_px_oob            ; y < clip_y
    MOV RAX, R12
    ADD RAX, R13
    CMP RDX, RAX
    JAE gfx_px_oob           ; y >= clip bottom
    ; surface bounds (redundant when clip = full, but the clip may be
    ; larger than the surface if a caller set it carelessly)
    CMP RSI, R9
    JAE gfx_px_oob
    CMP RDX, R10
    JAE gfx_px_oob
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
; gfx.px_get(state_vm, x, y) -> 0xRRGGBB, or -1 when out of bounds.
; Reads the pixel regardless of the clip rect (reads are not clipped).
.global gfx_px_get
gfx_px_get:
    PUSH RBX
    MOV RBX, RDI
    ADD RBX, R15
    MOV R8d, dword [RBX+4]
    MOV R9d, dword [RBX+8]
    MOV R10d, dword [RBX+12]
    CMP RSI, R9
    JAE gfx_px_get_oob
    CMP RDX, R10
    JAE gfx_px_get_oob
    MOV RAX, R8
    ADD RAX, R15
    MOV RDI, RDX
    IMUL RDI, R9
    ADD RDI, RSI
    SHL RDI, 2
    MOV EAX, dword [RAX+RDI]
    POP RBX
    RET
gfx_px_get_oob:
    MOV EAX, 1
    NEG EAX
    POP RBX
    RET

; ---------------------------------------------------------------------------
; gfx.clear(state_vm) — fill the whole framebuffer (ignores the clip
; rect, per convention) with the state bg.
.global gfx_clear
gfx_clear:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    MOV RBX, RDI
    ADD RBX, R15
    MOV R8d, dword [RBX+4]     ; fb
    MOV R9d, dword [RBX+8]      ; w
    MOV R10d, dword [RBX+12]     ; h
    MOV R11d, dword [RBX+20]    ; bg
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
; gfx.get_fb(state_vm) -> fb address (for blit/source ops in other modules)
.global gfx_get_fb
gfx_get_fb:
    MOV RAX, RDI
    ADD RAX, R15
    MOV EAX, dword [RAX+4]
    RET

; ---------------------------------------------------------------------------
; gfx.get_size(state_vm) -> w (height via get_h; the ABI has one return)
.global gfx_get_w
gfx_get_w:
    MOV RAX, RDI
    ADD RAX, R15
    MOV EAX, dword [RAX+8]
    RET

.global gfx_get_h
gfx_get_h:
    MOV RAX, RDI
    ADD RAX, R15
    MOV EAX, dword [RAX+12]
    RET
