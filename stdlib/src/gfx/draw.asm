.text
; gfx.asm — 2D drawing over a 32-bit framebuffer in VM memory
;
; A framebuffer is a plain VM-memory byte range of w*h little-endian u32
; pixels (0xRRGGBB; in memory B,G,R,X — the X11 ZPixmap LSBFirst layout the
; GfxDevice blits). The program allocates it (sys.alloc(w*h*4) in .dem, a
; static buffer in .asm). Window control (open/present/poll/close) lives in
; the gfx.* compiler intrinsics (GFX syscalls 218-221); everything here
; only touches VM memory, so these routines work in VM mode and native
; builds alike. Native builds can draw into the buffer but cannot open a
; window — the syscalls are VM-only.
;
; State block (20 bytes, VM address passed as the first argument):
;   [0]  u32 fb    framebuffer address
;   [4]  u32 w     width in pixels
;   [8]  u32 h     height in pixels
;   [12] u32 fg    foreground 0xRRGGBB (draw color)
;   [16] u32 bg    background 0xRRGGBB (clear color)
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
; gfx.font_char(state_vm, x, y, ch) — one 8x8 glyph in the state fg
; Zero bits are transparent (the background shows through).
.global gfx_font_char
gfx_font_char:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    SUB RSP, 24
    ; state -> R8 fb, R9 w, R10 h, R11 fg; glyph row pointer in RBX
    MOV RBX, RDI
    ADD RBX, R15
    MOV R8d, dword [RBX]
    MOV R9d, dword [RBX+4]
    MOV R10d, dword [RBX+8]
    MOV R11d, dword [RBX+12]
    MOV RAX, RCX
    AND EAX, 0xFF
    CMP EAX, 32
    JL gfx_fc_skip           ; control char: nothing
    CMP EAX, 126
    JG gfx_fc_skip
    SUB EAX, 32
    SHL EAX, 3               ; * 8 rows
    LEA RBX, [gfx_font8x8]
    ADD RBX, RAX             ; host address of the glyph
    ; glyph must fit entirely: x+8 <= w, y+8 <= h
    MOV RAX, RSI
    ADD RAX, 8
    CMP RAX, R9
    JA gfx_fc_skip
    MOV RAX, RDX
    ADD RAX, 8
    CMP RAX, R10
    JA gfx_fc_skip
    ; locals live below the saved RBX slot (rbp-8): cursor rbp-0x10,
    ; row index rbp-0x18, row stride rbp-0x20
    MOV RAX, RDX
    IMUL RAX, R9             ; y * w
    ADD RAX, RSI             ; + x
    SHL RAX, 2
    ADD RAX, R8
    ADD RAX, R15
    MOV [RBP-16], RAX        ; pixel cursor
    MOV RAX, R9
    SHL RAX, 2               ; row stride bytes
    MOV [RBP-32], RAX
    MOV QWORD [RBP-24], 0    ; row index
gfx_fc_row:
    MOV RAX, [RBP-24]
    CMP RAX, 8
    JAE gfx_fc_done
    MOVZX RDX, byte [RBX+RAX]   ; row bits
    MOV RCX, [RBP-16]           ; pixel cursor
    MOV RSI, 8                  ; bit index (bit 7 = leftmost)
gfx_fc_px:
    TEST RSI, RSI
    JZ gfx_fc_row_next
    TEST RDX, RSI
    JZ gfx_fc_transparent
    MOV dword [RCX], R11D
gfx_fc_transparent:
    ADD RCX, 4
    SHR RSI, 1
    JMP gfx_fc_px
gfx_fc_row_next:
    MOV RAX, [RBP-16]
    ADD RAX, [RBP-32]
    MOV [RBP-16], RAX
    INC QWORD [RBP-24]
    JMP gfx_fc_row
gfx_fc_skip:
    XOR EAX, EAX
    ADD RSP, 24
    POP RBX
    POP RBP
    RET
gfx_fc_done:
    XOR EAX, EAX
    ADD RSP, 24
    POP RBX
    POP RBP
    RET

