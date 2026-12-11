; stdlib.asm — the Demi standard library root
; Links the role-based modules together and is the single build entry:
;   demi-engine-debug -A stdlib/src/stdlib.asm --assembly-target x86-elf64 \
;       --shared -o stdlib/build/libdemi_stdlib.so

; Each namespace lives in its own directory and assembles through its
; own entry file (e.g. src/memory/memory.asm includes memory/block.asm),
; so a namespace can be assembled standalone during development.
.include "common.asm"
.include "io/io.asm"
.include "fs/fs.asm"
.include "math/math.asm"
.include "memory/memory.asm"
.include "text/text.asm"
.include "net/net.asm"
.include "crypto/crypto.asm"
.include "gfx/gfx.asm"

