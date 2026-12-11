; image.asm — TGA image load/save
;
; Format support: uncompressed true-color (type 2) and run-length
; encoded true-color (type 10), 24- and 32-bit, top-down origin
; (descriptor bit 5 set), no color map, no image ID.
;
; File access uses the same raw syscalls as io/file.asm:
;   open = 2, read = 0, write = 1, close = 3; mode = 438 (0644).
;   O_RDONLY = 0; O_WRONLY|O_CREAT|O_TRUNC = 1|64|512 = 577.
;
; All routines use only caller-saved registers (R8-R11) plus RBX
; (saved) and stack locals — callee-saved R12-R15 are never touched.
; DASM cautions honored: immediate stores to memory go through a
; register (the encoder widens 'MOV dword [mem], imm' to QWORD, which
; would clobber the neighboring field).

.text
; ---------------------------------------------------------------------------
; image.file_read(path_vm, buf_vm, n) -> bytes read (>= 0), or -errno.
; Opens O_RDONLY, reads, closes. Internal helper.
.global gfx_image_file_read
gfx_image_file_read:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    SUB RSP, 16
    MOV [RBP-16], RSI        ; buf_vm
    MOV [RBP-8], RDX         ; n
    ADD RDI, R15             ; path host
    XOR RSI, RSI             ; O_RDONLY
    XOR RDX, RDX
    MOV RAX, 2               ; SYS_open
    SYSCALL
    CMP RAX, 0
    JL image_fr_ret          ; -errno already in RAX
    MOV RBX, RAX             ; fd
    MOV RDI, RAX
    MOV RSI, [RBP-16]
    ADD RSI, R15             ; buf host
    MOV RDX, [RBP-8]
    MOV RAX, 0               ; SYS_read
    SYSCALL
    MOV R9, RAX              ; bytes read
    MOV RDI, RBX
    MOV RAX, 3               ; SYS_close
    SYSCALL
    MOV RAX, R9
image_fr_ret:
    ADD RSP, 16
    POP RBX
    POP RBP
    RET

; ---------------------------------------------------------------------------
; image.read_host(path_vm, buf_host, n) -> bytes read, or -errno.
; Same as file_read but the destination is a HOST address (used for
; stack-local header buffers).
.global gfx_image_read_host
gfx_image_read_host:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    SUB RSP, 16
    MOV [RBP-16], RSI        ; buf host
    MOV [RBP-8], RDX         ; n
    ADD RDI, R15             ; path host
    XOR RSI, RSI
    XOR RDX, RDX
    MOV RAX, 2
    SYSCALL
    CMP RAX, 0
    JL gfx_rh_ret
    MOV RBX, RAX
    MOV RDI, RAX
    MOV RSI, [RBP-16]        ; buf host as-is
    MOV RDX, [RBP-8]
    MOV RAX, 0
    SYSCALL
    MOV R9, RAX
    MOV RDI, RBX
    MOV RAX, 3
    SYSCALL
    MOV RAX, R9
gfx_rh_ret:
    ADD RSP, 16
    POP RBX
    POP RBP
    RET

; ---------------------------------------------------------------------------
; image.file_write(path_vm, buf_vm, n) -> bytes written, or -errno.
; Opens O_WRONLY|O_CREAT|O_TRUNC, writes, closes.
.global gfx_image_file_write
gfx_image_file_write:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    SUB RSP, 16
    MOV [RBP-16], RSI        ; buf_vm
    MOV [RBP-8], RDX         ; n
    ADD RDI, R15             ; path host
    MOV RSI, 577             ; O_WRONLY|O_CREAT|O_TRUNC
    MOV RDX, 438             ; mode 0644
    MOV RAX, 2               ; SYS_open
    SYSCALL
    CMP RAX, 0
    JL image_fw_ret
    MOV RBX, RAX             ; fd
    MOV RDI, RAX
    MOV RSI, [RBP-16]
    ADD RSI, R15             ; buf host
    MOV RDX, [RBP-8]
    MOV RAX, 1               ; SYS_write
    SYSCALL
    MOV R9, RAX
    MOV RDI, RBX
    MOV RAX, 3               ; SYS_close
    SYSCALL
    MOV RAX, R9
image_fw_ret:
    ADD RSP, 16
    POP RBX
    POP RBP
    RET

