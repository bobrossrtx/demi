; text.asm — glyph rendering: built-in 8x8 + GFNT dispatch, measurement
;
; font_id 0 = built-in 8x8 monospace (public-domain font8x8, below).
; font_id 1-4 = GFNT registry slots — rendering delegated to
; gfx_gfnt_char (font.asm, included BEFORE this module: backward
; reference, unaffected by the DASM rel32 drift).
;
; All glyph pixels are clipped per-pixel against the state clip rect.
; The fb is read from state+4 (v2 layout).
;
; Labels prefixed per-function (no local labels in DASM).

.text
; ---------------------------------------------------------------------------
; gfx.font_char(state_vm, x, y, ch) -> advance (8 for built-in)
; Dispatch: state.font_id ([state+40]) != 0 -> gfx_gfnt_char (font.asm).
; NOTE: the dispatch reads the font_id dword BEFORE translating RDI —
; the dword is at a fixed VM offset from the untranslated pointer, and
; both paths re-translate as needed. Actually: translate FIRST, then
; dispatch — the host pointer works for both paths.
.global gfx_font_char
gfx_font_char:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    PUSH R13
    PUSH R14
    SUB RSP, 96
    MOV RBX, RDI
    ADD RBX, R15             ; state (host)
    ; dispatch on state.font_id
    MOV EAX, dword [RBX+40]
    TEST EAX, EAX
    JNZ gfx_font_char_gfnt
    JMP gfx_font_char_builtin
gfx_font_char_gfnt:
    ; proper tail call: unwind this frame first so gfnt_char's RET
    ; lands on OUR caller's return address, not on our saved registers
    MOV RDI, RDI
    ADD RDI, R15             ; gfnt renderer expects the host address
    ADD RSP, 96
    POP R14
    POP R13
    POP RBX
    POP RBP
    JMP gfx_gfnt_char
gfx_font_char_builtin:
    ; v2 fields: fb=4, w=8, h=12, fg=16, clip 24/28/32/36
    ; (RBX already = state host)
    MOV R8d, dword [RBX+4]   ; fb
    MOV R9d, dword [RBX+8]   ; w
    MOV R10d, dword [RBX+12] ; h
    MOV R11d, dword [RBX+16] ; fg
    MOV R13d, dword [RBX+24] ; clip_x
    MOV R14d, dword [RBX+28] ; clip_y
    MOV RAX, dword [RBX+32]
    MOV [RBP-40], RAX        ; clip right
    MOV RAX, dword [RBX+36]
    MOV [RBP-48], RAX        ; clip bottom
    ; negative x/y would slip the unsigned 'glyph fits' tests below
    ; (x+8 wraps small) and write before the fb
    TEST RSI, RSI
    JS gfx_fcb_skip          ; x < 0
    TEST RDX, RDX
    JS gfx_fcb_skip          ; y < 0
    ; ch in 32..126?
    MOV RAX, RCX
    AND EAX, 0xFF
    CMP EAX, 32
    JL gfx_fcb_skip
    CMP EAX, 126
    JG gfx_fcb_skip
    SUB EAX, 32
    SHL EAX, 3
    LEA RCX, [gfx_font8x8]
    ADD RCX, RAX             ; glyph row base (host)
    ; glyph must fit the surface
    MOV RAX, RSI
    ADD RAX, 8
    CMP RAX, R9
    JA gfx_fcb_skip
    MOV RAX, RDX
    ADD RAX, 8
    CMP RAX, R10
    JA gfx_fcb_skip
    ; pixel cursor at (x, y)
    MOV RAX, RDX
    IMUL RAX, R9
    ADD RAX, RSI
    SHL RAX, 2
    ADD RAX, R8
    ADD RAX, R15
    MOV [RBP-16], RAX
    MOV RAX, R9
    SHL RAX, 2
    MOV [RBP-24], RAX        ; row stride
    MOV QWORD [RBP-32], 0    ; row index
    MOV QWORD [RBP-56], RDX  ; abs y
    MOV QWORD [RBP-64], RSI  ; abs x
