; win.asm — X11 window support for native executables
;
; The VM-mode gfx.open/present/poll/close are engine syscalls; native
; builds have no engine. These bindings dlopen libX11 and implement
; the same lifecycle against the compiled program's VM memory (r15),
; so stdlib.gfx programs run their windows natively.
;
; dlopen/dlsym are undefined externals resolved through the
; executable's PLT (the ELF emitter emits BIND_NOW dynamic sections
; when a program references them). All X11 functions resolve at
; win_open time via one dlsym loop over a name-pointer table.
;
; All routines use only caller-saved registers (R8-R11) plus RBX
; (saved) and stack locals — callee-saved R12-R15 are never touched.
; Immediate stores to memory go through a register (DASM widens imm
; stores to QWORD, clobbering the next field).

.extern dlopen
.extern dlsym
.extern setlocale

.data
; NOTE: these live in .data (not .bss) deliberately — the blob's .bss
; sits in the PT_LOAD's p_memsz-only tail, which the dynamic linker's
; brk-based allocations for later dlopen'd libraries (libX11's
; link_map etc) overrun; the fn-pointer table was being corrupted by
; the linker's own data. .data lands in p_filesz, ahead of the brk.
gfx_win_dpy:    .resb 8    ; Display*
gfx_win_win:    .resb 8    ; Window
gfx_win_gc:     .resb 8    ; GC
gfx_win_img:    .resb 8    ; XImage*
gfx_win_pix:    .resb 8    ; server-side Pixmap (present routes through it)
gfx_win_buf:    .resb 8    ; mmap'd pixel buffer
gfx_win_w:      .resb 4
gfx_win_h:      .resb 4
gfx_win_open_f: .resb 4
gfx_win_pad:    .resb 4
gfx_win_evt:    .resb 320  ; XEvent scratch (XKB events can exceed 192 bytes)
gfx_win_exct:   .resb 4    ; expose-wait event budget counter
gfx_win_bwsz:   .resb 4    ; staged buffer width (differs from w mid-resize)
gfx_win_bhsz:   .resb 4    ; staged buffer height
gfx_win_evct:   .resb 4    ; pending size-change flag for poll (1 = report)
gfx_win_exct2:  .resb 4    ; coalesce-drain budget (storm guard)
gfx_win_lsec:   .resb 8    ; last geometry-probe CLOCK_MONOTONIC sec
gfx_win_lnsec:  .resb 8    ; last geometry-probe nanoseconds
gfx_win_fn:     .resb 272  ; resolved X11 function pointers (34 slots)

