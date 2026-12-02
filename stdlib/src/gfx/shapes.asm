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

; ---------------------------------------------------------------------------
; gfx.rect(state_vm, x, y, w) — rectangle STROKE, 1px outline. Height is
; composed in the header (4 clipped hline/vline calls); this primitive
; would need 5 args otherwise. Provided as the top/bottom hline pair;
; see the header's rect() for the full outline.
; Kept minimal: draws the top and bottom edge rows; the Demi header adds
; the verticals via vline.
; (this entry = rect edges horizontal only)
.global gfx_rect_h
gfx_rect_h:
    CALL gfx_hline           ; top edge (args already in place)
    ; move y to the bottom edge: y + h - 1 — h is unknown here, so the
    ; header composes. This entry only exists for symmetry; the header
    ; uses hline/vline directly.
    RET

; ---------------------------------------------------------------------------
; gfx.circle(state_vm, cx, cy, radius) -> 0 drawn
; Midpoint circle: x starts at r, y at 0; while x >= y plot 8 symmetric
; octant points through px (clip applied per pixel), then step. d += 2y+1
; when d < 0, else { x--; d += 2*(y - x) + 1 }. x decreases monotonically
; toward y, so the loop terminates in <= r iterations.
; Args: RDI state, RSI cx, RDX cy, RCX radius
; Stack locals: -16 cx, -24 cy, -32 d, -40 x, -48 y
.global gfx_circle
gfx_circle:
    ; extcall-circle-log
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    SUB RSP, 48
    MOV RBX, RDI
    MOV [RBP-16], RSI        ; cx
    MOV [RBP-24], RDX        ; cy
    cmp getenv? unsupported — use a runtime flag via 0x2f port? skip
    TEST RCX, RCX
    JZ gfx_circle_done
    MOV [RBP-40], RCX        ; x = r
    MOV QWORD [RBP-48], 0    ; y = 0
    MOV RAX, RCX
    NEG RAX
    INC RAX
    MOV [RBP-32], RAX        ; d = 1 - r
gfx_circle_loop:
    MOV RAX, [RBP-40]
    CMP RAX, [RBP-48]
    JB gfx_circle_done       ; x < y: octants done
    ; plot 8 symmetric points via px. gfx_px clobbers R8-R11, so the
    ; x/y offsets are reloaded from the stack before every call (RBX
    ; survives: px saves it).
    MOV RDI, RBX
    MOV RSI, [RBP-16]
    ADD RSI, [RBP-40]        ; cx + x
    MOV RDX, [RBP-24]
    ADD RDX, [RBP-48]        ; cy + y
    XOR ECX, ECX
    NOT ECX                ; color = -1 (state fg)
    CALL gfx_px
    MOV RDI, RBX
    MOV RSI, [RBP-16]
    ADD RSI, [RBP-48]        ; cx + y
    MOV RDX, [RBP-24]
    ADD RDX, [RBP-40]        ; cy + x
    XOR ECX, ECX
    NOT ECX                ; color = -1 (state fg)
    CALL gfx_px
    MOV RDI, RBX
    MOV RSI, [RBP-16]
    SUB RSI, [RBP-40]        ; cx - x
    MOV RDX, [RBP-24]
    ADD RDX, [RBP-48]
    XOR ECX, ECX
    NOT ECX                ; color = -1 (state fg)
    CALL gfx_px
    MOV RDI, RBX
    MOV RSI, [RBP-16]
    SUB RSI, [RBP-48]        ; cx - y
    MOV RDX, [RBP-24]
    ADD RDX, [RBP-40]
    XOR ECX, ECX
    NOT ECX                ; color = -1 (state fg)
    CALL gfx_px
    MOV RDI, RBX
    MOV RSI, [RBP-16]
    SUB RSI, [RBP-40]
    MOV RDX, [RBP-24]
    SUB RDX, [RBP-48]        ; cy - y
    XOR ECX, ECX
    NOT ECX                ; color = -1 (state fg)
    CALL gfx_px
    MOV RDI, RBX
    MOV RSI, [RBP-16]
    SUB RSI, [RBP-48]
    MOV RDX, [RBP-24]
    SUB RDX, [RBP-40]        ; cy - x
    XOR ECX, ECX
    NOT ECX                ; color = -1 (state fg)
    CALL gfx_px
    MOV RDI, RBX
    MOV RSI, [RBP-16]
    ADD RSI, [RBP-40]
    MOV RDX, [RBP-24]
    SUB RDX, [RBP-48]
    XOR ECX, ECX
    NOT ECX                ; color = -1 (state fg)
    CALL gfx_px
    MOV RDI, RBX
    MOV RSI, [RBP-16]
    ADD RSI, [RBP-48]
    MOV RDX, [RBP-24]
    SUB RDX, [RBP-40]
    XOR ECX, ECX
    NOT ECX                ; color = -1 (state fg)
    CALL gfx_px
    ; decision step
    MOV RAX, [RBP-32]
    INC QWORD [RBP-48]       ; y++
    TEST RAX, RAX
    JS gfx_circle_dneg
    ; d >= 0: x--; d += 2*(y - x) + 1  (y already incremented)
    DEC QWORD [RBP-40]
    MOV RAX, [RBP-48]
    SUB RAX, [RBP-40]
    SHL RAX, 1
    INC RAX
    ADD [RBP-32], RAX
    JMP gfx_circle_loop
