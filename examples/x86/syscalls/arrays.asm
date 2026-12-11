; ==========================================
; System Call: Dynamic Arrays (x86 32-bit)
; ==========================================
; Demonstrates the DemiEngine dynamic array syscalls:
;   208 = sys_array_new(size)      -> address of element 0
;   209 = sys_array_get(arr, i)    -> value at index i
;   210 = sys_array_set(arr, i, v) -> 0 on success
;   216 = sys_array_len(arr)       -> element count
;
; Array layout: length dword at [arr-4], elements at [arr + i*4]
; Calling convention: R0 = syscall, R3 = arg1, R1 = arg2, R2 = arg3
;
; Expected Output:
;   len=5
;   10 20 30 0 0
;   60

.org 0x80

_start:
    ; --- allocate a 5-element array ---
    LOAD_IMM R0, 208        ; syscall 208 = sys_array_new
    LOAD_IMM R1, 5          ; size = 5
    MOV R3, R1              ; arg1 = size
    INT 0x80                ; R0 = data address
    MOV R8, R0              ; R8 = array pointer (keep in callee-saved reg)

    ; --- array.len(arr) -> should print 5 ---
    LOAD_IMM R0, 216
    MOV R3, R8
    INT 0x80
    MOV R9, R0              ; save length

    ; print "len="
    LOAD_IMM R0, 108        ; 'l'
    OUT R0, 1
    LOAD_IMM R0, 101        ; 'e'
    OUT R0, 1
    LOAD_IMM R0, 110        ; 'n'
    OUT R0, 1
    LOAD_IMM R0, 61         ; '='
    OUT R0, 1

    ; print the length (print_int: syscall 207)
    LOAD_IMM R0, 207
    MOV R3, R9
    INT 0x80

    LOAD_IMM R0, 10         ; newline
    OUT R0, 1

    ; --- store values 10, 20, 30 at indices 0-2 ---
    LOAD_IMM R0, 210        ; syscall 210 = sys_array_set
    MOV R3, R8              ; arg1 = array
    LOAD_IMM R1, 0          ; arg2 = index 0
    LOAD_IMM R2, 10         ; arg3 = value 10
    INT 0x80

    LOAD_IMM R0, 210
    MOV R3, R8
    LOAD_IMM R1, 1
    LOAD_IMM R2, 20
    INT 0x80

    LOAD_IMM R0, 210
    MOV R3, R8
    LOAD_IMM R1, 2
    LOAD_IMM R2, 30
    INT 0x80

    ; --- read all 5 elements back and print them ---
    ; index 0
    LOAD_IMM R0, 209        ; syscall 209 = sys_array_get
    MOV R3, R8
    LOAD_IMM R1, 0
    INT 0x80
    MOV R9, R0
    LOAD_IMM R0, 207        ; print_int
    MOV R3, R9
    INT 0x80
    LOAD_IMM R0, 32         ; space
    OUT R0, 1

    ; index 1
    LOAD_IMM R0, 209
    MOV R3, R8
    LOAD_IMM R1, 1
    INT 0x80
    MOV R9, R0
    LOAD_IMM R0, 207
    MOV R3, R9
    INT 0x80
    LOAD_IMM R0, 32
    OUT R0, 1

    ; index 2
    LOAD_IMM R0, 209
    MOV R3, R8
    LOAD_IMM R1, 2
    INT 0x80
    MOV R9, R0
    LOAD_IMM R0, 207
    MOV R3, R9
    INT 0x80
    LOAD_IMM R0, 32
    OUT R0, 1

    ; index 3 (unset — should be 0 from zeroed allocation)
    LOAD_IMM R0, 209
    MOV R3, R8
    LOAD_IMM R1, 3
    INT 0x80
    MOV R9, R0
    LOAD_IMM R0, 207
    MOV R3, R9
    INT 0x80
    LOAD_IMM R0, 32
    OUT R0, 1

    ; index 4
    LOAD_IMM R0, 209
    MOV R3, R8
    LOAD_IMM R1, 4
    INT 0x80
    MOV R9, R0
    LOAD_IMM R0, 207
    MOV R3, R9
    INT 0x80
    LOAD_IMM R0, 10         ; newline
    OUT R0, 1

    ; --- sum the first three elements: 10+20+30 = 60 ---
    LOAD_IMM R0, 209
    MOV R3, R8
    LOAD_IMM R1, 0
    INT 0x80
    MOV R10, R0

    LOAD_IMM R0, 209
    MOV R3, R8
    LOAD_IMM R1, 1
    INT 0x80
    ADD R10, R0

    LOAD_IMM R0, 209
    MOV R3, R8
    LOAD_IMM R1, 2
    INT 0x80
    ADD R10, R0

    LOAD_IMM R0, 207        ; print the sum
    MOV R3, R10
    INT 0x80
    LOAD_IMM R0, 10         ; newline
    OUT R0, 1

    ; sys_exit(0)
    LOAD_IMM RAX, 1
    LOAD_IMM RBX, 0
    INT 0x80
    HALT