.data
; X11 function names, NUL-terminated, in the table order below
gfx_win_n0:  DB "XOpenDisplay", 0
gfx_win_n1:  DB "XDefaultScreen", 0
gfx_win_n2:  DB "XDefaultVisual", 0
gfx_win_n3:  DB "XDefaultDepth", 0
gfx_win_n4:  DB "XRootWindow", 0
gfx_win_n5:  DB "XCreateSimpleWindow", 0
gfx_win_n6:  DB "XCreateGC", 0
gfx_win_n7:  DB "XCreateImage", 0
gfx_win_n8:  DB "XPutImage", 0
gfx_win_n9:  DB "XMapWindow", 0
gfx_win_n10: DB "XFlush", 0
gfx_win_n11: DB "XPending", 0
gfx_win_n12: DB "XNextEvent", 0
gfx_win_n13: DB "XSelectInput", 0
gfx_win_n14: DB "XStoreName", 0
gfx_win_n15: DB "XDestroyWindow", 0
gfx_win_n16: DB "XCloseDisplay", 0
gfx_win_n17: DB "XStoreName", 0
gfx_win_n24: DB "XCreatePixmap", 0
gfx_win_n25: DB "XFreePixmap", 0
gfx_win_n26: DB "XCopyArea", 0
gfx_win_n27: DB "XSync", 0
gfx_win_n28: DB "XSetWMNormalHints", 0
gfx_win_n29: DB "XResizeWindow", 0
gfx_win_n30: DB "XGetGeometry", 0
gfx_win_n31: DB "XSetErrorHandler", 0
gfx_win_n32: DB "XInternAtom", 0
gfx_win_n33: DB "XSetWMProtocols", 0
; the name table holds the ADDRESSES of the name strings; DASM's .dq
; takes literals only, so build it from .dd pairs (64-bit = 2 x 32-bit
; halves; the strings live in the first 4 GB of the image? No —
; addresses are full 64-bit. Use a runtime-built table instead: the
; resolve loop takes the name pointer from a computed location —
; simplest: store the 17 name LABEL ADDRESSES via .dd low/high pairs
; is fragile. Instead: names are FIXED ORDER — resolve them with a
; jump-table switch (17 cases) rather than a data table.

gfx_win_libname: DB "libX11.so.6", 0

gfx_win_cname:   DB "C", 0
; XSizeHints scratch (123 bytes standard, zero-initialized in .data);
; fields used: flags@0, min/max width/height @24..39
gfx_win_hints:   .resb 128
gfx_win_title:   DB "DemiEngine", 0
gfx_win_delatom: DB "WM_DELETE_WINDOW", 0

.text
; ---------------------------------------------------------------------------
; gfx.win_open(w, h) -> 1 ok, -1 failure
; RDI = w, RSI = h. dlopens libX11, resolves the function table, opens
; the display, creates an 8x8-window's worth of state: window, GC,
; ZPixmap XImage over an mmap'd w*h*4 buffer, maps the window.
; XEvent mask: KeyPressMask | StructureNotifyMask (0x20001) so a
; window-destroy surfaces as quit without WM atom bookkeeping.
gfx_xerr_handler:
    ; X error handler: swallow protocol errors (BadMatch/BadDrawable races
    ; with the WM resizing the window mid-present) instead of letting
    ; Xlib's default handler exit the process. The next present re-syncs.
    XOR EAX, EAX
    RET

.global gfx_win_open
gfx_win_open:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    SUB RSP, 104             ; keep rsp 16-aligned at the libc calls
    MOV [RBP-8], RDI         ; w
    MOV [RBP-16], RSI        ; h
    MOV EAX, [gfx_win_open_f]
    TEST EAX, EAX
    JNZ gfx_wo_ok            ; already open
    ; Force the C locale BEFORE XOpenDisplay: with a non-C locale
    ; libX11 dlopens its locale modules, and the dynamic linker's
    ; dl_open hook is uninitialized in these raw-_start executables
    ; (libc's early init never ran), which segfaults. With LC_ALL=C
    ; XOpenDisplay takes the built-in path and never dlopens.
    XOR RDI, RDI             ; LC_ALL
    LEA RSI, [gfx_win_cname]
    MOV RAX, 0
    CALL setlocale
    ; dlopen("libX11.so.6", RTLD_NOW=2)
    LEA RDI, [gfx_win_libname]
    MOV RSI, 2
    XOR RDX, RDX
    MOV RAX, 0
    CALL dlopen
    TEST RAX, RAX
    JZ gfx_wo_fail
    MOV [RBP-24], RAX        ; handle
    ; resolve the function table (fixed order; see the name labels)
    MOV RDI, [RBP-24]
    LEA RSI, [gfx_win_n0]
    MOV RAX, 0
    CALL dlsym
    MOV [gfx_win_fn+0], RAX
    MOV RDI, [RBP-24]
    LEA RSI, [gfx_win_n1]
    MOV RAX, 0
    CALL dlsym
    MOV [gfx_win_fn+8], RAX
    MOV RDI, [RBP-24]
    LEA RSI, [gfx_win_n2]
    MOV RAX, 0
    CALL dlsym
    MOV [gfx_win_fn+16], RAX
    MOV RDI, [RBP-24]
    LEA RSI, [gfx_win_n3]
    MOV RAX, 0
    CALL dlsym
    MOV [gfx_win_fn+24], RAX
    MOV RDI, [RBP-24]
    LEA RSI, [gfx_win_n4]
    MOV RAX, 0
    CALL dlsym
    MOV [gfx_win_fn+32], RAX
    MOV RDI, [RBP-24]
    LEA RSI, [gfx_win_n5]
    MOV RAX, 0
    CALL dlsym
    MOV [gfx_win_fn+40], RAX
    MOV RDI, [RBP-24]
    LEA RSI, [gfx_win_n6]
    MOV RAX, 0
    CALL dlsym
    MOV [gfx_win_fn+48], RAX
    MOV RDI, [RBP-24]
    LEA RSI, [gfx_win_n7]
    MOV RAX, 0
    CALL dlsym
    MOV [gfx_win_fn+56], RAX
    MOV RDI, [RBP-24]
    LEA RSI, [gfx_win_n8]
    MOV RAX, 0
    CALL dlsym
    MOV [gfx_win_fn+64], RAX
    MOV RDI, [RBP-24]
    LEA RSI, [gfx_win_n9]
    MOV RAX, 0
    CALL dlsym
    MOV [gfx_win_fn+72], RAX
    MOV RDI, [RBP-24]
    LEA RSI, [gfx_win_n10]
    MOV RAX, 0
    CALL dlsym
    MOV [gfx_win_fn+80], RAX
    MOV RDI, [RBP-24]
    LEA RSI, [gfx_win_n11]
    MOV RAX, 0
    CALL dlsym
    MOV [gfx_win_fn+88], RAX
    MOV RDI, [RBP-24]
    LEA RSI, [gfx_win_n12]
    MOV RAX, 0
    CALL dlsym
    MOV [gfx_win_fn+96], RAX
    MOV RDI, [RBP-24]
    LEA RSI, [gfx_win_n13]
    MOV RAX, 0
    CALL dlsym
    MOV [gfx_win_fn+104], RAX
    MOV RDI, [RBP-24]
    LEA RSI, [gfx_win_n14]
    MOV RAX, 0
    CALL dlsym
    MOV [gfx_win_fn+112], RAX
    MOV RDI, [RBP-24]
    LEA RSI, [gfx_win_n15]
    MOV RAX, 0
    CALL dlsym
    MOV [gfx_win_fn+120], RAX
    MOV RDI, [RBP-24]
    LEA RSI, [gfx_win_n16]
    MOV RAX, 0
    CALL dlsym
    MOV [gfx_win_fn+128], RAX
    ; the pixmap-indirect fns (libX11): XCreatePixmap/XFreePixmap/
    ; XCopyArea/XSync — see the win_present notes for why the present
    ; path routes through a server-side Pixmap
    MOV RDI, [RBP-24]
    LEA RSI, [gfx_win_n24]
    MOV RAX, 0
    CALL dlsym
    MOV [gfx_win_fn+192], RAX
    MOV RDI, [RBP-24]
    LEA RSI, [gfx_win_n25]
    MOV RAX, 0
    CALL dlsym
    MOV [gfx_win_fn+200], RAX
    MOV RDI, [RBP-24]
    LEA RSI, [gfx_win_n26]
    MOV RAX, 0
    CALL dlsym
    MOV [gfx_win_fn+208], RAX
    MOV RDI, [RBP-24]
    LEA RSI, [gfx_win_n27]
    MOV RAX, 0
    CALL dlsym
    MOV [gfx_win_fn+216], RAX
    MOV RDI, [RBP-24]
    LEA RSI, [gfx_win_n28]
    MOV RAX, 0
    CALL dlsym
    MOV [gfx_win_fn+224], RAX
    MOV RDI, [RBP-24]
    LEA RSI, [gfx_win_n29]
    MOV RAX, 0
    CALL dlsym
    MOV [gfx_win_fn+232], RAX
    MOV RDI, [RBP-24]
    LEA RSI, [gfx_win_n30]
    MOV RAX, 0
    CALL dlsym
    MOV [gfx_win_fn+240], RAX
    MOV RDI, [RBP-24]
    LEA RSI, [gfx_win_n31]
    MOV RAX, 0
    CALL dlsym
    MOV [gfx_win_fn+248], RAX
    MOV RDI, [RBP-24]
    LEA RSI, [gfx_win_n32]
    MOV RAX, 0
    CALL dlsym
    MOV [gfx_win_fn+256], RAX
    MOV RDI, [RBP-24]
    LEA RSI, [gfx_win_n33]
    MOV RAX, 0
    CALL dlsym
    MOV [gfx_win_fn+264], RAX
gfx_wo_syms_done:
    ; XOpenDisplay(NULL)
    XOR RDI, RDI
    CALL [gfx_win_fn+0]
    TEST RAX, RAX
    JZ gfx_wo_fail
    MOV [gfx_win_dpy], RAX   ; dpy
    MOV RBX, RAX
    ; screen = XDefaultScreen(dpy)
    MOV RDI, RBX
    CALL [gfx_win_fn+8]
    MOV [RBP-40], RAX        ; screen
    ; visual = XDefaultVisual(dpy, screen)
    MOV RDI, RBX
    MOV RSI, RAX
    CALL [gfx_win_fn+16]
    MOV [RBP-48], RAX        ; visual
    ; depth = XDefaultDepth(dpy, screen)
    MOV RDI, RBX
    MOV RAX, [RBP-40]
    MOV RSI, RAX
    CALL [gfx_win_fn+24]
    MOV [RBP-56], RAX        ; depth
    ; root = XRootWindow(dpy, screen)
    MOV RDI, RBX
    MOV RAX, [RBP-40]
    MOV RSI, RAX
    CALL [gfx_win_fn+32]
    MOV [RBP-64], RAX        ; root
    ; buf = mmap(NULL, w*h*4, PROT_READ|PROT_WRITE=3,
    ;            MAP_PRIVATE|MAP_ANONYMOUS=0x22, -1, 0)
    MOV RAX, [RBP-8]
    MOV RDI, [RBP-16]
    IMUL RAX, RDI
    SHL RAX, 2
    ADD RAX, 4095
    MOV RDI, 4096
    ; align up to 4096 via shifts (AND with a large imm misencodes)
    MOV R8, RAX
    SHR R8, 12
    SHL R8, 12
    MOV RAX, R8
    XOR RDI, RDI
    MOV RSI, RAX
    MOV RDX, 3
    MOV R10, 34              ; MAP_PRIVATE|MAP_ANONYMOUS
    XOR R8, R8
    SUB R8, 1                ; R8 = -1 (mmap fd)
    XOR R9, R9
    MOV RAX, 9               ; SYS_mmap
    SYSCALL
    TEST RAX, RAX
    JS gfx_wo_fail
    MOV [gfx_win_buf], RAX
    ; the aligned mmap length — stored in the evt scratch's tail (beyond the
    ; 192 bytes XNextEvent writes): growing .data trips the emitter's
    ; RIP-relative relocation bug, so the new gfx state lives here
    LEA RDI, [gfx_win_evt]
    ADD RDI, 192
    MOV [RDI], RSI           ; gfx_win_len @ evt+192
    ; store w/h (also the staged-buffer size: identical at open)
    MOV RAX, [RBP-8]
    MOV [gfx_win_w], EAX
    MOV [gfx_win_bwsz], EAX
    MOV RAX, [RBP-16]
    MOV [gfx_win_h], EAX
    MOV [gfx_win_bhsz], EAX
    MOV dword [gfx_win_evct], 0
    ; window = XCreateSimpleWindow(dpy, root, 0,0, w,h, 0, 0, 0)
    MOV RDI, RBX
    MOV RSI, [RBP-64]
    XOR RDX, RDX
    XOR RCX, RCX
    MOV R8, [RBP-8]          ; w
    MOV R9, [RBP-16]         ; h
    XOR RAX, RAX
    PUSH RAX                 ; background = 0
    PUSH RAX                 ; border pixel = 0
    PUSH RAX                 ; border width = 0
    CALL [gfx_win_fn+40]
    ADD RSP, 24
    MOV [gfx_win_win], RAX
    ; gc = XCreateGC(dpy, win, 0, NULL)
    MOV RDI, RBX
    MOV RSI, [gfx_win_win]
    XOR RDX, RDX
    XOR RCX, RCX
    CALL [gfx_win_fn+48]
    MOV [gfx_win_gc], RAX
    ; image = XCreateImage(dpy, visual, depth, ZPixmap=2, 0, buf, w, h,
    ;                      32, w*4)
    ; reg args: rdi=dpy rsi=visual rdx=depth rcx=2 r8=0 r9=buf
    ; stack args (pushed in reverse): bytes_per_line, bitmap_pad,
    ; height, width
    MOV RDI, RBX
    MOV RSI, [RBP-48]
    MOV RDX, [RBP-56]
    MOV RCX, 2
    XOR R8, R8
    MOV R9, [gfx_win_buf]
    MOV RAX, [RBP-8]
    SHL RAX, 2
    PUSH RAX                 ; bytes_per_line = w*4
    MOV RAX, 32
    PUSH RAX                 ; bitmap_pad = 32
    MOV RAX, [RBP-16]
    PUSH RAX                 ; height
    MOV RAX, [RBP-8]
    PUSH RAX                 ; width
    CALL [gfx_win_fn+56]
    ADD RSP, 32
    TEST RAX, RAX
    JZ gfx_wo_fail
    MOV [gfx_win_img], RAX
    ; zero the present path's lazily-created Pixmap (see win_present)
    MOV qword [gfx_win_pix], 0

    ; XSelectInput(dpy, win, KeyPressMask|ExposureMask|StructureNotify
    ; = 0x28001)
    MOV RDI, RBX
    MOV RSI, [gfx_win_win]
    MOV RDX, 163841  ; KeyPress|ExposureMask|StructureNotify
    CALL [gfx_win_fn+104]
    ; XStoreName(dpy, win, "DemiEngine")
    MOV RDI, RBX
    MOV RSI, [gfx_win_win]
    LEA RDX, [gfx_win_title]
    CALL [gfx_win_fn+112]
    ; Window starts RESIZABLE: no size hints. The framebuffer tracks the
    ; WM's size (ConfigureNotify → gfx_win_resize) and the program locks
    ; the size via gfx.resizable(1) when it wants a fixed window.
    ; WM_DELETE_WINDOW protocol: the WM expects the standard handshake;
    ; without WM_PROTOCOLS the connection can be torn down (the observed
    ; silent auto-close)
    MOV RDI, RBX
    LEA RSI, [gfx_win_delatom]
    XOR RDX, RDX
    CALL [gfx_win_fn+256]    ; XInternAtom(dpy, "WM_DELETE_WINDOW", False)
    ; the atom @ evt+200 (the evt tail — no new .data globals)
    LEA RDX, [gfx_win_evt]
    ADD RDX, 200
    MOV [RDX], RAX
    ; XSetWMProtocols(dpy, win, &atom, 1)
    MOV RDI, RBX
    MOV RSI, [gfx_win_win]
    MOV RCX, 1
    CALL [gfx_win_fn+264]
    ; XMapWindow(dpy, win)
    MOV RDI, RBX
    MOV RSI, [gfx_win_win]
    CALL [gfx_win_fn+72]
    ; Wait for the first Expose (max 64 events): mutter/Wayland
    ; compositors redirect the window asynchronously and content drawn
    ; between MapWindow and the compositor's first composite can be
    ; lost. Expose = event type 12; other events are drained, and the
    ; blocking path keeps waiting until an Expose arrives.
    MOV RDI, RBX
    CALL [gfx_win_fn+80]
    MOV dword [gfx_win_exct], 64   ; event budget
gfx_wo_expose:
    MOV RDI, RBX
    CALL [gfx_win_fn+88]     ; XPending
    TEST RAX, RAX
    JZ gfx_wo_expose_wait    ; none queued: block for one
    MOV RDI, RBX
    LEA RSI, [gfx_win_evt]
    CALL [gfx_win_fn+96]     ; XNextEvent
    ; load the event type through EAX — a direct 'CMP dword [mem], imm'
    ; gets widened to a QWORD compare by DASM, folding the 4 undefined
    ; padding bytes after XEvent.type into the comparison
    MOV EAX, [gfx_win_evt]
    CMP EAX, 12              ; event type == Expose?  (12)
    JNE gfx_wo_expose_next
    JMP gfx_wo_done
gfx_wo_expose_next:
    DEC dword [gfx_win_exct]
    JNZ gfx_wo_expose
    JMP gfx_wo_done
gfx_wo_expose_wait:
    MOV RDI, RBX
    LEA RSI, [gfx_win_evt]
    CALL [gfx_win_fn+96]     ; XNextEvent (blocks for the next event)
    MOV EAX, [gfx_win_evt]
    CMP EAX, 12              ; keep waiting until the Expose
    JNE gfx_wo_expose_wait
gfx_wo_done:
    ; XFlush(dpy)
    MOV RDI, RBX
    CALL [gfx_win_fn+80]
    MOV dword [gfx_win_open_f], 1
    MOV EAX, 1
    ADD RSP, 104
    POP RBX
    POP RBP
    RET
gfx_wo_ok:
    MOV EAX, 1
    ADD RSP, 104
    POP RBX
    POP RBP
    RET
gfx_wo_fail:
    MOV EAX, 1
    NEG EAX
    ADD RSP, 104
    POP RBX
    POP RBP
    RET

; ---------------------------------------------------------------------------
; gfx_win_resize — internal helper, RDI = w, RSI = h
; Re-stages the drawing pipeline at a new size: mmap a fresh buffer,
; copy the overlap from the old one, create a new XImage over it, free
; the old image and buffer, and recreate the Pixmap. Updates
; gfx_win_w/h/bwsz/bhsz.
; ---------------------------------------------------------------------------
gfx_win_resize:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    PUSH R12
    PUSH R13
    PUSH R14
    PUSH R15
    SUB RSP, 40
    MOV [RBP-8], RDI         ; new w
    MOV [RBP-16], RSI        ; new h
    ; DEBUG markers: 'A' entry, 'B' after mmap, 'C' after copy,
    ; 'D' after XCreateImage, 'E' after frees
    ; sanity: 1..16384 each (an absurd size would wrap the w*h*4 math)
    MOV RAX, [RBP-8]
    TEST RAX, RAX
    JZ gfx_wr_fail
    CMP RAX, 16384
    JA gfx_wr_fail
    MOV RAX, [RBP-16]
    TEST RAX, RAX
    JZ gfx_wr_fail
    CMP RAX, 16384
    JA gfx_wr_fail
    ; ---- new buffer: mmap(NULL, w*h*4 rounded up, RW, PRIVATE|ANON, -1, 0)
    MOV RAX, [RBP-8]
    MOV RDI, [RBP-16]
    IMUL RAX, RDI
    SHL RAX, 2
    ADD RAX, 4095
    MOV RDI, 4096
    MOV R8, RAX
    SHR R8, 12
    SHL R8, 12
    MOV RSI, R8              ; length
    XOR RDI, RDI
    MOV RDX, 3               ; PROT_READ|PROT_WRITE
    MOV R10, 34              ; MAP_PRIVATE|MAP_ANONYMOUS
    XOR R8, R8
    SUB R8, 1                ; R8 = -1 (mmap fd)
    XOR R9, R9
    MOV RAX, 9
    SYSCALL
    TEST RAX, RAX
    JNS gfx_wr_mmok
    JMP gfx_wr_fail
gfx_wr_mmok:
    MOV R12, RAX             ; new buffer
    ; ---- copy the overlap from the old buffer (row by row) ----
    MOV R13, [gfx_win_buf]   ; old buffer
    MOV R14, [gfx_win_bwsz]  ; old w
    MOV R15, [gfx_win_bhsz]  ; old h
    MOV RDI, [RBP-8]         ; new w
    MOV RSI, [RBP-16]        ; new h
    ; overlap_w = min(old_w, new_w), overlap_h = min(old_h, new_h)
    CMP R14, RDI
    JBE gfx_wr_ow
    MOV R14, RDI
gfx_wr_ow:
    CMP R15, RSI
    JBE gfx_wr_oh
    MOV R15, RSI
gfx_wr_oh:
    TEST R13, R13
    JZ gfx_wr_nocopy
    MOV RBX, R15             ; y counter
gfx_wr_rowloop:
    TEST RBX, RBX
    JZ gfx_wr_nocopy
    ; dst = new_buf + y*new_w*4 ; src = old_buf + y*old_w*4
    MOV RAX, RBX
    DEC RAX
    MOV RDI, [RBP-8]
    IMUL RAX, RDI
    SHL RAX, 2
    ADD RAX, R12
    MOV RSI, RBX
    DEC RSI
    IMUL RSI, R14
    SHL RSI, 2
    ADD RSI, R13
    MOV RCX, R14             ; overlap_w dwords
gfx_wr_pxloop:
    TEST RCX, RCX
    JZ gfx_wr_rowdone
    MOV EDI, [RSI]
    MOV [RAX], EDI
    ADD RAX, 4
    ADD RSI, 4
    DEC RCX
    JMP gfx_wr_pxloop
gfx_wr_rowdone:
    DEC RBX
    JMP gfx_wr_rowloop
gfx_wr_nocopy:
    ; ---- re-query the screen's visual/depth (they never change, but
    ; win_open's stack locals aren't visible here) ----
    MOV RDI, [gfx_win_dpy]
    CALL [gfx_win_fn+8]      ; XDefaultScreen(dpy)
    MOV RBX, RAX
    MOV RDI, [gfx_win_dpy]
    MOV RSI, RBX
    CALL [gfx_win_fn+16]     ; XDefaultVisual(dpy, screen)
    MOV [RBP-24], RAX        ; visual
    MOV RDI, [gfx_win_dpy]
    MOV RSI, RBX
    CALL [gfx_win_fn+24]     ; XDefaultDepth(dpy, screen)
    MOV [RBP-32], RAX        ; depth
    ; ---- new XImage over the new buffer ----
    ; XCreateImage(dpy, visual, depth, ZPixmap, 0, newbuf, w, h, 32, w*4)
    MOV RDI, [gfx_win_dpy]
    MOV RSI, [RBP-24]
    MOV RDX, [RBP-32]
    MOV RCX, 2               ; ZPixmap
    XOR R8, R8
    MOV R9, R12              ; data = new buffer
    MOV RAX, [RBP-8]
    SHL RAX, 2
    PUSH RAX                 ; bytes_per_line = w*4
    MOV RAX, 32
    PUSH RAX                 ; bitmap_pad
    MOV RAX, [RBP-16]
    PUSH RAX                 ; height
    MOV RAX, [RBP-8]
    PUSH RAX                 ; width
    CALL [gfx_win_fn+56]
    ADD RSP, 32
    TEST RAX, RAX
    JZ gfx_wr_fail2
    MOV R13, RAX             ; new image
    ; XSync BEFORE freeing: the previous present's PutImage/CopyArea may
    ; still be in flight and reference the old image/buffer — freeing
    ; them mid-flight is the SIGBUS source
    MOV RDI, [gfx_win_dpy]
    XOR RSI, RSI
    CALL [gfx_win_fn+216]    ; XSync(dpy, False)
    ; ---- free the old image: the default destroy_image frees img->data,
    ; which is OUR mmap — null it first so Xfree(NULL) is a no-op
    MOV RDI, [gfx_win_img]
    TEST RDI, RDI
    JZ gfx_wr_nofreeimg
    MOV qword [RDI+16], 0    ; img->data = NULL (Xfree(NULL) is a no-op)
    MOV RAX, [RDI+96]        ; img->f.destroy_image (create_image is @88)
    TEST RAX, RAX
    JZ gfx_wr_nofreeimg
    CALL RAX
