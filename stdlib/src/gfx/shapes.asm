; shapes.asm — line, rectangle and circle primitives
;
; All primitives honor the state clip rect (core.set_clip) and draw the
; visible part of a partially clipped primitive, returning -1 only when
; nothing is visible. Uses the state fg.
;
; IMPORTANT: uses ONLY caller-saved registers (R8-R11) plus RBX (saved).
; Callee-saved R12-R15 must survive the call — the engine's extern shim
; keeps live values (ABI block pointer, memory base) in R14/R15 and the
; surrounding engine code keeps values in R12/R13.
;
; Labels are prefixed per-function (the DASM assembler has no local
; labels).

.text
; ---------------------------------------------------------------------------
; gfx.hline(state_vm, x, y, len) -> 0 drawn, -1 fully clipped
.global gfx_hline
gfx_hline:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    SUB RSP, 32
    MOV RBX, RDI
    ADD RBX, R15
    MOV [RBP-8], RSI         ; x
    MOV [RBP-16], RDX        ; y
    ; negative x/y/len must not reach the unsigned clamps below — they
    ; pass the JAE/JB unsigned tests as huge values and corrupt memory
    ; before the fb (the tiny-window segfault)
    TEST RSI, RSI
    JS gfx_hline_oob         ; x < 0
    TEST RDX, RDX
    JS gfx_hline_oob         ; y < 0
    TEST RCX, RCX
    JS gfx_hline_oob         ; len < 0
    MOV R8d, dword [RBX+8]   ; w
    MOV R9d, dword [RBX+12]  ; h
    MOV R10d, dword [RBX+16] ; fg
    MOV R11d, dword [RBX+24] ; clip_x
    MOV RAX, dword [RBX+28]  ; clip_y
    MOV RDI, dword [RBX+32]  ; clip_w
    ADD RDI, R11             ; clip right
    CMP RDX, RAX
    JB gfx_hline_oob         ; y < clip_y
    CMP RDX, R9
    JAE gfx_hline_oob        ; y >= surface h
    CMP RSI, R11
    JAE gfx_hline_x1
    MOV RSI, R11             ; x = max(x, clip_x)
gfx_hline_x1:
    CMP RDI, R8
    JBE gfx_hline_r1
    MOV RDI, R8              ; right = min(clip_right, w)
gfx_hline_r1:
    MOV RAX, RSI
    ADD RAX, RCX
    JC gfx_hline_cl
    CMP RAX, RDI
    JBE gfx_hline_l1
gfx_hline_cl:
    MOV RAX, RDI
gfx_hline_l1:
    SUB RAX, RSI
    JZ gfx_hline_oob
    MOV [RBP-32], RAX        ; visible len
    MOV RAX, RDX
    IMUL RAX, R8
    ADD RAX, RSI
    SHL RAX, 2
    MOV EDI, dword [RBX+4]   ; fb VM (v2 offset)
    ADD RAX, RDI
    ADD RAX, R15             ; host
    MOV RCX, R10D
gfx_hline_lp:
    MOV dword [RAX], ECX
    ADD RAX, 4
    DEC QWORD [RBP-32]
    JNZ gfx_hline_lp
    XOR EAX, EAX
    ADD RSP, 32
    POP RBX
    POP RBP
    RET
gfx_hline_oob:
    MOV EAX, 1
    NEG EAX
    ADD RSP, 32
    POP RBX
    POP RBP
    RET

; ---------------------------------------------------------------------------
; gfx.vline(state_vm, x, y, len) -> 0 drawn, -1 fully clipped
.global gfx_vline
gfx_vline:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    SUB RSP, 48
    MOV RBX, RDI
    ADD RBX, R15
    MOV [RBP-8], RSI         ; x
    MOV [RBP-16], RDX        ; y
    ; negative guards (see gfx_hline)
    TEST RSI, RSI
    JS gfx_vline_oob         ; x < 0
    TEST RDX, RDX
    JS gfx_vline_oob         ; y < 0
    TEST RCX, RCX
    JS gfx_vline_oob         ; len < 0
    MOV R8d, dword [RBX+8]   ; w
    MOV R9d, dword [RBX+12]  ; h
    MOV R10d, dword [RBX+16] ; fg
    MOV R11d, dword [RBX+24] ; clip_x
    MOV RAX, dword [RBX+28]  ; clip_y
    MOV RCX, dword [RBX+32]  ; clip_w
    MOV RDI, dword [RBX+36]  ; clip_h
    ADD RCX, R11             ; clip right
    ADD RDI, RAX             ; clip bottom
    CMP RSI, R11
    JB gfx_vline_oob
    CMP RSI, RCX
    JAE gfx_vline_oob
    CMP RSI, R8
    JAE gfx_vline_oob
    CMP RDX, RAX
    JAE gfx_vline_y1
    MOV RDX, RAX             ; y = max(y, clip_y)
gfx_vline_y1:
    CMP RDI, R9
    JBE gfx_vline_b1
    MOV RDI, R9              ; bottom = min(clip_bottom, h)
