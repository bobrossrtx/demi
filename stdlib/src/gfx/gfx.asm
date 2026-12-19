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
.include "win.asm"
