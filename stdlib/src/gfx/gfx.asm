; gfx.asm — stdlib.gfx entry: includes every gfx sub-namespace.
; core   — state block, colors, pixel, clear
; shapes — line primitives (hline/vline)
; text   — 8x8 monospace glyph rendering
.include "core.asm"
.include "shapes.asm"
.include "text.asm"