gfx_fcb_row:
    MOV RAX, [RBP-32]
    CMP RAX, 8
    JAE gfx_fcb_done
    MOVZX RDX, byte [RCX+RAX]
    ; bit walk: LSB first — mask 0x01 grows left; the font8x8 data has
    ; bit 0 = the leftmost column of the glyph
    MOV RSI, 1               ; bit mask (0x01)
    MOV QWORD [RBP-72], 0    ; bit index -> column
gfx_fcb_px:
    CMP RSI, 256
    JE gfx_fcb_next
    TEST RDX, RSI
    JZ gfx_fcb_t
    ; clip: abs x = abs_x + bit_index, abs y = abs_y + row
    MOV RAX, [RBP-64]
    MOV RDI, [RBP-72]
    ADD RAX, RDI
    CMP RAX, R13
    JB gfx_fcb_t
    CMP RAX, [RBP-40]
    JAE gfx_fcb_t
    MOV RAX, [RBP-56]
    CMP RAX, R14
    JB gfx_fcb_t
    CMP RAX, [RBP-48]
    JAE gfx_fcb_t
    MOV RDI, [RBP-16]
    MOV dword [RDI], R11D
gfx_fcb_t:
    ADD dword [RBP-16], 4
    SHL RSI, 1
    INC QWORD [RBP-72]
    JMP gfx_fcb_px
gfx_fcb_next:
    ; cursor += stride - 32: the bit walk already advanced one row of 8
    ; pixels (32 bytes); the stride alone would double-count them.
    MOV RAX, [RBP-16]
    ADD RAX, [RBP-24]
    SUB RAX, 32
    MOV [RBP-16], RAX
    INC QWORD [RBP-32]
    INC QWORD [RBP-56]
    JMP gfx_fcb_row
gfx_fcb_skip:
gfx_fcb_done:
    MOV EAX, 8
    ADD RSP, 96
    POP R14
    POP R13
    POP RBX
    POP RBP
    RET

; ---------------------------------------------------------------------------
; gfx.font_str(state_vm, x, y, str_vm) -> x after the last glyph
.global gfx_font_str
gfx_font_str:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    SUB RSP, 24
    MOV RBX, RDI
    MOV RAX, RCX
    ADD RAX, R15
    MOV [RBP-16], RAX
    MOV [RBP-24], RSI
    MOV [RBP-32], RDX
gfx_fs_char:
    MOV RAX, [RBP-16]
    MOVZX RCX, byte [RAX]
    TEST RCX, RCX
    JZ gfx_fs_done
    MOV RDI, RBX
    MOV RSI, [RBP-24]
    MOV RDX, [RBP-32]
    CALL gfx_font_char
    ADD [RBP-24], RAX        ; advance-aware
    INC QWORD [RBP-16]
    JMP gfx_fs_char
gfx_fs_done:
    MOV RAX, [RBP-24]
    ADD RSP, 24
    POP RBX
    POP RBP
    RET

; ---------------------------------------------------------------------------
; gfx.text_width(state_vm, str_vm) -> pixel width
.global gfx_text_width
gfx_text_width:
    MOV RAX, RCX
    ADD RAX, R15
    XOR RCX, RCX
gfx_tw_loop:
    MOVZX RDX, byte [RAX]
    TEST RDX, RDX
    JZ gfx_tw_done
    INC RCX
    INC RAX
    JMP gfx_tw_loop
gfx_tw_done:
    SHL RCX, 3
    MOV RAX, RCX
    RET

.data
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


; ---- GFNT registry + renderer (merged from font.asm) ----
.equ GF_MAGIC,  0x544E4647
.equ GF_VERSION, 1

.equ FR_SIZE,   32                 ; registry entry size
.equ FR_ADDR,   0
.equ FR_GW,     4
.equ FR_GH,     6
.equ FR_FIRST,  8
.equ FR_COUNT,  10
.equ FR_FLAGS,  12
.equ FR_BPR,    14
.equ FR_DOFF,   16
.equ FR_WOFF,   20

