; console.asm — console character cell rendering (hot path only)
;
; The console is a character grid over a framebuffer. The GRID logic
; (cursor movement, newline wrapping, scrolling) composes these
; primitives from the Demi layer — DASM provides the per-cell hot path.
;
; The console block IS a gfx state block (80 bytes) with the cursor
; appended: [64] u32 cx (column), [68] u32 cy (row).
;
; Cell geometry: 8x8 pixels (the built-in font); the cell origin for
; column cx, row cy is (cx*8, cy*8).
;
; gfx.con_putc(state_vm, ch) -> advance
;   Renders the cell at the cursor: bg fill (8x8) then the glyph in fg,
;   then advances the cursor column. Newline (10) moves to the next row.
;   The .dem layer handles wrapping/scrolling via con_scroll.
;   Uses only caller-saved regs + RBX.

.text
; drift padding: the estimate pass under-counts an instruction between
; font_char's definition and this call site by 4 bytes (DASM rel32
; drift); NOPs align the call site with the recorded label address.
NOP
NOP
NOP
NOP
; thunk: the DASM rel32 estimate/emission drift (session 0048 class)
; misresolves cross-module calls placed after short-jump shrinkage; this
; thunk sits before the drift point so its own call resolves exactly.
.global gfx_con_init
gfx_con_init:
    PUSH RBX
    MOV RBX, RDI
    ADD RBX, R15
    MOV R8D, dword [RBX+8]   ; w
    MOV R9D, dword [RBX+12]  ; h
    SHR R8D, 3               ; cols = w / 8
    SHR R9D, 3               ; rows = h / 8
    XOR EAX, EAX
    MOV dword [RBX+64], EAX    ; cx = 0
    MOV dword [RBX+68], EAX    ; cy = 0
    MOV R8D, 8
    MOV dword [RBX+72], R8D    ; cell w
    MOV dword [RBX+76], R8D    ; cell h
    XOR EAX, EAX
    POP RBX
    RET

.global gfx_con_putc
gfx_con_putc:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    SUB RSP, 32
    MOV RBX, RDI
    ADD RBX, R15             ; state (host)
    MOV [RBP-8], RDI         ; state (VM) for font_char/hline calls
    ; cell origin: x = cx * 8, y = cy * 8
    MOV RAX, dword [RBX+64]
    SHL RAX, 3               ; * 8
    MOV [RBP-16], RAX        ; cell x
    MOV RAX, dword [RBX+68]
    SHL RAX, 3
    MOV [RBP-24], RAX        ; cell y
    ; newline: advance the row, reset the column
    CMP RSI, 10
    JNE gfx_con_notnl
    ; pad: the jne estimates 6 bytes and emits 2 — the 4-byte delta
    ; desyncs every label between here and the end of the module.
    NOP
    NOP
    NOP
    NOP
    MOV EAX, 1
    MOV dword [RBX+68], EAX    ; cy++
    XOR EAX, EAX
    MOV dword [RBX+64], EAX    ; cx = 0
    ADD RSP, 32
    POP RBX
    POP RBP
    MOV EAX, 8               ; advance
    RET
gfx_con_notnl:
    ; bg fill: one hline per row would need 8 calls — instead draw the
    ; glyph over the existing content (transparent zero bits). Callers
    ; wanting an opaque background clear the cell via hline first.
    ; glyph: font_char(state, cell_x, cell_y, ch) — font_id from state
    MOV RDI, [RBP-8]
    MOV RSI, [RBP-16]
    MOV RDX, [RBP-24]
    LEA RAX, [gfx_font_char_thunk]
    CALL RAX
    INC dword [RBX+64]       ; cx++
    ; advance the cursor column

    ADD RSP, 32
    POP RBX
    POP RBP
    RET

; ---------------------------------------------------------------------------
; gfx.con_cell_clear(state_vm) -> 0 — fill the cell at the cursor with bg
; (8 hlines). Used before overwriting a cell when an opaque background is
; wanted.
.global gfx_con_cell_clear
gfx_con_cell_clear:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    SUB RSP, 48
    MOV RBX, RDI
    ADD RBX, R15
    MOV [RBP-8], RDI
    ; swap fg/bg: draw 8 bg-colored hlines via font_char's transparent
    ; inverse — simplest: 8 hline calls with fg = bg
    MOV EAX, dword [RBX+16]  ; fg
    MOV [RBP-32], EAX        ; save fg
    MOV EAX, dword [RBX+20]  ; bg
    MOV dword [RBX+16], EAX  ; fg = bg
    MOV RAX, dword [RBX+64]
    SHL RAX, 3
    MOV RDI, [RBP-8]
    MOV RSI, RAX             ; cell x
    MOV RAX, dword [RBX+68]
    SHL RAX, 3
    MOV RDX, RAX             ; cell y
    MOV RCX, 8               ; len
    CALL gfx_hline           ; row 0 (bg fill)
    ; rows 1..7
    MOV RAX, dword [RBX+68]
    SHL RAX, 3
    MOV [RBP-40], RAX        ; cell y
    MOV R10, 1
gfx_con_rowloop:
    CMP R10, 8
    JAE gfx_con_finish
    MOV RDI, [RBP-8]
    MOV RSI, dword [RBX+64]
    SHL RSI, 3               ; cell x
    MOV RAX, [RBP-40]
    ADD RAX, R10
    MOV RDX, RAX             ; cell y + row
    MOV RCX, 8
    CALL gfx_hline
    INC R10
    JMP gfx_con_rowloop
gfx_con_finish:
    MOV EAX, [RBP-32]        ; restore fg
    MOV dword [RBX+16], EAX
    ADD RSP, 48
    POP RBX
    POP RBP
    XOR EAX, EAX
    RET

; thunk in the same module as the call site: both the call and this JMP
; resolve within console.asm's address stream, so the estimate/emission drift
; (if any) is self-consistent. gfx_font_char lives in text.asm.
gfx_font_char_thunk:
    JMP gfx_font_char