gfx_wr_nofreeimg:
    MOV [gfx_win_img], R13
    ; ---- free the old buffer: munmap the OLD pointer FIRST — the commit
    ; below overwrites gfx_win_buf with the new buffer, so reading the
    ; global here would munmap the buffer we just switched to (the
    ; grow-after-shrink SIGBUS) ----
    MOV RDI, [gfx_win_buf]
    TEST RDI, RDI
    JZ gfx_wr_nofreebuf
    MOV RSI, 0
    SUB RSI, 1
    MOV RAX, 11              ; SYS_munmap
    SYSCALL
gfx_wr_nofreebuf:
    MOV [gfx_win_buf], R12
    ; ---- free the old pixmap; the next present recreates it ----
    MOV RSI, [gfx_win_pix]
    TEST RSI, RSI
    JZ gfx_wr_nofreepix
    MOV RDI, [gfx_win_dpy]
    CALL [gfx_win_fn+200]    ; XFreePixmap
    MOV qword [gfx_win_pix], 0
gfx_wr_nofreepix:
    ; ---- commit the new size ----
    MOV RAX, [RBP-8]
    MOV [gfx_win_w], EAX
    MOV [gfx_win_bwsz], EAX
    MOV RAX, [RBP-16]
    MOV [gfx_win_h], EAX
    MOV [gfx_win_bhsz], EAX
    MOV dword [gfx_win_evct], 1   ; report the change to the next poll
    XOR EAX, EAX
    ADD RSP, 40
    POP R15
    POP R14
    POP R13
    POP R12
    POP RBX
    POP RBP
    RET