.equ GF_SLOTS,  4

.bss
gfx_font_reg:
.resb 128

.data
; built-in font descriptor (slot 0 semantics, used by text.asm directly)
gfx_font8x8_first:  .word 32
gfx_font8x8_count:  .word 95

.text
; ---------------------------------------------------------------------------
; gfx.font_load(state_vm, gfnt_vm) -> slot id (1..4), -1 invalid, -2 full
; Validates the GFNT header and registers it in a free slot. The state
; arg is unused today (kept for signature stability).
.global gfx_font_load
; gfx_font_load(state_vm, gfnt_vm) -> slot id (1..4), -1 invalid, -2 full
; Stack: -8 gfnt host addr, -16 state host addr, -24 bpr
; gfx.font_load(state_vm, gfnt_vm) -> slot id (1..4), -1 invalid, -2 full
; Validates the GFNT header and registers it in a free slot. Locals:
;   [RBP-16] gfnt VM addr, [RBP-24] bpr. Saved RBX stays at [RBP-8].
.global gfx_font_load
gfx_font_load:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    SUB RSP, 32
    MOV [RBP-16], RSI         ; gfnt (VM)
    ; magic + version
    MOV RBX, RSI
    ADD RBX, R15              ; gfnt host addr
    MOV EAX, dword [RBX]
    CMP EAX, GF_MAGIC
    JNE gfx_fl_invalid
    MOV EAX, dword [RBX+4]
    CMP EAX, GF_VERSION
    JNE gfx_fl_invalid
    ; dims: gw, gh in 1..32
    MOVZX R9D, word [RBX+8]
    MOVZX R10D, word [RBX+10]
    TEST R9D, R9D
    JZ gfx_fl_invalid
    CMP R9D, 32
    JA gfx_fl_invalid
    TEST R10D, R10D
    JZ gfx_fl_invalid
    CMP R10D, 32
    JA gfx_fl_invalid
    ; bpr = (gw + 7) >> 3
    LEA R8D, [R9D+7]
    SHR R8D, 3
    MOV [RBP-24], R8D
    ; data_size == count * gh * bpr
    MOVZX R11D, word [RBX+14]
    MOV EAX, R8D
    IMUL EAX, R10D
    IMUL EAX, R11D
    MOV R11D, dword [RBX+20]
    CMP EAX, R11D
    JNE gfx_fl_invalid
    ; find a free slot
    LEA RCX, [gfx_font_reg]
    XOR R9, R9
gfx_fl_find:
    CMP R9, 4
    JAE gfx_fl_full
    CMP dword [RCX], 0
    JE gfx_fl_found
    INC R9
    ADD RCX, 32
    JMP gfx_fl_find
gfx_fl_found:
    ; fill the 32-byte registry entry (the find loop clobbered R9-R11)
    MOV RAX, [RBP-16]
    MOV [RCX], RAX           ; addr = gfnt VM
    MOVZX EAX, word [RBX+8]
    MOV [RCX+4], AX          ; gw
    MOVZX EAX, word [RBX+10]
    MOV [RCX+6], AX          ; gh
    MOVZX EAX, word [RBX+12]
    MOV [RCX+8], AX          ; first
    MOVZX EAX, word [RBX+14]
    MOV [RCX+10], AX         ; count
    MOVZX EAX, word [RBX+16]
    MOV [RCX+12], AX         ; flags
    MOV EAX, [RBP-24]
    MOV [RCX+14], AX         ; bpr
    ; data_off = 24 + (flags&1 ? count : 0); width_off = flags&1 ? 24 : 0
    MOVZX R9D, word [RBX+16]
    MOV RAX, 24
    XOR RDI, RDI
    TEST R9D, 1
    JZ gfx_fl_noff
    MOVZX RDI, word [RBX+14]
    ADD RAX, RDI
    MOV RDI, 24
gfx_fl_noff:
    MOV [RCX+16], EAX
    MOV [RCX+20], EDI
    ; return slot id = index + 1
    LEA EAX, [R9D+1]
    JMP gfx_fl_ret
