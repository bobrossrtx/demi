; slice.asm — stdlib.memory.slice: growable i32 slices over the
; [len:4][pad:4][elem0:8][elem1:8]... header protocol used by sys.alloc arrays.
; A slice value is the address of its FIRST ELEMENT (the 4-byte
; length header sits at element_addr - 4; elements are 8 bytes apart —
; the DASM encodes R8-R15 element stores as 64-bit, so the stride is 8).

; slice.new has no .so-side allocator (the engine owns the heap) —
; create storage with sys.alloc in Demi, then call slice.init.

; slice.init(buf_vm, count) -> element-0 address (writes the header)
; The caller provides raw memory (e.g. from sys.alloc).
.global memory_slice_init
memory_slice_init:
    MOV R8, RDI             ; buf (VM)
    ADD R8, R15             ; host
    MOV [R8], RSI           ; header: count
    MOV RDI, R8
    ADD RDI, 4              ; element region start (host)
    MOV RCX, RSI
    SHL RCX, 3              ; count*8 bytes (8-byte stride: the DASM
                            ; encodes R8-R15 element stores as 64-bit)
    XOR EAX, EAX
memory_slice_init_zero:
    TEST RCX, RCX
    JZ memory_slice_init_done
    MOV byte [RDI], AL
    INC RDI
    DEC RCX
    JMP memory_slice_init_zero
memory_slice_init_done:
    SUB R8, R15
    LEA RAX, [R8+4]         ; VM address of element 0
    RET

; slice.len(slice) -> element count
.global memory_slice_len
memory_slice_len:
    ADD RDI, R15
    MOV EAX, [RDI-4]
    RET

; slice.get(slice, i) -> element (0 when out of range)
.global memory_slice_get
memory_slice_get:
    ADD RDI, R15
    MOV EAX, [RDI-4]        ; len
    CMP RSI, RAX
    JGE memory_slice_get_oob
    TEST RSI, RSI
    JL memory_slice_get_oob
    MOV RAX, [RDI+RSI*8]
    RET
memory_slice_get_oob:
    XOR EAX, EAX
    RET

; slice.set(slice, i, val) -> 0 ok / -1 out of range
.global memory_slice_set
memory_slice_set:
    ADD RDI, R15
    MOV EAX, [RDI-4]
    CMP RSI, RAX
    JGE memory_slice_set_oob
    TEST RSI, RSI
    JL memory_slice_set_oob
    MOV [RDI+RSI*8], EDX
    XOR EAX, EAX
    RET
memory_slice_set_oob:
    MOV EAX, 0xFFFFFFFF   ; -1
    RET

; slice.push(slice, val, spare) -> new element-0 address
; Appends val IF there is room (the header slot count < spare); returns
; the (possibly unchanged) element address, or -1 when full.
.global memory_slice_push
memory_slice_push:
    ADD RDI, R15
    MOV EAX, [RDI-4]        ; len
    CMP RAX, RDX            ; len >= spare?
    JGE memory_slice_push_full
    MOV [RDI+RAX*8], RSI    ; store at index len
    INC EAX
    MOV [RDI-4], EAX        ; len++
    SUB RDI, R15            ; back to the VM-space element address
    MOV RAX, RDI
    RET
memory_slice_push_full:
    MOV EAX, 0xFFFFFFFF   ; -1
    RET

; slice.fill(slice, val, count) -> count. Writes val into elements
; [0, count) of the slice (the caller's count must be <= the allocated
; slot count).
.global memory_slice_fill
memory_slice_fill:
    ADD RDI, R15            ; element base host
    XOR RCX, RCX
slice_fill_loop:
    CMP RCX, RDX
    JGE slice_fill_done
    MOV dword [RDI+RCX*8], ESI
    INC RCX
    JMP slice_fill_loop
slice_fill_done:
    MOV RAX, RDX
    RET

; slice.reverse(slice, count) -> count. Reverses elements [0, count).
.global memory_slice_reverse
memory_slice_reverse:
    ADD RDI, R15
    MOV RDX, RSI            ; count (arg 1 in the 2-arg signature)
    XOR RCX, RCX            ; front index
    MOV R8, RDX
    DEC R8                  ; back index
slice_rev_loop:
    CMP RCX, R8
    JGE slice_rev_done
    MOV EAX, dword [RDI+RCX*8]
    MOV R9D, dword [RDI+R8*8]
    MOV dword [RDI+RCX*8], R9D
    MOV dword [RDI+R8*8], EAX
    INC RCX
    DEC R8
    JMP slice_rev_loop
slice_rev_done:
    MOV RAX, RDX
    RET

; slice.find(slice, count, val) -> the first index holding val, or -1.
.global memory_slice_find
memory_slice_find:
    ADD RDI, R15
    MOV R8, RSI             ; count (arg 1)
    MOV R9, RDX             ; val (arg 2)
    XOR RCX, RCX
slice_find_loop:
    CMP RCX, R8
    JGE slice_find_notfound
    CMP dword [RDI+RCX*8], R9D
    JE slice_find_hit
    INC RCX
    JMP slice_find_loop
slice_find_hit:
    MOV RAX, RCX
    RET
slice_find_notfound:
    MOV EAX, 0xFFFFFFFF
    RET

; slice.sort(slice, count) -> count. Insertion sort ascending on
; elements [0, count) — O(n^2), correct and stable for small slices.
.global memory_slice_sort
memory_slice_sort:
    ADD RDI, R15            ; element base
    MOV EBX, ESI            ; count (arg 1 in the 2-arg signature)
    MOV EDX, 1              ; i = 1 (32-bit regs: the DASM encodes R8-R15
                            ; loads/stores as 64-bit, which would scramble
                            ; the 4-byte elements)
slice_sort_outer:
    CMP EDX, EBX
    JGE slice_sort_done
    MOV EAX, dword [RDI+EDX*8]   ; key
    MOV ECX, EDX               ; j = i
slice_sort_inner:
    TEST ECX, ECX
    JZ slice_sort_place
    CMP dword [RDI+ECX*8-8], EAX
    JLE slice_sort_place
    ; a[j] = a[j-1] via the stack (no spare 32-bit register)
    PUSH dword [RDI+ECX*8-8]
    POP dword [RDI+ECX*8]
    DEC ECX
    JMP slice_sort_inner
slice_sort_place:
    MOV dword [RDI+ECX*8], EAX
    INC EDX
    JMP slice_sort_outer
slice_sort_done:
    MOV EAX, EDX
    RET