gfx_wr_fail2d:
gfx_wr_fail2:
    ; the XCreateImage failed: unmap the new buffer, keep everything old
    MOV RDI, R12
    MOV RSI, 0
    SUB RSI, 1
    MOV RAX, 11
    SYSCALL
gfx_wr_fail:
    MOV EAX, 1
    NEG EAX
    ADD RSP, 40
    POP R15
    POP R14
    POP R13
    POP R12
    POP RBX
    POP RBP
    RET

; ---------------------------------------------------------------------------
; gfx.win_present(fb_vm, w, h) -> 0 ok, -1 no window, -2 size mismatch
; The fb dwords 0x00RRGGBB have LE byte order B,G,R,X — the same
; layout X11 ZPixmap 24/32-bit wants, so present is a plain copy.
; w/h must match the window's CURRENT size: a WM resize updates it and
; fails present until the program re-renders at the new size (poll
; reports the change; gfx.width/height return it).
.global gfx_win_present
gfx_win_present:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    SUB RSP, 56              ; keep rsp 16-aligned at the Xlib calls
    MOV EAX, [gfx_win_open_f]
    TEST EAX, EAX
    JZ gfx_wp_fail
    ; save the caller's fb (RDI), w (RSI), h (RDX) — the Xlib calls clobber
    MOV [RBP-8], RDI         ; fb VM
    MOV [RBP-16], RSI        ; fb w
    MOV [RBP-24], RDX        ; fb h
    ; size contract: the fb must FIT the window (<=). A smaller fb is
    ; drawn at the top-left (row-strided copy; the untouched right/bottom
    ; keep the previous frame). Bigger than the window = -2.
    ; (dword globals: EAX loads zero-extend, matching the .resb 4 widths —
    ; a 64-bit load would fold the neighbouring field in)
    ; sanity first: a corrupted gfx_win_w/h (strayed stores during a WM
    ; race) would make every comparison here meaningless and the copies
    ; below run off the mapping — treat as no-window (the app keeps
    ; running; the next open re-inits)
    MOV EAX, [gfx_win_w]
    OR EAX, EAX
    JZ gfx_wp_fail
    CMP EAX, 16384
    JA gfx_wp_fail
    MOV EAX, [gfx_win_h]
    OR EAX, EAX
    JZ gfx_wp_fail
    CMP EAX, 16384
    JA gfx_wp_fail
    MOV EAX, [gfx_win_w]
    CMP EAX, ESI
    JB gfx_wp_sizemiss       ; window w < fb w
    MOV EAX, [gfx_win_h]
    CMP EAX, EDX
    JB gfx_wp_sizemiss       ; window h < fb h
    ; zero-sized fb: skip the copy entirely (still a success)
    TEST ESI, ESI
    JZ gfx_wp_have_pix
    TEST EDX, EDX
    JZ gfx_wp_have_pix
    ; row-wise copy fb (VM) -> mmap buffer: src stride = fb w dwords,
    ; dst stride = window w dwords, each row copies fb-w dwords. The dst
    ; row start is recomputed per row (dst_base + y*window_w*4) — the
    ; obvious cursor-advance double-counts the fb_w already added.
    ; src host: the fb lives in the mmap'd VM region — the .dem's
    ; sys.alloc returns VM-space addresses (0x10000+) and the compiled
    ; code resolves them as VM base + offset (R15 = the VM base).
    MOV RAX, [RBP-8]
    ADD RAX, R15             ; src host (advances by fb_w per row)
    MOV [RBP-32], RAX        ; src row cursor
    MOV R10, [gfx_win_buf]   ; dst base
    MOV [RBP-48], R10
    MOV [RBP-56], RSI        ; fb w (row length, dwords)
    ; OOB guard: skip the copy when the fb is larger than the staged
    ; buffer (the len @ evt+192) — a corrupted len would make the copy
    ; walk off the mapping
    MOV RAX, RSI
    MOV R11, [RBP-24]        ; fb h
    IMUL RAX, R11            ; fb w * fb h
    LEA R11, [gfx_win_evt]
    ADD R11, 192
    MOV R11, [R11]           ; the len
    SHR R11, 2               ; buffer dwords
    CMP RAX, R11
    JA gfx_wp_have_pix
    MOV ECX, [RBP-24]        ; rows remaining
    MOV QWORD [RBP-40], 0    ; y index