gfx_fl_full:
    MOV EAX, 2
    NEG EAX
    JMP gfx_fl_ret
gfx_fl_invalid:
    MOV EAX, 1
    NEG EAX
gfx_fl_ret:
    ADD RSP, 32
    POP RBX
    POP RBP
    RET

; ---------------------------------------------------------------------------
; gfx.font_free(state_vm, slot) -> 0 freed, -1 bad slot (0 = built-in).
.global gfx_font_free
gfx_font_free:
    ; slot: ESI; 1..4 valid
    TEST ESI, ESI
    JZ gfx_ff_bad
    CMP ESI, GF_SLOTS
    JA gfx_ff_bad
    LEA RCX, [gfx_font_reg]
    DEC ESI
    IMUL ESI, ESI, FR_SIZE
    ADD RCX, RSI
    CMP dword [RCX], 0
    JE gfx_ff_bad
    MOV dword [RCX], 0
    XOR EAX, EAX
    RET
gfx_ff_bad:
    MOV EAX, 1
    NEG EAX
    RET

; ---------------------------------------------------------------------------
; gfx.font_info(state_vm, slot, out_vm) -> 0 ok, -1 bad slot
; Writes gw, gh, first, count as 4 dwords to out_vm:
; gw, gh, first, count) to out_vm for the caller.
.global gfx_font_info
; gfx_font_info(state_vm, slot, out_vm) -> 0 ok, -1 bad slot
; Writes gw, gh, first, count as 4 dwords to out_vm.
; Args: RDI = state, ESI = slot, RDX = out.
; slot 0 = built-in 8x8 (gw=8, gh=8, first=32, count=95).
.global gfx_font_info
gfx_font_info:
    PUSH RBX
    ; out host address
    MOV RBX, RDX
    ADD RBX, R15
    ; slot 0: built-in
    TEST ESI, ESI
    JZ gfx_fi_builtin
    CMP ESI, 4
    JA gfx_fi_bad
    ; registry entry
    LEA RCX, [gfx_font_reg]
    DEC ESI
    IMUL ESI, ESI, 32
    ADD RCX, RSI
    CMP dword [RCX], 0
    JE gfx_fi_bad
    MOVZX EAX, word [RCX+4]
    MOV dword [RBX], EAX      ; gw
    MOVZX EAX, word [RCX+6]
    MOV dword [RBX+4], EAX    ; gh
    MOVZX EAX, word [RCX+8]
    MOV dword [RBX+8], EAX    ; first
    MOVZX EAX, word [RCX+10]
    MOV dword [RBX+12], EAX   ; count
    XOR EAX, EAX
    POP RBX
    RET
gfx_fi_builtin:
    MOV dword [RBX], 8
    MOV dword [RBX+4], 8
    MOV dword [RBX+8], 32
    MOV dword [RBX+12], 95
    XOR EAX, EAX
    POP RBX
    RET
gfx_fi_bad:
    MOV EAX, 1
    NEG EAX
    POP RBX
    RET

.global gfx_font_select
gfx_font_select:
    PUSH RBX
    MOV RBX, RDI
    ADD RBX, R15
    TEST ESI, ESI
    JZ gfx_fs_ok0
    CMP ESI, GF_SLOTS
    JA gfx_fs_bad
    ; validate the slot's registry entry (slot id = ESI, index = ESI-1)
    MOV R10D, ESI
    DEC R10D
    IMUL R10D, R10D, 32
    LEA RCX, [gfx_font_reg]
    ADD RCX, R10
    CMP dword [RCX], 0
    JE gfx_fs_bad
gfx_fs_ok0:
    MOV dword [RBX+40], ESI  ; state.font_id = slot (ESI preserved)
    XOR EAX, EAX
    POP RBX
    RET
gfx_fs_bad:
    MOV EAX, 1
    NEG EAX
    POP RBX
    RET

; ---------------------------------------------------------------------------
; gfx.font_clear_registry(state_vm) — free all GFNT slots (not the
; built-in). Used by tests.
.global gfx_font_clear_registry
gfx_font_clear_registry:
    PUSH RCX
    LEA RCX, [gfx_font_reg]
    MOV R8, 0
