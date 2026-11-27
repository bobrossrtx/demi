.text
; file.asm — stdlib.io.file: filesystem access via raw syscalls.
; Path args are VM-space offsets translated with r15. Syscalls used:
;   open = 2, read = 0, write = 1, close = 3, unlink = 87, lseek = 8.
; exists uses open+close (portable, no stat struct packing).
; Flags for open: O_RDONLY=0, O_WRONLY=1, O_RDWR=2, O_CREAT=64,
; O_TRUNC=512, O_APPEND=1024 — the caller ORs what it needs.

; file.open(path_vm, flags) -> fd (>= 0), or -errno on failure.
; rdi = path_vm, rsi = flags. open(path, flags, mode): the path is
; translated, flags passed through, mode = 0.
.global io_file_open
io_file_open:
    MOV RDX, 438            ; mode 0644 (rw-r--r--) — applies when O_CREAT
                            ; is set; ignored otherwise
    MOV RAX, RSI            ; flags -> arg 2
    ADD RDI, R15            ; path host -> arg 1
    MOV RSI, RAX
    MOV RAX, 2              ; SYS_open
    SYSCALL
    RET

; file.read(fd, buf_vm, n) -> bytes read (>= 0), or -errno.
.global io_file_read
io_file_read:
    MOV RAX, 0              ; SYS_read
    ADD RSI, R15            ; buf host
    SYSCALL
    RET

; file.write(fd, buf_vm, n) -> bytes written (>= 0), or -errno.
.global io_file_write
io_file_write:
    MOV RAX, 1              ; SYS_write
    ADD RSI, R15            ; buf host
    SYSCALL
    RET

; file.close(fd) -> 0, or -errno.
.global io_file_close
io_file_close:
    MOV RAX, 3              ; SYS_close
    SYSCALL
    RET

; file.delete(path_vm) -> 0, or -errno. (unlink)
.global io_file_delete
io_file_delete:
    ADD RDI, R15            ; path host
    MOV RAX, 87             ; SYS_unlink
    SYSCALL
    RET

; file.exists(path_vm) -> 1 when the path can be opened, else 0.
; Opens O_RDONLY and closes immediately — avoids stat struct packing.
.global io_file_exists
io_file_exists:
    ADD RDI, R15            ; path host
    XOR RSI, RSI            ; O_RDONLY
    XOR RDX, RDX
    MOV RAX, 2              ; SYS_open
    SYSCALL
    CMP RAX, 0
    JL io_fexists_no
    MOV RDI, RAX            ; fd
    MOV RAX, 3              ; SYS_close
    SYSCALL
    MOV EAX, 1
    RET
io_fexists_no:
    XOR EAX, EAX
    RET

; file.size(path_vm) -> the file size in bytes (open + lseek to the end
; + close), or -errno.
.global io_file_size
io_file_size:
    ADD RDI, R15            ; path host
    XOR RSI, RSI            ; O_RDONLY
    XOR RDX, RDX
    MOV RAX, 2              ; SYS_open
    SYSCALL
    CMP RAX, 0
    JL io_fsize_fail        ; RAX = -errno
    MOV RDI, RAX            ; fd
    MOV RSI, 0              ; offset 0
    MOV RDX, 2              ; SEEK_END
    MOV RAX, 8              ; SYS_lseek
    SYSCALL                 ; RAX = size
    MOV R9, RAX             ; save size
    MOV RAX, 3              ; SYS_close (fd still in RDI)
    SYSCALL
    MOV RAX, R9
    RET
io_fsize_fail:
    RET