gfx_wp_row:
    MOV RAX, [RBP-32]        ; src row
    MOV R8, [RBP-40]         ; y
    ; 32-BIT load: a 64-bit load folds the neighbouring h dword into the
    ; high half and the row offset explodes (the header warning)
    MOV R9d, [gfx_win_w]
    IMUL R9, R8              ; y * window_w (dwords)
    SHL R9, 2
    ADD R9, [RBP-48]         ; dst row host
    MOV RDI, [RBP-56]        ; row len (dwords)
gfx_wp_px:
    MOV R10d, [RAX]
    MOV [R9], R10d
    ADD RAX, 4
    ADD R9, 4
    DEC RDI
    JNZ gfx_wp_px
    MOV [RBP-32], RAX        ; next src row
    INC QWORD [RBP-40]       ; y++
    DEC ECX
    JNZ gfx_wp_row
    ; the fb is smaller than the window: zero the remainder so a
    ; shrunken-then-grown window doesn't show stale bytes from previous
    ; frames (the glitchy stripe rendering)
    ; column strip fb_w..window_w of each copied row
    MOV ECX, [RBP-24]        ; rows = fb h
    MOV R8, [gfx_win_buf]
    MOV R9d, [RBP-16]        ; fb w (dwords; 32-bit — a qword load folds h in)
    MOV R11d, [gfx_win_w]    ; row stride (dwords; 32-bit — the same hazard)
    MOV R10, R11
    SUB R10, R9              ; clear width (dwords)
    TEST R10, R10
    JLE gfx_wp_botfill       ; fb_w >= win_w: nothing to clear