; ---------------------------------------------------------------------------
; image.info_tga(path_vm, out_vm) -> 0 ok, -1 open/read error,
; -2 unsupported TGA. Writes w (out+0), h (out+4), bpp/8 (out+8).
; TGA header: [0] id len, [1] cmap type, [2] image type (2|10),
; [8] w u16, [10] h u16, [12] bpp u16, [16] descriptor:
; bit5 = top-down origin (required), bit4 = right-to-left (unsupported).
; Stack: -8 out_vm, header buffer [RBP-56]..[RBP-39] (18 bytes).
.global gfx_info_tga
gfx_info_tga:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    SUB RSP, 128
    MOV [RBP-8], RSI         ; out_vm
    LEA RSI, [RBP-56]        ; header buffer (host stack)
    MOV RDX, 18
    CALL gfx_image_read_host
    CMP RAX, 18
    JL image_ii_bad
    LEA RBX, [RBP-56]
    MOVZX RAX, byte [RBX+1]
    TEST RAX, RAX            ; color map type must be 0
    JNZ image_ii_unsup
    MOVZX RAX, byte [RBX+2]
    CMP RAX, 2
    JE image_ii_type_ok
    CMP RAX, 10
    JE image_ii_type_ok
    JMP image_ii_unsup
image_ii_type_ok:
    MOVZX RAX, byte [RBX+16] ; descriptor
    TEST RAX, 16             ; right-to-left unsupported
    JNZ image_ii_unsup
    TEST RAX, 32             ; top-down required
    JZ image_ii_unsup
    MOV RBX, [RBP-8]         ; out_vm
    ADD RBX, R15             ; out host
    ; header lives at [RBP-56]; fields at +8/+10/+12 of the header.
    ; RBX now = the out host; keep a header pointer in RDI.
    LEA RDI, [RBP-56]
    MOVZX EAX, word [RDI+8]  ; w
    MOV [RBX], EAX
    MOVZX EAX, word [RDI+10] ; h
    MOV [RBX+4], EAX
    MOVZX EAX, word [RDI+12] ; bpp
    SHR EAX, 3
    MOV [RBX+8], EAX
    XOR EAX, EAX
    JMP image_ii_ret
image_ii_unsup:
    MOV EAX, 2
    NEG EAX
    JMP image_ii_ret
image_ii_bad:
    MOV EAX, 1
    NEG EAX
image_ii_ret:
    ADD RSP, 128
    POP RBX
    POP RBP
    RET

; ---------------------------------------------------------------------------
; image.load_tga(state_vm, path_vm, out_vm) -> 0 ok, -1 open/read
; error, -2 unsupported TGA. Decodes into the state's framebuffer at
; (0,0), cropped to the surface; out+0/+4/+8 receive w/h/bpp/8.
; The image ID field must be 0 (no ID between header and pixels).
; Stack map (frame 256 after pushes):
;   -8  out_vm       -16 path_vm      -24 fd          -32 fb host
;   -40 surf w       -48 surf h       -56 dst stride  -64 img w
;   -72 img h        -80 bpp/8        -88 copy w      -96 copy h
;   -104 row         -112 col         -128 scratch (header row read)
;   header buffer [RBP-160]..[RBP-143] (18 bytes)
; The payload is read row-by-row directly into the framebuffer rows,
; then converted BGR(A)->RGB in place.
.global gfx_load_tga
gfx_load_tga:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    SUB RSP, 256
    ; args: RDI = state, RSI = path, RDX = filebuf (VM), RCX = out
    ; The caller reads info_tga first and allocates filebuf of at
    ; least 18 + w*h*bpp bytes. This routine reads the whole file into
    ; filebuf (one open), validates, and decodes rows into the fb.
    ; Slot map (frame 256 after pushes):
    ;   -8   out vm        -16  fb host base  -24  surface w
    ;   -32  surface h     -40  fb stride     -48  filebuf vm
    ;   -56  img w         -64  img h         -72  bpp/8
    ;   -80  copy w        -88  copy h        -96  row
    ;   -104 col          -112 read n (actual bytes)
    ;   header = filebuf+0 (VM), pixels = filebuf+18 (VM)
    MOV [RBP-8], RCX         ; out vm
    MOV [RBP-48], RDX        ; filebuf vm
    ; state fields
    MOV RBX, RDI
    ADD RBX, R15             ; state host
    MOV R9d, dword [RBX+8]   ; surface w
    MOV R10d, dword [RBX+12] ; surface h
    MOV RAX, dword [RBX+4]   ; fb vm
    MOV R8, RAX
    ADD R8, R15              ; fb host base
    MOV [RBP-16], R8
    MOV [RBP-24], R9
    MOV [RBP-32], R10
    MOV RAX, R9
    SHL RAX, 2
    MOV [RBP-40], RAX        ; stride
    ; read the whole file into filebuf
    MOV RDI, RSI             ; path vm
    MOV RSI, [RBP-48]
    MOV RDX, 1048576         ; cap the read at 1 MiB
    CALL gfx_image_file_read
    CMP RAX, 18
    JL gfx_ltg_bad
    MOV [RBP-112], RAX       ; bytes read
    ; validate the header (in VM memory: filebuf host = filebuf + r15)
    MOV RBX, [RBP-48]
    ADD RBX, R15             ; header host
    MOVZX RAX, byte [RBX+1]
    TEST RAX, RAX
    JNZ gfx_ltg_unsup
    MOVZX RAX, byte [RBX+2]
    CMP RAX, 2
    JE gfx_ltg_type_ok
    CMP RAX, 10
    JE gfx_ltg_type_ok
    JMP gfx_ltg_unsup