; ---------------------------------------------------------------------------
; gfx.font_str(state_vm, x, y, str_vm) — NUL-terminated string, 8px advance
; Returns the x after the last glyph (for cursor math).
.global gfx_font_str
gfx_font_str:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    SUB RSP, 24
    MOV RBX, RDI             ; state_vm (saved for calls below)
    MOV RAX, RCX
    ADD RAX, R15             ; host address of the string
    ; locals sit below the saved RBX slot: rbp-8 holds the pushed RBX
    MOV [RBP-16], RAX
    MOV [RBP-24], RSI        ; current x
    MOV [RBP-32], RDX        ; y (RDX is caller-saved — font_char clobbers it)
gfx_fs_char:
    MOV RAX, [RBP-16]
    MOVZX RCX, byte [RAX]
    TEST RCX, RCX
    JZ gfx_fs_done
    MOV RDI, RBX
    MOV RSI, [RBP-24]
    MOV RDX, [RBP-32]        ; y, restored per call
    ; RCX (ch) already holds the right value
    CALL gfx_font_char
    ADD QWORD [RBP-24], 8
    INC QWORD [RBP-16]
    JMP gfx_fs_char
gfx_fs_done:
    MOV RAX, [RBP-24]
    ADD RSP, 24
    POP RBX
    POP RBP
    RET

