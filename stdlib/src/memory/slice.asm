; slice.asm — stdlib.memory.slice: growable i32 slices over the
; [len:4][elem0][elem1]... header protocol used by sys.alloc arrays.
; A slice value is the address of its FIRST ELEMENT (header at -4).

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
    SHL RCX, 2              ; count*4 bytes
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
    MOV RAX, [RDI+RSI*4]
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
    MOV [RDI+RSI*4], EDX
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
    MOV [RDI+RAX*4], RSI    ; store at index len
    INC EAX
    MOV [RDI-4], EAX        ; len++
    SUB RDI, R15            ; back to the VM-space element address
    MOV RAX, RDI
    RET
memory_slice_push_full:
    MOV EAX, 0xFFFFFFFF   ; -1
    RET
