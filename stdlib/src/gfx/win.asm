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
gfx_win_evt:    .resb 192  ; XEvent scratch for the expose wait
gfx_win_exct:   .resb 4    ; expose-wait event budget counter
gfx_win_fn:     .resb 240  ; resolved X11 function pointers (30 slots)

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
; the name table holds the ADDRESSES of the name strings; DASM's .dq
; takes literals only, so build it from .dd pairs (64-bit = 2 x 32-bit
; halves; the strings live in the first 4 GB of the image? No —
; addresses are full 64-bit. Use a runtime-built table instead: the
; resolve loop takes the name pointer from a computed location —
; simplest: store the 17 name LABEL ADDRESSES via .dd low/high pairs
; is fragile. Instead: names are FIXED ORDER — resolve them with a
; jump-table switch (17 cases) rather than a data table.

gfx_win_libname: DB "libX11.so.6", 0
; XSizeHints scratch (123 bytes standard, zero-initialized in .data);
; fields used: flags@0, min/max width/height @24..39
gfx_win_hints:   .resb 128
gfx_win_cname:   DB "C", 0
gfx_win_title:   DB "DemiEngine", 0

.text
; ---------------------------------------------------------------------------
; gfx.win_open(w, h) -> 1 ok, -1 failure
; RDI = w, RSI = h. dlopens libX11, resolves the function table, opens
; the display, creates an 8x8-window's worth of state: window, GC,
; ZPixmap XImage over an mmap'd w*h*4 buffer, maps the window.
; XEvent mask: KeyPressMask | StructureNotifyMask (0x20001) so a
; window-destroy surfaces as quit without WM atom bookkeeping.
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
    ; store w/h
    MOV RAX, [RBP-8]
    MOV [gfx_win_w], EAX
    MOV RAX, [RBP-16]
    MOV [gfx_win_h], EAX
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
    ; XSetWMNormalHints(dpy, win, hints) with PMinSize|PMaxSize — the
    ; framebuffer is fixed-size, so forbid the WM from resizing the
    ; window (a resize blanks the contents to the background pixel)
    ; XSizeHints (64-bit: long = 8): flags@0, x@8, y@12, width@16,
    ; height@20, min_width@24, min_height@28, max_width@32, max_height@36
    MOV RDI, RBX
    MOV RSI, [gfx_win_win]
    LEA RDX, [gfx_win_hints]
    MOV EAX, [RBP-8]         ; w
    MOV [RDX+24], EAX        ; min_width
    MOV [RDX+32], EAX        ; max_width
    MOV EAX, [RBP-16]        ; h
    MOV [RDX+28], EAX        ; min_height
    MOV [RDX+36], EAX        ; max_height
    MOV RAX, 384             ; PMinSize|PMaxSize
    MOV [RDX], RAX           ; flags (long)
    CALL [gfx_win_fn+224]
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
; gfx.win_present(fb_vm, w, h) -> 0 ok, -1 no window / size mismatch
; The fb dwords 0x00RRGGBB have LE byte order B,G,R,X — the same
; layout X11 ZPixmap 24/32-bit wants, so present is a plain copy
; (XPutImage reads the mmap'd buffer that the load wrote into; here we
; copy the caller's fb into the mmap'd buffer).
.global gfx_win_present
gfx_win_present:
    PUSH RBP
    MOV RBP, RSP
    PUSH RBX
    SUB RSP, 40              ; keep rsp 16-aligned at the Xlib calls
    MOV EAX, [gfx_win_open_f]
    TEST EAX, EAX
    JZ gfx_wp_fail
    ; size check (dword globals: EAX loads zero-extend, matching the
    ; .resb 4 widths — a 64-bit load would fold the neighbouring field in)
    MOV EAX, [gfx_win_w]
    CMP EAX, ESI
    JNE gfx_wp_fail
    MOV EAX, [gfx_win_h]
    CMP EAX, EDX
    JNE gfx_wp_fail
    ; copy fb (VM) -> mmap buffer, w*h dwords (w/h are dword globals —
    ; 32-bit loads; a 64-bit load folds the neighbouring field in)
    ; src host: the fb lives in the mmap'd VM region — the .dem's
    ; sys.alloc returns VM-space addresses (0x10000+) and the compiled
    ; code resolves them as VM base + offset (R15 = the VM base).
    MOV RAX, RDI
    ADD RAX, R15             ; src host
    MOV RSI, [gfx_win_buf]   ; dst host
    MOV ECX, [gfx_win_w]
    MOV EDI, [gfx_win_h]
    IMUL ECX, EDI
gfx_wp_copy:
    TEST RCX, RCX
    JZ gfx_wp_copied
    MOV EDI, [RAX]
    MOV [RSI], EDI
    ADD RAX, 4
    ADD RSI, 4
    DEC RCX
    JMP gfx_wp_copy
gfx_wp_copied:
    ; Present through a server-side Pixmap: XPutImage into the pixmap,
    ; then XCopyArea pixmap -> window. GNOME's XWayland never composites
    ; a direct window PutImage (verified with a minimal C client), while
    ; the PutImage->pixmap + CopyArea sequence does reach the screen.
    ; pixmap = XCreatePixmap(dpy, win, w, h, depth), created once
    MOV RAX, [gfx_win_pix]
    TEST RAX, RAX
    JNZ gfx_wp_have_pix
    MOV RDI, [gfx_win_dpy]
    MOV RSI, [gfx_win_win]
    MOV EDX, [gfx_win_w]
    MOV ECX, [gfx_win_h]
    MOV R8D, 24               ; depth matches the default visual
    CALL [gfx_win_fn+192]
    MOV [gfx_win_pix], RAX
gfx_wp_have_pix:
    ; XPutImage(dpy, pixmap, gc, img, 0,0, 0,0, w, h) — C args 7..10 =
    ; dest_x, dest_y, width, height; pushed in reverse so at the call
    ; [rsp]=dest_x, [rsp+8]=dest_y, [rsp+16]=width, [rsp+24]=height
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
    ;           dst_x=0, dst_y=0, width=w, height=h) — C args 7..10 =
    ; width, height, dst_x, dst_y (the wire puts dst-x/dst-y BEFORE
    ; width/height); pushed in reverse so at the call [rsp]=width,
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
    ADD RSP, 40
    POP RBX
    POP RBP
    RET