gfx_wp_colclear:
    TEST ECX, ECX
    JZ gfx_wp_botfill
    MOV RAX, RCX
    DEC RAX
    IMUL RAX, R11
    ADD RAX, R9
    SHL RAX, 2
    ADD RAX, R8
    MOV RDI, R10
gfx_wp_colz:
    MOV dword [RAX], 0
    ADD RAX, 4
    DEC RDI
    JNZ gfx_wp_colz
    DEC ECX
    JMP gfx_wp_colclear
gfx_wp_botfill:
    ; bottom rows fb_h..window_h — only when the fb is SHORTER than the
    ; window (fb_h >= win_h would make the count negative/huge and the
    ; loop would walk off the mapping — the self-corruption source)
    MOV EAX, [gfx_win_h]
    MOV ECX, [RBP-24]        ; fb h
    CMP EAX, ECX
    JBE gfx_wp_have_pix
    MOV R8, [gfx_win_buf]
    MOV R9d, [gfx_win_w]     ; win w (32-bit — the qword load folds h in)
    MOV RAX, [RBP-24]        ; fb h
    IMUL RAX, R9
    SHL RAX, 2
    ADD RAX, R8              ; clear start
    MOV RAX, [gfx_win_h]
    SUB RAX, [RBP-24]        ; rows to clear
    IMUL RAX, R9             ; * win_w
    MOV RDI, RAX             ; dwords to zero
    MOV RAX, [RBP-24]
    IMUL RAX, R9
    SHL RAX, 2
    ADD RAX, R8              ; clear start (recompute)
    MOV RCX, RDI
gfx_wp_botz:
    MOV dword [RAX], 0
    ADD RAX, 4
    DEC RCX
    JNZ gfx_wp_botz
