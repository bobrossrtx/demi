; gfx.asm — stdlib.gfx entry: includes every gfx sub-namespace.
; core   — state block v2, colors, pixel, clear, clip
; shapes — lines, circles, invert
; text   — glyph rendering (built-in 8x8 + GFNT fonts), measurement
; font   — GFNT font registry (load/select/free/info)
.include "core.asm"
.include "shapes.asm"
.include "text.asm"
.include "blit.asm"
.include "console.asm"
.include "image.asm"
; win.asm is the X11 window backend (Linux-only): it externs dlopen/dlsym,
; which have no Windows loader equivalent, and a PE DLL cannot carry
; undefined symbols. gfx on Windows arrives with the slice-4 Win32 backend.
.ifndef __PLATFORM_WINDOWS__
.include "win.asm"
.endif