gfx_vline_b1:
    MOV RAX, RDX
    ADD RAX, RCX
    JC gfx_vline_c1
    CMP RAX, RDI
    JBE gfx_vline_l1
gfx_vline_c1:
    MOV RAX, RDI
gfx_vline_l1:
    SUB RAX, RDX
    JZ gfx_vline_oob
    MOV [RBP-24], RAX        ; visible len
    MOV RAX, RDX
    IMUL RAX, R8
    ADD RAX, RSI
    SHL RAX, 2
    MOV EDI, dword [RBX+4]
    ADD RAX, RDI
    ADD RAX, R15
    MOV [RBP-32], RAX        ; pixel cursor
    MOV RAX, R8
    SHL RAX, 2
    MOV [RBP-40], RAX        ; row stride
    MOV RCX, R10D
    MOV RAX, [RBP-32]        ; pixel cursor (RAX was reused for the stride)
gfx_vline_lp:
    MOV dword [RAX], ECX
    ADD RAX, [RBP-40]
    DEC QWORD [RBP-24]
    JNZ gfx_vline_lp
    XOR EAX, EAX
    ADD RSP, 48
    POP RBX
    POP RBP
    RET
gfx_vline_oob:
    MOV EAX, 1
    NEG EAX
    ADD RSP, 48
    POP RBX
    POP RBP
    RET

; ---------------------------------------------------------------------------
; gfx.rect_fill(state_vm, x, y, len) — row-fill primitive (hline alias;
; the header composes filled rects as h rows of this).
.global gfx_rect_fill
gfx_rect_fill:
    JMP gfx_hline

; ---------------------------------------------------------------------------
; gfx.invert_region(state_vm, x, y, len) — XOR the state fg over a 1-row
; span (compose rows for taller regions). Callee-saved R12-R14 are PUSHed
; (the engine keeps live values in them across extern calls).
.global gfx_invert_region
gfx_invert_region:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    PUSH R12
    PUSH R13
    PUSH R14
    SUB RSP, 24
    MOV RBX, RDI
    ADD RBX, R15
    MOV [RBP-24], RCX        ; len
    ; negative guards (see gfx_hline)
    TEST RSI, RSI
    JS gfx_inv_oob           ; x < 0
    TEST RDX, RDX
    JS gfx_inv_oob           ; y < 0
    TEST RCX, RCX
    JS gfx_inv_oob           ; len < 0
    MOV R8d, dword [RBX+8]   ; w
    MOV R9d, dword [RBX+12]  ; h
    MOV R10d, dword [RBX+16] ; fg mask
    MOV R12d, dword [RBX+24] ; clip_x
    MOV R13d, dword [RBX+28] ; clip_y
    MOV R14d, dword [RBX+32] ; clip_w
    CMP RDX, R13
    JB gfx_inv_oob
    CMP RDX, R9
    JAE gfx_inv_oob
    CMP RSI, R12
    JAE gfx_inv_x1
    MOV RSI, R12
gfx_inv_x1:
    MOV RAX, R12
    ADD RAX, R14
    CMP RAX, R8
    JBE gfx_inv_r1
    MOV RAX, R8
gfx_inv_r1:
    MOV RAX, RSI
    ADD RAX, [RBP-24]
    JC gfx_inv_cl
    CMP RAX, R8
    JBE gfx_inv_l1
    MOV RAX, R8
gfx_inv_cl:
gfx_inv_l1:
    SUB RAX, RSI
    JZ gfx_inv_oob
    MOV RCX, RAX
    MOV RAX, RDX
    IMUL RAX, R8
    ADD RAX, RSI
    SHL RAX, 2
    MOV EDI, dword [RBX+4]
    ADD RAX, RDI
    ADD RAX, R15
gfx_inv_lp:
    MOV R11d, dword [RAX]
    XOR R11D, R10D
    MOV dword [RAX], R11D
    ADD RAX, 4
    DEC RCX
    JNZ gfx_inv_lp
    XOR EAX, EAX
    ADD RSP, 24
    POP R14
    POP R13
    POP R12
    POP RBX
    POP RBP
    RET
gfx_inv_oob:
    MOV EAX, 1
    NEG EAX
    ADD RSP, 24
    POP R14
    POP R13
    POP R12
    POP RBX
    POP RBP
    RET