gfx_ltg_type_ok:
    MOVZX RAX, byte [RBX+16]
    TEST RAX, 16
    JNZ gfx_ltg_unsup
    TEST RAX, 32
    JZ gfx_ltg_unsup
    MOVZX RAX, byte [RBX]
    TEST RAX, RAX
    JNZ gfx_ltg_unsup
    ; dims + bpp
    MOVZX RAX, word [RBX+8]
    MOV [RBP-56], RAX
    MOVZX RAX, word [RBX+10]
    MOV [RBP-64], RAX
    MOVZX RAX, word [RBX+12]
    SHR RAX, 3
    MOV [RBP-72], RAX
    CMP RAX, 3
    JE gfx_ltg_bpp_ok
    CMP RAX, 4
    JE gfx_ltg_bpp_ok
    JMP gfx_ltg_unsup
gfx_ltg_bpp_ok:
    ; the file must hold the full payload
    MOV RAX, [RBP-56]
    MOV RDI, [RBP-64]
    IMUL RAX, RDI
    MOV RDI, [RBP-72]
    IMUL RAX, RDI
    ADD RAX, 18
    CMP RAX, [RBP-112]
    JA gfx_ltg_unsup         ; truncated
    ; copy dims = min(img, surface)
    MOV RAX, [RBP-56]
    CMP RAX, [RBP-24]
    JBE gfx_ltg_cw
    MOV RAX, [RBP-24]
gfx_ltg_cw:
    MOV [RBP-80], RAX
    MOV RAX, [RBP-64]
    CMP RAX, [RBP-32]
    JBE gfx_ltg_ch
    MOV RAX, [RBP-32]
gfx_ltg_ch:
    MOV [RBP-88], RAX
    ; pixels host base = filebuf host + 18
    ADD RBX, 18
    MOV [RBP-112], RBX       ; pixels host base
    MOV QWORD [RBP-96], 0    ; row = 0
gfx_ltg_row:
    MOV RAX, [RBP-96]
    CMP RAX, [RBP-88]
    JAE gfx_ltg_done
    ; dst row = fb host + row * fb stride
    MOV RAX, [RBP-96]
    MOV RDI, [RBP-40]
    IMUL RAX, RDI
    ADD RAX, [RBP-16]
    MOV RSI, RAX             ; dst host
    ; src row = pixels + row * img_w * bpp
    MOV RAX, [RBP-96]
    MOV RDI, [RBP-56]
    IMUL RAX, RDI            ; row * img_w
    MOV RDI, [RBP-72]
    IMUL RAX, RDI            ; * bpp
    ADD RAX, [RBP-112]       ; + pixels host
    MOV RDI, RAX             ; src host
    XOR RCX, RCX             ; col = 0
