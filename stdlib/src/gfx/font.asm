; font.asm — GFNT font registry: load, validate, select, free
;
; GFNT binary format (little-endian):
;   [0]  u32 magic 'GFNT' = 0x544E4647
;   [4]  u32 version = 1
;   [8]  u16 glyph_w   (1..32)
;   [10] u16 glyph_h   (1..32)
;   [12] u16 first_code (first ASCII code covered)
;   [14] u16 count     (number of glyphs)
;   [16] u16 flags     bit 0 = has width table (u8 per glyph)
;   [18] u16 reserved
;   [20] u32 data_size (bytes of bitmap data)
;   [24] ... width table (count bytes, if flags bit 0)
;   ...  bitmap data: count * glyph_h * BPR bytes; BPR = ceil(glyph_w/8);
;        row-major, bits MSB-first from the left pixel.
;
; Registry: 4 slots of 32 bytes in .bss. Slot 0 is the built-in 8x8 font
; (handled inside text.asm by font_id == 0; slots 1..4 hold GFNT fonts).
; Registry entry (32 bytes):
;   [0]  u32 addr      VM address of the GFNT header
;   [4]  u16 gw  [6] u16 gh  [8] u16 first  [10] u16 count
;   [12] u16 flags [14] u16 bpr
;   [16] u32 data_off  offset from addr to bitmap data
;   [20] u32 width_off offset to the width table (0 = monospace)
;   [24] u32 reserved x2
;
; The state block's font_id selects the font for font_char/font_str/
; text_width. font_id 0 = built-in 8x8; 1..4 = registry slots.
;
; Validation (gfx_font_load): magic, version, dims in range, count in
; range, data_size consistent with count*gh*bpr. Returns the slot id or
; -1 (invalid) / -2 (no free slot).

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
gfx_font_load:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    SUB RSP, 32
    MOV [RBP-8], RSI         ; gfnt (VM)
    MOV [RBP-16], RDI        ; state (VM)
    ; stage 1 via the state's reserved slot (RDI = state VM addr)
    MOV RAX, RDI
    ADD RAX, R15
    MOV dword [RAX+60], 1
    MOV RBX, RSI
    ADD RBX, R15             ; RBX = gfnt host addr
    ; magic + version
    MOV EAX, dword [RBX]
    MOV RCX, [RBP-16]
    ADD RCX, R15
    MOV dword [RCX+64], EAX
    MOV dword [RCX+68], 2    ; stage 2 = magic read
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
    CMP dword [RBX+20], EAX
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
    ; reload fields from the GFNT header (RBX = host addr; the find loop
    ; clobbered R9-R11)
    MOV EAX, dword [RBP-8]
    MOV dword [RCX], EAX     ; addr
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
    MOV EAX, dword [RBP-24]
    MOV [RCX+14], AX         ; bpr
    ; data_off = 24 + (flags&1 ? count : 0); width_off = flags&1 ? 24 : 0
    MOVZX R9D, word [RBX+16]
    MOV RAX, 24
    MOV RDI, 0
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
gfx_fl_invalid:
    POP RDI
    MOV RAX, RDI
    ADD RAX, R15
    MOV dword [RAX+72], 99   ; stage 99 = invalid
    POP RBX
    MOV EAX, 1
    NEG EAX
    RET
gfx_fl_full:
    MOV EAX, 2
    NEG EAX
    POP RBX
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
    SUB RSP, 160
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
    ADD RCX, RAX
    ADD RCX, [RBP-56]
    MOVZX EAX, byte [RCX]
    JMP gfx_gfnt_adv
gfx_gfnt_mono:
    MOV EAX, R8D
gfx_gfnt_adv:
    MOV [RBP-48], RAX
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
    ADD RAX, R8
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
    CMP RAX, R8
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
    MOVZX ECX, byte [RCX]
    MOV RAX, [RBP-104]
    AND EAX, 7
    XOR R14, R14
    SUB R14, RAX
    ADD R14, 7
    SHR ECX, CL
    AND ECX, 1
    JZ gfx_gfnt_transparent
    ; clip: abs x = x + col, abs y = y + row (R14 was clobbered by the
    ; shift above — reload clip_y from the state)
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
    MOV RAX, [RBP-16]
    ADD RAX, [RBP-24]
    MOV [RBP-16], RAX
    INC QWORD [RBP-88]
    INC QWORD [RBP-112]
    JMP gfx_gfnt_row
gfx_gfnt_done:
    MOV RAX, [RBP-48]
    ADD RSP, 160
    POP RBX
    POP RBP
    RET
gfx_gfnt_skip:
    MOV RAX, [RBP-48]
    ADD RSP, 160
    POP RBX
    POP RBP
    RET