gfx_fcr_loop:
    MOV dword [RCX], 0
    ADD RCX, FR_SIZE
    INC R8
    CMP R8, GF_SLOTS
    JB gfx_fcr_loop
    XOR EAX, EAX
    POP RCX
    RET

; ---------------------------------------------------------------------------
; gfx_gfnt_char(state_vm, x, y, ch) -> advance
; Internal: renders one glyph from the GFNT slot named by state.font_id
; (1..4). Per-pixel clipped; returns the advance (width table entry or
; gw). Called by gfx_font_char when font_id != 0. Stack frame: locals at
; rbp-8(saved rbx) .. rbp-72.
.global gfx_gfnt_char
; Stack layout (rbp-relative): -8 saved RBX, locals -16..-112.
;   -16 pixel cursor   -24 fb row stride   -32 clip right   -40 clip bottom
;   -48 advance        -56 glyph index     -64 ch           -72 gh
;   -80 glyph row base -88 row index       -96 bpr
;   -104 abs x         -112 abs y
gfx_gfnt_char:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    PUSH R12
    PUSH R13
    PUSH R14
    SUB RSP, 184
    MOV RBX, RDI             ; state (host)
    MOV [RBP-64], RCX        ; ch
    ; registry entry for state.font_id (1..4)
    MOV EAX, dword [RBX+40]
    DEC EAX
    IMUL EAX, EAX, 32
    LEA R9, [gfx_font_reg]
    ADD R9, RAX              ; R9 = registry entry (kept: only R10/R11 clobbered below are reloaded)
    ; glyph index = ch - first, unsigned-checked against count
    MOV EAX, [RBP-64]
    AND EAX, 0xFF
    MOVZX R10D, word [R9+8]
    SUB EAX, R10D
    MOVZX R10D, word [R9+10]
    CMP EAX, R10D
    JAE gfx_gfnt_skip
    MOV [RBP-56], RAX
    ; dims
    MOVZX R8D, word [R9+4]   ; gw
    MOVZX R11D, word [R9+6]  ; gh
    MOV [RBP-72], R11
    MOVZX EAX, word [R9+14]  ; bpr
    MOV [RBP-96], RAX
    MOV R12d, dword [RBX+16] ; fg
    ; glyph row base (host) = addr + data_off + index*gh*bpr
    MOV RCX, dword [R9]
    ADD RCX, R15
    ADD RCX, [R9+16]         ; + data_off (24 for monospace)
    MOV EAX, dword [RBP-96]
    IMUL EAX, R11D
    MOV RDI, dword [RBP-56]
    IMUL EAX, RDI
    ADD RCX, RAX
    MOV [RBP-80], RCX
    ; advance: width table entry or gw
    MOV RAX, dword [R9+20]
    TEST RAX, RAX
    JZ gfx_gfnt_mono
    MOV RCX, dword [R9]
    ADD RCX, R15
    ADD RCX, RAX             ; width table at addr + width_off
    ADD RCX, [RBP-56]
    MOVZX EAX, byte [RCX]
    JMP gfx_gfnt_adv
gfx_gfnt_mono:
    MOV EAX, R8D