gfx_wp_have_pix:
    ; Present through a server-side Pixmap: XPutImage into the pixmap,
    ; then XCopyArea pixmap -> window. GNOME's XWayland never composites
    ; a direct window PutImage (verified with a minimal C client), while
    ; the PutImage->pixmap + CopyArea sequence does reach the screen.
    ; pixmap = XCreatePixmap(dpy, win, w, h, depth), created once — at
    ; the WINDOW size, so smaller fbs blit inside it
    MOV RAX, [gfx_win_pix]
    TEST RAX, RAX
    JNZ gfx_wp_have_pix2
    MOV RDI, [gfx_win_dpy]
    MOV RSI, [gfx_win_win]
    MOV EDX, [gfx_win_w]
    MOV ECX, [gfx_win_h]
    MOV R8D, 24               ; depth matches the default visual
    CALL [gfx_win_fn+192]
    MOV [gfx_win_pix], RAX
    TEST RAX, RAX
    JZ gfx_wp_fail           ; XCreatePixmap failed: no CopyArea (a null
                             ; drawable would kill the process through
                             ; Xlib's default error handler)
gfx_wp_have_pix2:
    ; XPutImage(dpy, pixmap, gc, img, 0,0, 0,0, win_w, win_h) — the image
    ; covers the whole staged buffer; C args 7..10 = dest_x, dest_y,
    ; width, height; pushed in reverse so at the call [rsp]=dest_x,
    ; [rsp+8]=dest_y, [rsp+16]=width, [rsp+24]=height
    MOV RDI, [gfx_win_dpy]
    MOV RSI, [gfx_win_pix]
    MOV RDX, [gfx_win_gc]
    MOV RCX, [gfx_win_img]
    XOR R8, R8
    XOR R9, R9
    PUSH qword [gfx_win_h]
    PUSH qword [gfx_win_w]
    PUSH 0
    PUSH 0
    CALL [gfx_win_fn+64]
    ADD RSP, 32
    ; XSync(dpy, False) — the server must finish the PutImage before
    ; the CopyArea reads the pixmap, or the first frames race
    MOV RDI, [gfx_win_dpy]
    XOR RSI, RSI
    CALL [gfx_win_fn+216]
    ; XCopyArea(dpy, src=pixmap, dst=win, gc, src_x=0, src_y=0,
    ;           dst_x=0, dst_y=0, width=win_w, height=win_h) — C args
    ; 7..10 = width, height, dst_x, dst_y (the wire puts dst-x/dst-y
    ; BEFORE width/height); pushed in reverse so at the call [rsp]=width,
    ; [rsp+8]=height, [rsp+16]=dst_x, [rsp+24]=dst_y
    MOV RDI, [gfx_win_dpy]
    MOV RSI, [gfx_win_pix]
    MOV RDX, [gfx_win_win]
    MOV RCX, [gfx_win_gc]
    XOR R8, R8
    XOR R9, R9
    PUSH 0
    PUSH 0
    PUSH qword [gfx_win_h]
    PUSH qword [gfx_win_w]
    CALL [gfx_win_fn+208]
    ADD RSP, 32
    ; XFlush(dpy)
    MOV RDI, [gfx_win_dpy]
    CALL [gfx_win_fn+80]
    XOR EAX, EAX
    ADD RSP, 56
    POP RBX
    POP RBP
    RET

gfx_wp_fail:
    MOV EAX, 1
    NEG EAX
    ADD RSP, 56
    POP RBX
    POP RBP
    RET
gfx_wp_sizemiss:
    MOV EAX, 2
    NEG EAX
    ADD RSP, 56
    POP RBX
    POP RBP
    RET

; ---------------------------------------------------------------------------
; gfx.win_poll() -> 0 no event, 1 quit, 2 size changed (gfx.width/height
; return the new size), (keysym << 8) | 3 key press
; Drains the X event queue: DestroyNotify (17) -> quit, ConfigureNotify
; (22) -> re-stage the pipeline at the new size and report, Expose (12)
; -> repaint from the Pixmap, KeyPress (2) -> a generic key event.
.global gfx_win_poll
gfx_win_poll:
    PUSH RBP
    MOV RBP, RSP
    SUB RSP, 224             ; XEvent buffer at RBP-224 (232-8: keep rsp%16==0 at the Xlib calls)
    MOV EAX, [gfx_win_open_f]
    TEST EAX, EAX
    JZ gfx_wp_none
    ; Xephyr (kdrive) doesn't deliver ConfigureNotify to the resized window
    ; itself, so poll the server geometry directly — but RATE-LIMITED to
    ; once per ~16 ms: the app's poll loop is a tight spin and an unthrottled
    ; per-iteration server round trip hammers the X server (and can stall a
    ; busy composited desktop).
    ; clock_gettime(CLOCK_MONOTONIC, &ts) — syscall 228 into the event
    ; buffer tail (unused scratch at this point)
    MOV RAX, [gfx_win_lsec]
    OR RAX, [gfx_win_lnsec]
    JZ gfx_wpl_probe          ; never probed: go now
    MOV RAX, 228              ; SYS_clock_gettime
    MOV RDI, 1                ; CLOCK_MONOTONIC
    LEA RSI, [RBP-40]         ; timespec scratch (sec @ -40, nsec @ -32)
    SYSCALL
    ; elapsed ns = (sec-last)*1e9 + nsec-last
    MOV RAX, [RBP-40]
    SUB RAX, [gfx_win_lsec]
    MOV RDI, 1000000000
    ; (imul with a big imm misencodes — use a register)
    MOV RSI, RDI
    IMUL RAX, RSI
    MOV RDI, [RBP-32]
    SUB RDI, [gfx_win_lnsec]
    ADD RAX, RDI
    ; skip the probe when less than 16 ms elapsed
    CMP RAX, 16000000
    JB gfx_wpl_evct
    MOV RAX, [RBP-40]
    MOV [gfx_win_lsec], RAX
    MOV RAX, [RBP-32]
    MOV [gfx_win_lnsec], RAX
gfx_wpl_probe:
    ; XGetGeometry(dpy, win, &root, &x, &y, &w, &h, &border, &depth) —
    ; 6 reg args + 3 stack out-pointers, pushed in reverse (h, border,
    ; depth so at the call [rsp]=h, [rsp+8]=border, [rsp+16]=depth),
    ; plus 8 bytes of padding: the 3 pushes alone leave rsp%16 == 8 at
    ; the call and XGetGeometry's SSE prologue faults on the misalignment
    MOV RDI, [gfx_win_dpy]
    MOV RSI, [gfx_win_win]
    LEA RDX, [RBP-40]        ; root
    LEA RCX, [RBP-48]        ; x
    LEA R8, [RBP-56]         ; y
    LEA R9, [RBP-64]         ; w
    SUB RSP, 8
    LEA RAX, [RBP-216]       ; depth (arg 9)
    PUSH RAX
    LEA RAX, [RBP-224]       ; border_width (arg 8)
    PUSH RAX
    LEA RAX, [RBP-72]        ; h (arg 7)
    PUSH RAX
    CALL [gfx_win_fn+240]
    ADD RSP, 32
    TEST RAX, RAX
    JZ gfx_wpl_xrfail
    JMP gfx_wpl_xrok
gfx_wpl_xrfail:
    JMP gfx_wpl_evct
gfx_wpl_xrok:
    ; compare via 32-bit register loads — a memory-operand compare compiles
    ; to a QWORD load that folds the neighbouring dword into the test
    ; (the header warning), making equal sizes compare unequal and the
    ; resize fire on every poll
    MOV EAX, [RBP-64]
    MOV ECX, [gfx_win_w]
    CMP EAX, ECX
    JNE gfx_wpl_geo
    MOV EAX, [RBP-72]
    MOV ECX, [gfx_win_h]
    CMP EAX, ECX
    JE gfx_wpl_evct
gfx_wpl_geo:
    MOV EDI, [RBP-64]
    MOV ESI, [RBP-72]
    ; degenerate sizes: ignore (unmap oscillation)
    TEST EDI, EDI
    JZ gfx_wpl_evct
    TEST ESI, ESI
    JZ gfx_wpl_evct
    CALL gfx_win_resize
gfx_wpl_evct:
    ; a size change reported by an earlier event rides ahead of the queue
    MOV EAX, [gfx_win_evct]
    TEST EAX, EAX
    JZ gfx_wpl_pump
    MOV dword [gfx_win_evct], 0
    MOV EAX, 2               ; resize event: gfx.width/height are updated
    ADD RSP, 224
    POP RBP
    RET
    ; install the lenient error handler (set once after open)
    MOV RDI, [gfx_win_dpy]
    LEA RSI, [gfx_xerr_handler]
    CALL [gfx_win_fn+248]
gfx_wpl_loop:
gfx_wpl_pump:
    MOV RDI, [gfx_win_dpy]
    CALL [gfx_win_fn+88]
    TEST RAX, RAX
    JLE gfx_wp_none
    MOV RDI, [gfx_win_dpy]
    LEA RSI, [RBP-224]
    CALL [gfx_win_fn+96]
    MOVZX EAX, byte [RBP-224]  ; event.type (first 4 bytes, int)
    CMP EAX, 17                ; DestroyNotify
    JE gfx_wpl_quit
    CMP EAX, 2                 ; KeyPress
    JE gfx_wpl_key
    CMP EAX, 22                ; ConfigureNotify: the window (re)size
    JE gfx_wpl_config
    CMP EAX, 12                ; Expose: the server discarded the window
    JNE gfx_wpl_loop           ; contents — repaint from the pixmap
    ; skip the repaint when no Pixmap exists yet (after a resize, before
    ; the next present) — CopyArea with a null drawable kills the app
    MOV RSI, [gfx_win_pix]
    TEST RSI, RSI
    JZ gfx_wpl_loop
    ; XCopyArea(dpy, src=pixmap, dst=win, gc, 0,0, 0,0, w, h) — same
    ; stack-arg layout as in win_present: args 7..10 = width, height,
    ; dst_x, dst_y pushed in reverse
    MOV RDI, [gfx_win_dpy]
    MOV RDX, [gfx_win_win]
    MOV RCX, [gfx_win_gc]
    XOR R8, R8
    XOR R9, R9
    PUSH qword [gfx_win_h]
    PUSH qword [gfx_win_w]
    PUSH 0
    PUSH 0
    CALL [gfx_win_fn+208]
    ADD RSP, 32
    JMP gfx_wpl_loop
gfx_wpl_config:
    ; the new client size rides in XConfigureEvent (64-bit layout):
    ; type@0, serial@8, send_event@16, display@24, event@32, window@40,
    ; x@48, y@52, width@56, height@60, border_width@64
    MOV EDI, [RBP-224+56]    ; width
    MOV ESI, [RBP-224+60]    ; height
    ; X servers (Xephyr, XWayland) often deliver a resize as several
    ; ConfigureNotify steps (width first, height a moment later). Coalesce:
    ; drain the queue, keeping only the LAST ConfigureNotify, so the app
    ; re-renders once at the final size. Non-Configure events during the
    ; drain are dropped — the Expose that follows the resize repaints, and
    ; key events during a live drag are noise.
    MOV dword [gfx_win_exct2], 64
gfx_wpl_coalesce:
    DEC dword [gfx_win_exct2]
    JZ gfx_wpl_config2       ; storm guard: stop draining after 64 events
    MOV RDI, [gfx_win_dpy]
    CALL [gfx_win_fn+88]     ; XPending
    TEST RAX, RAX
    JZ gfx_wpl_config2
    MOV RDI, [gfx_win_dpy]
    LEA RSI, [RBP-224]
    CALL [gfx_win_fn+96]     ; XNextEvent (overwrites the buffer)
    MOVZX EAX, byte [RBP-224]
    CMP EAX, 22
    JNE gfx_wpl_coalesce     ; drop non-Configure during the drain
    MOV EDI, [RBP-224+56]
    MOV ESI, [RBP-224+60]
    JMP gfx_wpl_coalesce     ; keep draining — a later event may follow
    ; ignore degenerate sizes (WM oscillation, unmap)
    TEST EDI, EDI
    JZ gfx_wpl_loop
    TEST ESI, ESI
    JZ gfx_wpl_loop
    ; same size = the WM just moved us; nothing to re-stage
    ; (32-bit register compare — see the XGetGeometry check above)
    MOV EAX, [gfx_win_w]
    CMP EDI, EAX
    JNE gfx_wpl_config2
    MOV EAX, [gfx_win_h]
    CMP ESI, EAX
    JE gfx_wpl_loop
gfx_wpl_config2:
    CALL gfx_win_resize
    JMP gfx_wpl_loop         ; keep draining; evct reports once at the end
gfx_wpl_quit:
    MOV dword [gfx_win_open_f], 0
    MOV EAX, 1
    ADD RSP, 224
    POP RBP
    RET
gfx_wpl_key:
    ; generic key event: (3 | keysym<<8) — keysym needs XLookupKeysym;
    ; report the raw event detail (byte 1 of the event = keycode high)
    MOVZX EAX, byte [RBP-223]
    SHL EAX, 8
    OR EAX, 3
    ADD RSP, 224
    POP RBP
    RET
gfx_wp_none:
    XOR EAX, EAX
    ADD RSP, 224
    POP RBP
    RET

; ---------------------------------------------------------------------------
; gfx.win_width() -> the window's current width, -1 when no window
.global gfx_win_width
gfx_win_width:
    MOV EAX, [gfx_win_open_f]
    TEST EAX, EAX
    JZ gfx_ww_none
    MOV EAX, [gfx_win_w]
    RET
gfx_ww_none:
    MOV EAX, 1
    NEG EAX
    RET

; ---------------------------------------------------------------------------
; gfx.win_height() -> the window's current height, -1 when no window
.global gfx_win_height
gfx_win_height:
    MOV EAX, [gfx_win_open_f]
    TEST EAX, EAX
    JZ gfx_wh_none
    MOV EAX, [gfx_win_h]
    RET
gfx_wh_none:
    MOV EAX, 1
    NEG EAX
    RET

; ---------------------------------------------------------------------------
; gfx.win_size(out) -> 0; writes width/height as two dwords at out
; (VM-space pointer, like every stdlib pointer arg). Kept for the
; two-value read without a packed split on the caller side.
.global gfx_win_size
gfx_win_size:
    PUSH RBX
    MOV RBX, RDI
    ADD RBX, R15             ; out (host)
    MOV EAX, [gfx_win_open_f]
    TEST EAX, EAX
    JZ gfx_ws_none
    MOV EAX, [gfx_win_w]
    MOV [RBX], EAX
    MOV EAX, [gfx_win_h]
    MOV [RBX+4], EAX
    XOR EAX, EAX
    POP RBX
    RET
gfx_ws_none:
    MOV EAX, 1
    NEG EAX
    POP RBX
    RET

; ---------------------------------------------------------------------------
; gfx.win_resizable(lock) -> 0
; lock = 1: pin the window at its current size (PMinSize|PMaxSize);
; lock = 0: clear the size hints (flags = 0) — resizable again.
.global gfx_win_resizable
gfx_win_resizable:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    SUB RSP, 8               ; rbp+rbx saved: rsp%16 == 0 at the Xlib calls
    MOV EAX, [gfx_win_open_f]
    TEST EAX, EAX
    JZ gfx_wrl_done
    MOV [RBP-8], RDI         ; lock arg (first arg = RDI)
    ; zero the whole scratch struct, then fill the fields
    LEA RDI, [gfx_win_hints]
    MOV ECX, 16
    XOR EAX, EAX
gfx_wrl_zero:
    MOV [RDI], RAX
    MOV [RDI+8], RAX
    ADD RDI, 16
    DEC ECX
    JNZ gfx_wrl_zero
    LEA RDI, [gfx_win_hints]
    CMP dword [RBP-8], 0     ; lock = 0 → unlock
    JNE gfx_wrl_lock
    ; unlock: an all-zero struct = no hints
    MOV qword [RDI], 0
    JMP gfx_wrl_apply
gfx_wrl_lock:
    MOV EAX, [gfx_win_w]
    MOV [RDI+24], EAX        ; min_width
    MOV [RDI+32], EAX        ; max_width
    MOV EAX, [gfx_win_h]
    MOV [RDI+28], EAX        ; min_height
    MOV [RDI+36], EAX        ; max_height
    MOV RAX, 48              ; PMinSize(16)|PMaxSize(32)
    MOV [RDI], RAX           ; flags (long)
gfx_wrl_apply:
    MOV RDI, [gfx_win_dpy]
    MOV RSI, [gfx_win_win]
    LEA RDX, [gfx_win_hints]
    CALL [gfx_win_fn+224]    ; XSetWMNormalHints
    MOV RDI, [gfx_win_dpy]
    CALL [gfx_win_fn+80]     ; XFlush
gfx_wrl_done:
    XOR EAX, EAX
    ADD RSP, 8
    POP RBX
    POP RBP
    RET

; ---------------------------------------------------------------------------
; gfx.win_close() -> 0
.global gfx_win_close
gfx_win_close:
    PUSH RBP
    MOV RBP, RSP
    SUB RSP, 16              ; push rbp leaves rsp%16==0; 16 ≡ 0 keeps it
    MOV EAX, [gfx_win_open_f]
    TEST EAX, EAX
    JZ gfx_wc_ret
    MOV dword [gfx_win_open_f], 0
    ; free the present path's server-side Pixmap
    MOV RDI, [gfx_win_dpy]
    MOV RSI, [gfx_win_pix]
    TEST RSI, RSI
    JZ gfx_wc_nopix
    CALL [gfx_win_fn+200]    ; XFreePixmap
    MOV qword [gfx_win_pix], 0
gfx_wc_nopix:
    MOV RDI, [gfx_win_dpy]
    MOV RSI, [gfx_win_win]
    CALL [gfx_win_fn+120]    ; XDestroyWindow
    MOV RDI, [gfx_win_dpy]
    CALL [gfx_win_fn+128]    ; XCloseDisplay
gfx_wc_ret:
    XOR EAX, EAX
    ADD RSP, 16
    POP RBP
    RET