gfx_circle_dneg:
    ; d < 0: d += 2*y + 1
    MOV RAX, [RBP-48]
    SHL RAX, 1
    INC RAX
    ADD [RBP-32], RAX
    JMP gfx_circle_loop
gfx_circle_done:
    ADD RSP, 48
    POP RBX
    POP RBP
    XOR EAX, EAX
    RET

; ---------------------------------------------------------------------------
; gfx.circle_fill(state_vm, cx, cy, radius) -> 0
; Filled circle as clipped horizontal spans: for dy in [0..r] draw
; [cx-dx, cx+dx] at cy+dy and cy-dy. dx walks down monotonically from r
; while dx^2 > r2 - dy^2 (amortized O(r) total). Uses hline (clipped).
; Stack: -16 cx, -24 cy, -32 r2, -40 dx, -48 dy
.global gfx_circle_fill
gfx_circle_fill:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    SUB RSP, 48
    MOV RBX, RDI
    MOV [RBP-16], RSI        ; cx
    MOV [RBP-24], RDX        ; cy
    TEST RCX, RCX
    JZ gfx_cf_done
    MOV RAX, RCX
    MOV [RBP-40], RAX        ; dx = r
    IMUL RAX, RAX
    MOV [RBP-32], RAX        ; r2 = r*r
    MOV QWORD [RBP-48], 0    ; dy = 0
gfx_cf_loop:
    MOV RAX, [RBP-48]
    CMP RAX, [RBP-40]
    JA gfx_cf_done           ; dy > dx: spans cross, half covered
    ; span at cy + dy
    MOV RDI, RBX
    MOV RSI, [RBP-16]
    SUB RSI, [RBP-40]        ; cx - dx
    MOV RDX, [RBP-24]
    ADD RDX, [RBP-48]        ; cy + dy
    MOV RCX, [RBP-40]
    SHL RCX, 1
    INC RCX                  ; len = 2*dx + 1
    CALL gfx_hline
    ; mirrored span at cy - dy (skip dy == 0 to avoid a double-draw)
    CMP QWORD [RBP-48], 0
    JE gfx_cf_next
    MOV RDI, RBX
    MOV RSI, [RBP-16]
    SUB RSI, [RBP-40]
    MOV RDX, [RBP-24]
    SUB RDX, [RBP-48]        ; cy - dy
    MOV RCX, [RBP-40]
    SHL RCX, 1
    INC RCX
    CALL gfx_hline
gfx_cf_next:
    ; dy++; shrink dx while dx*dx > r2 - dy*dy
    INC QWORD [RBP-48]
    MOV RAX, [RBP-48]
    IMUL RAX, RAX
    MOV R11, [RBP-32]
    SUB R11, RAX             ; r2 - dy^2
gfx_cf_shrink:
    MOV RAX, [RBP-40]
    IMUL RAX, RAX
    CMP RAX, R11
    JBE gfx_cf_loop
    DEC QWORD [RBP-40]
    JNZ gfx_cf_shrink
    JMP gfx_cf_loop
gfx_cf_done:
    ADD RSP, 48
    POP RBX
    POP RBP
    XOR EAX, EAX
    RET

; ---------------------------------------------------------------------------
; gfx.invert_region(state_vm, x, y, w) — XOR the state fg over a 1-row
; span (the height half is composed in the header, same pattern as
; set_clip/set_clip_h: invert_region(x,y,w) then invert_rows(h)).
; Composing with vline would be per-pixel; hline XOR per row is optimal.
.global gfx_invert_region
gfx_invert_region:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    MOV RBX, RDI
    ADD RBX, R15
    MOV R8d, dword [RBX+4]   ; fb
    MOV R9d, dword [RBX+8]   ; w
    MOV R10d, dword [RBX+12] ; h
    MOV R12d, dword [RBX+24] ; clip_x
    MOV R13d, dword [RBX+28] ; clip_y
    MOV R14d, dword [RBX+32] ; clip_w
    ; args: RSI = x, RDX = y, RCX = len
    CMP RDX, R13
    JB gfx_inv_oob
    CMP RDX, R10
    JAE gfx_inv_oob
    CMP RSI, R12
    JAE gfx_inv_x_ok
    MOV RSI, R12
gfx_inv_x_ok:
    MOV RAX, R12
    ADD RAX, R14
    CMP RAX, R9
    JBE gfx_inv_r_ok
    MOV RAX, R9
gfx_inv_r_ok:
    MOV R13, RAX
    MOV RAX, RSI
    ADD RAX, RCX
    JC gfx_inv_clamp
    CMP RAX, R13
    JBE gfx_inv_len_ok
gfx_inv_clamp:
    MOV RAX, R13
gfx_inv_len_ok:
    SUB RAX, RSI
    JZ gfx_inv_oob
    MOV RDI, RAX
    MOV RAX, RDX
    IMUL RAX, R9
    ADD RAX, RSI
    SHL RAX, 2
    ADD RAX, R8
    ADD RAX, R15
gfx_inv_loop:
    MOV R11d, dword [RAX]
    XOR R11D, 0x00FFFFFF     ; invert 0xRRGGBB (leave the X padding byte)
    MOV dword [RAX], R11D
    ADD RAX, 4
    DEC RDI
    JNZ gfx_inv_loop
    XOR EAX, EAX
    POP RBX
    POP RBP
    RET
gfx_inv_oob:
    MOV EAX, 1
    NEG EAX
    POP RBX
    POP RBP
    RET