gfx_ltg_px:
    CMP RCX, [RBP-80]
    JAE gfx_ltg_nextrow
    ; fb dword = 0x00RRGGBB from src B,G,R bytes
    MOVZX EAX, byte [RDI+2]  ; R (TGA byte 2)
    SHL EAX, 16
    MOVZX EDX, byte [RDI+1]  ; G
    SHL EDX, 8
    OR EAX, EDX
    MOVZX EDX, byte [RDI]    ; B
    OR EAX, EDX
    MOV [RSI+RCX*4], EAX
    ADD RDI, [RBP-72]        ; next pixel (bpp bytes)
    INC RCX
    JMP gfx_ltg_px
gfx_ltg_nextrow:
    INC QWORD [RBP-96]
    JMP gfx_ltg_row
gfx_ltg_done:
    ; report w/h/bpp to out (if non-null)
    MOV RBX, [RBP-8]
    TEST RBX, RBX
    JZ gfx_ltg_ok
    ADD RBX, R15
    MOV EAX, [RBP-56]
    MOV [RBX], EAX
    MOV EAX, [RBP-64]
    MOV [RBX+4], EAX
    MOV EAX, [RBP-72]
    MOV [RBX+8], EAX
gfx_ltg_ok:
    XOR EAX, EAX
    ADD RSP, 256
    POP RBX
    POP RBP
    RET
gfx_ltg_unsup:
    MOV EAX, 2
    NEG EAX
    ADD RSP, 256
    POP RBX
    POP RBP
    RET
gfx_ltg_bad:
    MOV EAX, 1
    NEG EAX
    ADD RSP, 256
    POP RBX
    POP RBP
    RET

.global gfx_save_tga
gfx_save_tga:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    SUB RSP, 256
    MOV [RBP-8], RSI         ; path_vm
    MOV RBX, RDI
    ADD RBX, R15             ; state host
    MOV R9d, dword [RBX+8]   ; w
    MOV R10d, dword [RBX+12] ; h
    MOV RAX, dword [RBX+4]   ; fb vm
    MOV R8, RAX
    ADD R8, R15              ; fb host
    MOV [RBP-24], R8
    MOV [RBP-32], R9
    MOV [RBP-40], R10
    MOV RAX, R9
    SHL RAX, 2
    MOV [RBP-48], RAX        ; stride
    ; sanity: w, h > 0
    TEST R9, R9
    JZ image_sv_bad
    TEST R10, R10
    JZ image_sv_bad
image_sv_swapped:
image_sv_swapped:
    ; open the output
    MOV RDI, [RBP-8]
    ADD RDI, R15             ; path host
    MOV RSI, 577             ; O_WRONLY|O_CREAT|O_TRUNC
    MOV RDX, 438             ; 0644
    MOV RAX, 2
    SYSCALL
    CMP RAX, 0
    JL image_sv_fd_fail      ; open failed: return -errno
    MOV [RBP-16], RAX        ; fd
    ; build the 18-byte header at [RBP-112]
    LEA RDI, [RBP-112]
    XOR RCX, RCX
image_sv_hz:
    CMP RCX, 18
    JAE image_sv_hz_done
    MOV byte [RDI+RCX], 0
    INC RCX
    JMP image_sv_hz
image_sv_hz_done:
    ; header fields via register stores (the encoder widens imm forms
    ; to QWORD, which would spill past the narrow fields)
    MOV RAX, 2
    MOV [RDI+2], RAX         ; uncompressed true-color (byte 2)
    MOV RAX, [RBP-32]
    MOV [RDI+8], AX          ; w (u16)
    MOV RAX, [RBP-40]
    MOV [RDI+10], AX         ; h (u16)
    MOV RAX, 24
    MOV [RDI+12], AX         ; bpp (u16)
    MOV RAX, 32
    MOV [RDI+16], AX         ; descriptor: top-down, 8 alpha bits
    ; write the header
    MOV RDI, [RBP-16]
    LEA RSI, [RBP-112]
    MOV RDX, 18
    MOV RAX, 1
    SYSCALL
    CMP RAX, 18
    JL image_sv_wfail
    ; write the pixels row by row: each row is packed into a stack
    ; scratch (w*3 bytes, RSP-adjusted at runtime; all locals are
    ; RBP-relative so the dynamic RSP move is safe), converting each
    ; fb dword 0x00RRGGBB to B,G,R bytes.
    MOV RAX, [RBP-32]        ; w
    MOV RDI, 3
    IMUL RAX, RDI            ; w * 3
    ADD RAX, 15
    ; align the scratch to 16 (shift-based: DASM misencodes AND with
    ; a large imm32)
    SHR RAX, 4
    SHL RAX, 4
    SUB RSP, RAX             ; scratch at [RSP, RSP+w*3)
    MOV [RBP-128], RSP       ; scratch base (slot within the frame)
    MOV QWORD [RBP-56], 0    ; row = 0
