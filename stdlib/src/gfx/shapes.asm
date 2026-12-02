; shapes.asm — line primitives
;
; hline/vline are the scanline workhorses every filled shape composes
; from. Uses state fg. Partially clipped lines draw the visible part.
.text
; gfx.hline(state_vm, x, y, len) -> 0 drawn, -1 fully clipped
; Uses state fg. Partially clipped lines draw the visible part.
.global gfx_hline
gfx_hline:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    MOV RBX, RDI
    ADD RBX, R15
    MOV R8d, dword [RBX]     ; fb
    MOV R9d, dword [RBX+4]   ; w
    MOV R10d, dword [RBX+8]  ; h
    MOV R11d, dword [RBX+12] ; fg
    ; args: RSI = x, RDX = y, RCX = len
    CMP RDX, R10
    JAE gfx_hline_oob        ; y >= h
    ; clip x..x+len to 0..w
    CMP RSI, R9
    JAE gfx_hline_oob        ; x >= w
    MOV RAX, RSI
    ADD RAX, RCX             ; x + len
    JC gfx_hline_clamp_w     ; overflowed 64-bit: clamp to w
    CMP RAX, R9
    JBE gfx_hline_len_ok
gfx_hline_clamp_w:
    MOV RAX, R9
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
; Uses state fg. Partially clipped lines draw the visible part.
.global gfx_vline
gfx_vline:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    MOV RBX, RDI
    ADD RBX, R15
    MOV R8d, dword [RBX]     ; fb
    MOV R9d, dword [RBX+4]   ; w
    MOV R10d, dword [RBX+8]  ; h
    MOV R11d, dword [RBX+12] ; fg
    CMP RSI, R9
    JAE gfx_vline_oob        ; x >= w
    CMP RDX, R10
    JAE gfx_vline_oob        ; y >= h
    MOV RAX, RDX
    ADD RAX, RCX             ; y + len
    JC gfx_vline_clamp_h
    CMP RAX, R10
    JBE gfx_vline_len_ok
gfx_vline_clamp_h:
    MOV RAX, R10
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
; gfx.rect(state_vm, x, y, len) — filled rectangle is composed from
; hlines in the Demi layer (rect(x, y, w, h) loops rows calling hline);
; a DASM double loop over two clipped dims costs the same and doubles the
; register pressure, so the library ships the primitive and the header
; composes. This mirrors the stdlib philosophy: DASM for primitives.
; (intentionally no gfx_rect)

; ---------------------------------------------------------------------------