gfx_wp_fail:
    MOV EAX, 1
    NEG EAX
    ADD RSP, 40
    POP RBX
    POP RBP
    RET

; ---------------------------------------------------------------------------
; gfx.win_poll() -> 0 no event, 1 quit, (keysym << 8) | 2 key press
; Drains the X event queue: DestroyNotify (17) -> quit, KeyPress (2)
; -> a generic key event.
.global gfx_win_poll
gfx_win_poll:
    PUSH RBP
    MOV RBP, RSP
    SUB RSP, 224             ; XEvent buffer at RBP-224 (232-8: keep rsp%16==0 at the Xlib calls)
    MOV EAX, [gfx_win_open_f]
    TEST EAX, EAX
    JZ gfx_wp_none
    ; while XPending(dpy) > 0: XNextEvent; inspect
gfx_wpl_loop:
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
    CMP EAX, 12                ; Expose: the server discarded the window
    JNE gfx_wpl_loop           ; contents — repaint from the pixmap
    ; XCopyArea(dpy, src=pixmap, dst=win, gc, 0,0, 0,0, w, h) — same
    ; stack-arg layout as in win_present: args 7..10 = width, height,
    ; dst_x, dst_y pushed in reverse
    MOV RDI, [gfx_win_dpy]
    MOV RSI, [gfx_win_pix]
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
gfx_wpl_quit:
    MOV dword [gfx_win_open_f], 0
    MOV EAX, 1
    ADD RSP, 224
    POP RBP
    RET
gfx_wpl_key:
    ; generic key event: (2 | keysym<<8) — keysym needs XLookupKeysym;
    ; report the raw event detail (byte 1 of the event = keycode high)
    MOVZX EAX, byte [RBP-223]
    SHL EAX, 8
    OR EAX, 2
    ADD RSP, 224
    POP RBP
    RET
gfx_wp_none:
    XOR EAX, EAX
    ADD RSP, 224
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