; ---------------------------------------------------------------------------
; gfx.circle(state_vm, cx, cy, radius) -> 0
; Midpoint algorithm. Callee-saved R12-R14 untouched (uses stack locals).
.global gfx_circle
gfx_circle:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    SUB RSP, 48
    MOV [RBP-8], RDI         ; state VM ptr (passed to px untranslated)
    MOV RBX, RDI
    ADD RBX, R15
    MOV [RBP-16], RSI        ; cx
    MOV [RBP-24], RDX        ; cy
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
    JB gfx_circle_done
    MOV RDI, [RBP-8]
    MOV RSI, [RBP-16]
    ADD RSI, [RBP-40]        ; cx + x
    MOV RDX, [RBP-24]
    ADD RDX, [RBP-48]        ; cy + y
    CALL gfx_px
    MOV RDI, [RBP-8]
    MOV RSI, [RBP-16]
    ADD RSI, [RBP-48]        ; cx + y
    MOV RDX, [RBP-24]
    ADD RDX, [RBP-40]        ; cy + x
    CALL gfx_px
    MOV RDI, [RBP-8]
    MOV RSI, [RBP-16]
    SUB RSI, [RBP-40]        ; cx - x
    MOV RDX, [RBP-24]
    ADD RDX, [RBP-48]
    CALL gfx_px
    MOV RDI, [RBP-8]
    MOV RSI, [RBP-16]
    SUB RSI, [RBP-48]        ; cx - y
    MOV RDX, [RBP-24]
    ADD RDX, [RBP-40]
    CALL gfx_px
    MOV RDI, [RBP-8]
    MOV RSI, [RBP-16]
    SUB RSI, [RBP-40]
    MOV RDX, [RBP-24]
    SUB RDX, [RBP-48]        ; cy - y
    CALL gfx_px
    MOV RDI, [RBP-8]
    MOV RSI, [RBP-16]
    SUB RSI, [RBP-48]
    MOV RDX, [RBP-24]
    SUB RDX, [RBP-40]        ; cy - x
    CALL gfx_px
    MOV RDI, [RBP-8]
    MOV RSI, [RBP-16]
    ADD RSI, [RBP-40]
    MOV RDX, [RBP-24]
    SUB RDX, [RBP-48]
    CALL gfx_px
    MOV RDI, [RBP-8]
    MOV RSI, [RBP-16]
    ADD RSI, [RBP-48]
    MOV RDX, [RBP-24]
    SUB RDX, [RBP-40]
    CALL gfx_px
    MOV RAX, [RBP-32]
    INC QWORD [RBP-48]       ; y++
    TEST RAX, RAX
    JS gfx_circle_dn
    DEC QWORD [RBP-40]       ; x--
    MOV RAX, [RBP-48]
    SUB RAX, [RBP-40]
    SHL RAX, 1
    INC RAX
    ADD [RBP-32], RAX        ; d += 2*(y - x) + 1
    JMP gfx_circle_loop
gfx_circle_dn:
    MOV RAX, [RBP-48]
    SHL RAX, 1
    INC RAX
    ADD [RBP-32], RAX        ; d += 2y + 1
    JMP gfx_circle_loop
gfx_circle_done:
    ADD RSP, 48
    POP RBX
    POP RBP
    XOR EAX, EAX
    RET

; ---------------------------------------------------------------------------
; gfx.circle_fill(state_vm, cx, cy, radius) -> 0
; Filled disc as clipped horizontal spans: dy from 0..r, dx walking down
; monotonically while dx^2 > r^2 - dy^2. One clipped hline per row,
; mirrored. Uses hline (caller-saved regs only).
.global gfx_circle_fill
gfx_circle_fill:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    SUB RSP, 48
    MOV [RBP-8], RDI         ; state VM ptr (for hline calls)
    MOV RBX, RDI
    ADD RBX, R15
    MOV [RBP-16], RSI        ; cx
    MOV [RBP-24], RDX        ; cy
    TEST RCX, RCX
    JZ gfx_cf_done
    MOV [RBP-40], RCX        ; dx = r
    MOV RAX, RCX
    IMUL RAX, RAX
    MOV [RBP-32], RAX        ; r2
    MOV QWORD [RBP-48], 0    ; dy = 0
gfx_cf_loop:
    MOV RAX, [RBP-48]
    CMP RAX, [RBP-40]
    JA gfx_cf_done
    MOV RDI, [RBP-8]
    MOV RSI, [RBP-16]
    SUB RSI, [RBP-40]        ; cx - dx
    MOV RDX, [RBP-24]
    ADD RDX, [RBP-48]        ; cy + dy
    MOV RCX, [RBP-40]
    SHL RCX, 1
    INC RCX                  ; len = 2*dx + 1
    CALL gfx_hline
    CMP QWORD [RBP-48], 0
    JE gfx_cf_next
    MOV RDI, [RBP-8]
    MOV RSI, [RBP-16]
    SUB RSI, [RBP-40]
    MOV RDX, [RBP-24]
    SUB RDX, [RBP-48]        ; cy - dy
    MOV RCX, [RBP-40]
    SHL RCX, 1
    INC RCX
    CALL gfx_hline
gfx_cf_next:
    INC QWORD [RBP-48]       ; dy++
    MOV RAX, [RBP-48]
    IMUL RAX, RAX
    MOV R11, [RBP-32]
    SUB R11, RAX             ; r2 - dy^2
gfx_cf_sh:
    MOV RAX, [RBP-40]
    IMUL RAX, RAX
    CMP RAX, R11
    JBE gfx_cf_loop
    DEC QWORD [RBP-40]
    JNZ gfx_cf_sh
    JMP gfx_cf_loop
gfx_cf_done:
    ADD RSP, 48
    POP RBX
    POP RBP
    XOR EAX, EAX
    RET