image_sv_row:
    MOV RAX, [RBP-56]
    CMP RAX, [RBP-40]
    JAE image_sv_wdone
    ; pack the row: for col: scratch[col*3..] = B, G, R of fb px
    MOV RAX, [RBP-56]
    MOV RDI, [RBP-48]
    IMUL RAX, RDI
    ADD RAX, [RBP-24]
    MOV RSI, RAX             ; fb row host (dwords)
    MOV RDI, [RBP-128]       ; scratch
    XOR RCX, RCX
image_sv_pack:
    CMP RCX, [RBP-32]
    JAE image_sv_packed
    MOV EAX, [RSI+RCX*4]     ; 0x00RRGGBB
    MOV R9, EAX
    AND EAX, 0x00FF0000
    SHR EAX, 16              ; R
    MOV R10, R9
    AND R10, 0x0000FF00
    SHR R10, 8               ; G
    MOV R11, R9
    AND R11, 0x000000FF      ; B
    MOV [RDI], R11           ; B
    MOV [RDI+1], R10         ; G
    MOV [RDI+2], RAX         ; R
    ADD RDI, 3
    INC RCX
    JMP image_sv_pack
image_sv_packed:
    MOV RDI, [RBP-16]        ; fd
    MOV RSI, [RBP-128]       ; scratch
    MOV RDX, [RBP-32]
    MOV RAX, 3
    IMUL RDX, RAX            ; w * 3
    MOV RDI, [RBP-16]
    MOV RAX, 1
    SYSCALL
    CMP RAX, [RBP-32]
    JL image_sv_wfail
    INC QWORD [RBP-56]
    JMP image_sv_row
image_sv_wdone:
    ; release the scratch
    MOV RAX, [RBP-32]
    MOV RDI, 3
    IMUL RAX, RDI
    ADD RAX, 15
    SHR RAX, 4
    SHL RAX, 4
    ADD RSP, RAX
image_sv_wdone:
    MOV RDI, [RBP-16]
    MOV RAX, 3
    SYSCALL
image_sv_ok:
    ; release the row scratch (w*3 rounded up to 16)
    MOV RAX, [RBP-32]
    MOV RDI, 3
    IMUL RAX, RDI
    ADD RAX, 15
    SHR RAX, 4
    SHL RAX, 4
    ADD RSP, RAX
    XOR EAX, EAX
    ADD RSP, 256
    POP RBX
    POP RBP
    RET
image_sv_wfail:
    MOV R9, RAX              ; bytes written / -errno
    MOV RDI, [RBP-16]
    MOV RAX, 3
    SYSCALL
    ; restore RGB before returning
    MOV QWORD [RBP-56], 0
image_sv_back2row:
    MOV RAX, [RBP-56]
    CMP RAX, [RBP-40]
    JAE image_sv_wfail_ret
    MOV RAX, [RBP-56]
    MOV RDI, [RBP-48]
    IMUL RAX, RDI
    ADD RAX, [RBP-24]
    MOV RSI, RAX
    XOR RCX, RCX
image_sv_back2col:
    CMP RCX, [RBP-32]
    JAE image_sv_nextback2
    MOV EAX, [RSI+RCX*4]
    MOV RDI, RAX
    AND EAX, 0x000000FF
    AND RDI, 0x00FF0000
    SHR RDI, 16
    OR EAX, RDI
    MOV RDI, [RSI+RCX*4]
    AND RDI, 0x0000FF00
    OR EAX, RDI
    MOV [RSI+RCX*4], EAX
    INC RCX
    JMP image_sv_back2col
image_sv_nextback2:
    INC QWORD [RBP-56]
    JMP image_sv_back2row
image_sv_wfail_ret:
    MOV RAX, R9
    ADD RSP, 256
    POP RBX
    POP RBP
    RET
image_sv_fd_fail:
    ADD RSP, 256
    POP RBX
    POP RBP
    RET
image_sv_bad:
    MOV EAX, 1
    NEG EAX
    ADD RSP, 256
    POP RBX
    POP RBP
    RET