.data
; Public-domain 8x8 font (Marcel Sondaar / IBM VGA derivation, via
; dhepper/font8x8). One byte per row, bit 7 = leftmost pixel.
; Covers ASCII 32..126; entry N below is character 32+N.
gfx_font8x8:
DB 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00  ; ' '
DB 0x18,0x3C,0x3C,0x18,0x18,0x00,0x18,0x00  ; '!'
DB 0x36,0x36,0x00,0x00,0x00,0x00,0x00,0x00  ; '"'
DB 0x36,0x36,0x7F,0x36,0x7F,0x36,0x36,0x00  ; '#'
DB 0x0C,0x3E,0x03,0x1E,0x30,0x1F,0x0C,0x00  ; '$'
DB 0x00,0x63,0x33,0x18,0x0C,0x66,0x63,0x00  ; '%'
DB 0x1C,0x36,0x1C,0x6E,0x3B,0x33,0x6E,0x00  ; '&'
DB 0x06,0x06,0x03,0x00,0x00,0x00,0x00,0x00  ; '''
DB 0x18,0x0C,0x06,0x06,0x06,0x0C,0x18,0x00  ; '('
DB 0x06,0x0C,0x18,0x18,0x18,0x0C,0x06,0x00  ; ')'
DB 0x00,0x66,0x3C,0xFF,0x3C,0x66,0x00,0x00  ; '*'
DB 0x00,0x0C,0x0C,0x3F,0x0C,0x0C,0x00,0x00  ; '+'
DB 0x00,0x00,0x00,0x00,0x00,0x0C,0x0C,0x06  ; ','
DB 0x00,0x00,0x00,0x3F,0x00,0x00,0x00,0x00  ; '-'
DB 0x00,0x00,0x00,0x00,0x00,0x0C,0x0C,0x00  ; '.'
DB 0x60,0x30,0x18,0x0C,0x06,0x03,0x01,0x00  ; '/'
DB 0x3E,0x63,0x73,0x7B,0x6F,0x67,0x3E,0x00  ; '0'
DB 0x0C,0x0E,0x0C,0x0C,0x0C,0x0C,0x3F,0x00  ; '1'
DB 0x1E,0x33,0x30,0x1C,0x06,0x33,0x3F,0x00  ; '2'
DB 0x1E,0x33,0x30,0x1C,0x30,0x33,0x1E,0x00  ; '3'
DB 0x38,0x3C,0x36,0x33,0x7F,0x30,0x78,0x00  ; '4'
DB 0x3F,0x03,0x1F,0x30,0x30,0x33,0x1E,0x00  ; '5'
DB 0x1C,0x06,0x03,0x1F,0x33,0x33,0x1E,0x00  ; '6'
DB 0x3F,0x33,0x30,0x18,0x0C,0x0C,0x0C,0x00  ; '7'
DB 0x1E,0x33,0x33,0x1E,0x33,0x33,0x1E,0x00  ; '8'
DB 0x1E,0x33,0x33,0x3E,0x30,0x18,0x0E,0x00  ; '9'
DB 0x00,0x0C,0x0C,0x00,0x00,0x0C,0x0C,0x00  ; ':'
DB 0x00,0x0C,0x0C,0x00,0x00,0x0C,0x0C,0x06  ; ';'
DB 0x18,0x0C,0x06,0x03,0x06,0x0C,0x18,0x00  ; '<'
DB 0x00,0x00,0x3F,0x00,0x00,0x3F,0x00,0x00  ; '='
DB 0x06,0x0C,0x18,0x30,0x18,0x0C,0x06,0x00  ; '>'
DB 0x1E,0x33,0x30,0x18,0x0C,0x00,0x0C,0x00  ; '?'
DB 0x3E,0x63,0x7B,0x7B,0x7B,0x03,0x1E,0x00  ; '@'
DB 0x0C,0x1E,0x33,0x33,0x3F,0x33,0x33,0x00  ; 'A'
DB 0x3F,0x66,0x66,0x3E,0x66,0x66,0x3F,0x00  ; 'B'
DB 0x3C,0x66,0x03,0x03,0x03,0x66,0x3C,0x00  ; 'C'
DB 0x1F,0x36,0x66,0x66,0x66,0x36,0x1F,0x00  ; 'D'
DB 0x7F,0x46,0x16,0x1E,0x16,0x46,0x7F,0x00  ; 'E'
DB 0x7F,0x46,0x16,0x1E,0x16,0x06,0x0F,0x00  ; 'F'
DB 0x3C,0x66,0x03,0x03,0x73,0x66,0x7C,0x00  ; 'G'
DB 0x33,0x33,0x33,0x3F,0x33,0x33,0x33,0x00  ; 'H'
DB 0x1E,0x0C,0x0C,0x0C,0x0C,0x0C,0x1E,0x00  ; 'I'
DB 0x78,0x30,0x30,0x30,0x33,0x33,0x1E,0x00  ; 'J'
DB 0x67,0x66,0x36,0x1E,0x36,0x66,0x67,0x00  ; 'K'
DB 0x0F,0x06,0x06,0x06,0x46,0x66,0x7F,0x00  ; 'L'
DB 0x63,0x77,0x7F,0x7F,0x6B,0x63,0x63,0x00  ; 'M'
DB 0x63,0x67,0x6F,0x7B,0x73,0x63,0x63,0x00  ; 'N'
DB 0x1C,0x36,0x63,0x63,0x63,0x36,0x1C,0x00  ; 'O'
DB 0x3F,0x66,0x66,0x3E,0x06,0x06,0x0F,0x00  ; 'P'
DB 0x1E,0x33,0x33,0x33,0x3B,0x1E,0x38,0x00  ; 'Q'
DB 0x3F,0x66,0x66,0x3E,0x36,0x66,0x67,0x00  ; 'R'
DB 0x1E,0x33,0x07,0x0E,0x38,0x33,0x1E,0x00  ; 'S'
DB 0x3F,0x2D,0x0C,0x0C,0x0C,0x0C,0x1E,0x00  ; 'T'
DB 0x33,0x33,0x33,0x33,0x33,0x33,0x3F,0x00  ; 'U'
DB 0x33,0x33,0x33,0x33,0x33,0x1E,0x0C,0x00  ; 'V'
DB 0x63,0x63,0x63,0x6B,0x7F,0x77,0x63,0x00  ; 'W'
DB 0x63,0x63,0x36,0x1C,0x1C,0x36,0x63,0x00  ; 'X'
DB 0x33,0x33,0x33,0x1E,0x0C,0x0C,0x1E,0x00  ; 'Y'
DB 0x7F,0x63,0x31,0x18,0x4C,0x66,0x7F,0x00  ; 'Z'
DB 0x1E,0x06,0x06,0x06,0x06,0x06,0x1E,0x00  ; '['
DB 0x03,0x06,0x0C,0x18,0x30,0x60,0x40,0x00  ; '\'
DB 0x1E,0x18,0x18,0x18,0x18,0x18,0x1E,0x00  ; ']'
DB 0x08,0x1C,0x36,0x63,0x00,0x00,0x00,0x00  ; '^'
DB 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xFF  ; '_'
DB 0x0C,0x0C,0x18,0x00,0x00,0x00,0x00,0x00  ; '`'
DB 0x00,0x00,0x1E,0x30,0x3E,0x33,0x6E,0x00  ; 'a'
DB 0x07,0x06,0x06,0x3E,0x66,0x66,0x3B,0x00  ; 'b'
DB 0x00,0x00,0x1E,0x33,0x03,0x33,0x1E,0x00  ; 'c'
DB 0x38,0x30,0x30,0x3E,0x33,0x33,0x6E,0x00  ; 'd'
DB 0x00,0x00,0x1E,0x33,0x3F,0x03,0x1E,0x00  ; 'e'
DB 0x1C,0x36,0x06,0x0F,0x06,0x06,0x0F,0x00  ; 'f'
DB 0x00,0x00,0x6E,0x33,0x33,0x3E,0x30,0x1F  ; 'g'
DB 0x07,0x06,0x36,0x6E,0x66,0x66,0x67,0x00  ; 'h'
DB 0x0C,0x00,0x0E,0x0C,0x0C,0x0C,0x1E,0x00  ; 'i'
DB 0x30,0x00,0x30,0x30,0x30,0x33,0x33,0x1E  ; 'j'
DB 0x07,0x06,0x66,0x36,0x1E,0x36,0x67,0x00  ; 'k'
DB 0x0E,0x0C,0x0C,0x0C,0x0C,0x0C,0x1E,0x00  ; 'l'
DB 0x00,0x00,0x33,0x7F,0x7F,0x6B,0x63,0x00  ; 'm'
DB 0x00,0x00,0x1F,0x33,0x33,0x33,0x33,0x00  ; 'n'
DB 0x00,0x00,0x1E,0x33,0x33,0x33,0x1E,0x00  ; 'o'
DB 0x00,0x00,0x3B,0x66,0x66,0x3E,0x06,0x0F  ; 'p'
DB 0x00,0x00,0x6E,0x33,0x33,0x3E,0x30,0x78  ; 'q'
DB 0x00,0x00,0x3B,0x6E,0x66,0x06,0x0F,0x00  ; 'r'
DB 0x00,0x00,0x3E,0x03,0x1E,0x30,0x1F,0x00  ; 's'
DB 0x08,0x0C,0x3E,0x0C,0x0C,0x2C,0x18,0x00  ; 't'
DB 0x00,0x00,0x33,0x33,0x33,0x33,0x6E,0x00  ; 'u'
DB 0x00,0x00,0x33,0x33,0x33,0x1E,0x0C,0x00  ; 'v'
DB 0x00,0x00,0x63,0x6B,0x7F,0x7F,0x36,0x00  ; 'w'
DB 0x00,0x00,0x63,0x36,0x1C,0x36,0x63,0x00  ; 'x'
DB 0x00,0x00,0x33,0x33,0x33,0x3E,0x30,0x1F  ; 'y'
DB 0x00,0x00,0x3F,0x19,0x0C,0x26,0x3F,0x00  ; 'z'
DB 0x38,0x0C,0x0C,0x07,0x0C,0x0C,0x38,0x00  ; '{'
DB 0x18,0x18,0x18,0x00,0x18,0x18,0x18,0x00  ; '|'
DB 0x07,0x0C,0x0C,0x38,0x0C,0x0C,0x07,0x00  ; '}'
DB 0x6E,0x3B,0x00,0x00,0x00,0x00,0x00,0x00  ; '~'
