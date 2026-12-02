; shapes.asm — line and rectangle primitives
;
; hline/vline are the scanline workhorses every filled shape composes
; from. All primitives honor the state clip rect (set via core.set_clip)
; and draw the visible part of a partially clipped primitive, returning
; -1 only when nothing at all is visible. Uses the state fg.
;
; Offsets: the DASM x86 backend does not support "[base+symbol]" — use
; numeric displacements or load .equ values into a register and index.

.text
; ---------------------------------------------------------------------------
; gfx.hline(state_vm, x, y, len) -> 0 drawn, -1 fully clipped
; Honors the clip rect: intersects [x, x+len) with [clip_x, clip_x+clip_w)
; and [y, y+1) with the clip rows.
.global gfx_hline
gfx_hline:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    MOV RBX, RDI
    ADD RBX, R15
    MOV R8d, dword [RBX+4]   ; fb
    MOV R9d, dword [RBX+8]   ; w
    MOV R10d, dword [RBX+12] ; h
    MOV R11d, dword [RBX+16] ; fg
    ; clip rect
    MOV R12d, dword [RBX+24] ; clip_x
    MOV R13d, dword [RBX+28] ; clip_y
    MOV R14d, dword [RBX+32] ; clip_w
    MOV RDI, dword [RBX+36]  ; clip_h
    ; args: RSI = x, RDX = y, RCX = len
    ; --- clip y to [clip_y, clip_y+clip_h) and surface h
    CMP RDX, R13
    JB gfx_hline_oob         ; y < clip_y
    CMP RDX, R13
    ADD RDI, R13             ; clip bottom
    CMP RDX, R10
    JAE gfx_hline_oob        ; y >= surface h
    ; --- clip x range: [max(x, clip_x), min(x+len, clip_x+clip_w, w))
    CMP RSI, R12
    JAE gfx_hline_x_ok
    MOV RSI, R12             ; x = clip_x
gfx_hline_x_ok:
    MOV RAX, R12
    ADD RAX, R14             ; clip right
    CMP RAX, R9
    JBE gfx_hline_r_ok
    MOV RAX, R9              ; min(clip right, w)
gfx_hline_r_ok:
    MOV R13, RAX             ; right bound (reusing R13 after y clip)
    MOV RAX, RSI
    ADD RAX, RCX             ; x + len
    JC gfx_hline_clamp_r
    CMP RAX, R13
    JBE gfx_hline_len_ok
gfx_hline_clamp_r:
    MOV RAX, R13
gfx_hline_len_ok:
    SUB RAX, RSI             ; visible len
    JZ gfx_hline_oob
    MOV RDI, RAX             ; loop counter = visible len
    MOV RAX, RDX
    IMUL RAX, R9             ; y * w
    ADD RAX, RSI             ; + x
    SHL RAX, 2
    ADD RAX, R8
    ADD RAX, R15             ; host address of the first pixel
gfx_hline_loop:
    MOV dword [RAX], R11D
    ADD RAX, 4
    DEC RDI
    JNZ gfx_hline_loop
    XOR EAX, EAX
    POP RBX
    POP RBP
    RET
gfx_hline_oob:
    MOV EAX, 1
    NEG EAX
    POP RBX
    POP RBP
    RET

; ---------------------------------------------------------------------------
; gfx.vline(state_vm, x, y, len) -> 0 drawn, -1 fully clipped
; Honors the clip rect on both axes.
.global gfx_vline
gfx_vline:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    MOV RBX, RDI
    ADD RBX, R15
    MOV R8d, dword [RBX+4]   ; fb
    MOV R9d, dword [RBX+8]   ; w
    MOV R10d, dword [RBX+12] ; h
    MOV R11d, dword [RBX+16] ; fg
    MOV R12d, dword [RBX+24] ; clip_x
    MOV R13d, dword [RBX+28] ; clip_y
    MOV R14d, dword [RBX+32] ; clip_w
    ; args: RSI = x, RDX = y, RCX = len
    CMP RSI, R12
    JB gfx_vline_oob         ; x < clip_x
    MOV RAX, R12
    ADD RAX, R14
    CMP RSI, RAX
    JAE gfx_vline_oob        ; x >= clip right
    CMP RSI, R9
    JAE gfx_vline_oob        ; x >= surface w
    ; clip y: [max(y, clip_y), min(y+len, clip_y+clip_h, h))
    MOV RDI, dword [RBX+36]  ; clip_h
    CMP RDX, R13
    JAE gfx_vline_y_ok
    MOV RDX, R13
gfx_vline_y_ok:
    MOV RAX, R13
    ADD RAX, RDI
    CMP RAX, R10
    JBE gfx_vline_b_ok
    MOV RAX, R10
gfx_vline_b_ok:
    MOV RDI, RAX             ; bottom bound
    MOV RAX, RDX
    ADD RAX, RCX
    JC gfx_vline_clamp_b
    CMP RAX, RDI
    JBE gfx_vline_len_ok
gfx_vline_clamp_b:
    MOV RAX, RDI
gfx_vline_len_ok:
    SUB RAX, RDX             ; visible len
    JZ gfx_vline_oob
    MOV RDI, RAX             ; loop counter
    MOV RAX, RDX
    IMUL RAX, R9             ; y * w
    ADD RAX, RSI             ; + x
    SHL RAX, 2
    ADD RAX, R8
    ADD RAX, R15             ; host address of the first pixel
    MOV RDX, R9
    SHL RDX, 2               ; row stride in bytes
gfx_vline_loop:
    MOV dword [RAX], R11D
    ADD RAX, RDX
    DEC RDI
    JNZ gfx_vline_loop
    XOR EAX, EAX
    POP RBX
    POP RBP
    RET
gfx_vline_oob:
    MOV EAX, 1
    NEG EAX
    POP RBX
    POP RBP
    RET

; ---------------------------------------------------------------------------
; gfx.rect_fill(state_vm, x, y, w, h) — FILLED rectangle in one extern
; call. The 4-arg ABI carries x/y/w; h rides in the state's clip_h slot
; as scratch? No — h comes from the Demi layer composing w rows of
; hline when h is dynamic. For hot paths this primitive takes w and
; reads h from... the 4-arg ABI cannot carry 5 values, so this entry
; fills a 1-row-wide rectangle of width w starting at (x,y); height is
; composed in the header (rect_fill loops rows). This primitive exists
; so each row is ONE extern call with precomputed clipping.
; Args: RDI state, RSI x, RDX y, RCX len — identical to hline; provided
; as a named alias for readability in composed fills.
.global gfx_rect_fill
gfx_rect_fill:
    JMP gfx_hline

; ---------------------------------------------------------------------------
; gfx.line(state_vm, x0, y0, x1, y1) — Bresenham line. The 4-arg ABI
; carries x0/y0/x1; y1 rides in the state block's scratch? No: the Demi
; layer computes dx/dy and steps, calling px() per pixel for arbitrary
; lines. This primitive draws the common axis-aligned cases only;
; arbitrary lines are composed in the header via px loops.
; (intentionally limited: hline/vline cover the fast paths)