gfx_gfnt_adv:
    MOV [RBP-48], RAX
    ; keep gw for the box check before the surface reload overwrites R8
    MOV [RBP-120], R8
    ; clip + surface
    MOV R8d, dword [RBX+4]
    MOV R9d, dword [RBX+8]
    MOV R10d, dword [RBX+12]
    MOV R11d, dword [RBX+16]
    MOV R13d, dword [RBX+24]
    MOV R14d, dword [RBX+28]
    MOV RAX, dword [RBX+32]
    MOV [RBP-32], RAX
    MOV RAX, dword [RBX+36]
    MOV [RBP-40], RAX
    ; glyph box must fit the surface
    MOV RAX, RSI
    ADD RAX, [RBP-120]       ; + gw
    CMP RAX, R9
    JA gfx_gfnt_skip
    MOV RAX, RDX
    ADD RAX, [RBP-72]
    CMP RAX, R10
    JA gfx_gfnt_skip
    ; pixel cursor at (x, y)
    MOV RAX, RDX
    IMUL RAX, R9
    ADD RAX, RSI
    SHL RAX, 2
    ADD RAX, R8
    ADD RAX, R15
    MOV [RBP-16], RAX
    MOV RAX, R9
    SHL RAX, 2
    MOV [RBP-24], RAX        ; fb row stride
    MOV QWORD [RBP-88], 0    ; row index
    MOV [RBP-112], RDX       ; abs y = y (stack slot; updated per row)
    MOV [RBP-136], RSI       ; abs x origin (per-column adds read this)
    MOV QWORD [RBP-144], 0   ; column
gfx_gfnt_row:
    MOV RAX, [RBP-88]
    CMP RAX, [RBP-72]
    JAE gfx_gfnt_done
    ; row bits base = glyph_base + row * bpr
    MOV RCX, [RBP-80]
    MOV EAX, dword [RBP-88]
    MOV RDI, dword [RBP-96]
    IMUL EAX, RDI
    ADD RCX, RAX
    MOV QWORD [RBP-56], RCX  ; (borrow the index slot after use)
    MOV RAX, [RBP-88]
    MOV [RBP-56], RAX        ; re-save row index (clobbered slot reused)
    MOV QWORD [RBP-104], 0   ; column
gfx_gfnt_col:
    MOV RAX, [RBP-104]
    CMP RAX, [RBP-120]       ; col < gw (R8 was reloaded with fb)
    JAE gfx_gfnt_nextrow
    ; bit test: byte = bits[col >> 3], bit = 7 - (col & 7)
    MOV RCX, [RBP-80]
    MOV EAX, dword [RBP-88]
    MOV RDI, dword [RBP-96]
    IMUL EAX, RDI
    ADD RCX, RAX             ; bits + row*bpr
    MOV RAX, [RBP-104]
    SHR RAX, 3
    ADD RCX, RAX
    MOVZX EDX, byte [RCX]
    MOV RAX, [RBP-104]
    AND EAX, 7
    MOV ECX, EAX             ; shift count in CL (data lives in EDX)
    SHL EDX, CL
    AND EDX, 128             ; MSB-first: column 0 = bit 7 of the row byte
    JZ gfx_gfnt_transparent
    ; clip: abs x = x + col, abs y = y + row
    MOV R14d, dword [RBX+28]
    MOV RAX, RSI
    ADD RAX, [RBP-104]
    CMP RAX, R13
    JB gfx_gfnt_transparent
    CMP RAX, [RBP-32]
    JAE gfx_gfnt_transparent
    MOV RAX, [RBP-112]
    CMP RAX, R14
    JB gfx_gfnt_transparent
    CMP RAX, [RBP-40]
    JAE gfx_gfnt_transparent
    MOV RCX, [RBP-16]
    MOV dword [RCX], R12D
gfx_gfnt_transparent:
    ADD dword [RBP-16], 4
    INC QWORD [RBP-104]
    JMP gfx_gfnt_col
gfx_gfnt_nextrow:
    ; cursor += stride - gw*4: the bit walk already advanced one row
    ; of pixels; the full stride would double-count them
    MOV RAX, [RBP-16]
    ADD RAX, [RBP-24]
    MOV RDI, [RBP-120]       ; gw
    SHL RDI, 2
    SUB RAX, RDI
    MOV [RBP-16], RAX
    INC QWORD [RBP-88]
    INC QWORD [RBP-112]
    JMP gfx_gfnt_row
gfx_gfnt_done:
    MOV RAX, [RBP-48]
    ADD RSP, 184
    POP R14
    POP R13
    POP R12
    POP RBX
    POP RBP
    RET
gfx_gfnt_skip:
    MOV RAX, [RBP-48]
    ADD RSP, 184
    POP R14
    POP R13
    POP R12
    POP RBX
    POP RBP
    RET
