; stdlib.asm — the Demi standard library root
; Links the role-based modules together and is the single build entry:
;   demi-engine-debug -A stdlib/src/stdlib.asm --assembly-target x86-elf64 \
;       --shared -o stdlib/build/libdemi_stdlib.so

.include "common.asm"
.include "console.asm"
.include "math.asm"
.include "mem.asm"
.include "str.asm"
.include "net.asm"
.include "crypto.asm"

