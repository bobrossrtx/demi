; dir.asm — stdlib.fs: directory listing via raw syscalls.
; Linux x86-64 syscall numbers (the stdlib asm targets native x86-64
; directly; in VM mode these symbols run through the dlopen'd stdlib
; .so, never through the VM's INT 0x80 layer). VM-space pointers are
; translated with r15 (see common.asm for the ABI).
; Syscalls used:
;   open = 2, getdents64 = 217, close = 3, stat = 4, mkdir = 83,
;   unlink = 87, rmdir = 84.
;
; fs.read returns RAW dirent64 records:
;   +0  d_ino    qword
;   +8  d_off    qword
;   +16 d_reclen word
;   +18 d_type   byte (4 = DT_DIR, 8 = DT_REG, 0 = DT_UNKNOWN, ...)
;   +19 d_name   NUL-terminated
; The caller (Demi side) walks records by d_reclen. Keeping the parsing
; in Demi keeps this module stateless — no .bss/.data state, so native
; blob linking is safe (see the win.asm note on .bss and brk).

.text

; fs.open(path_vm) -> dirfd (>= 0), or -errno.
; Opens with O_RDONLY|O_DIRECTORY (0x10000) so the kernel rejects
; non-directories up front (ENOTDIR).
.global fs_open
fs_open:
    ADD RDI, R15            ; path host
    MOV RSI, 0x10000        ; O_RDONLY | O_DIRECTORY
    MOV RDX, 0
    MOV RAX, 2              ; SYS_open
    SYSCALL
    RET

; fs.read(dirfd, buf_vm, len) -> bytes of dirent64 records (>= 0),
; 0 at end of listing, or -errno. Raw getdents64.
.global fs_read
fs_read:
    ADD RSI, R15            ; buf host
    MOV RAX, 217            ; SYS_getdents64
    SYSCALL
    RET

; fs.close(dirfd) -> 0, or -errno.
.global fs_close
fs_close:
    MOV RAX, 3              ; SYS_close
    SYSCALL
    RET

; fs.is_dir(path_vm) -> 1 when the path is a directory, 0 when it is
; not, or -errno on failure (e.g. ENOENT). Uses stat and tests the
; mode's file-type bits (S_IFMT = 0170000, S_IFDIR = 0040000).
; struct stat on x86-64: st_mode is a 32-bit field at offset 24.
; The stat buffer lives on our own stack (144 bytes, aligned).
.global fs_is_dir
fs_is_dir:
    ADD RDI, R15            ; path host
    SUB RSP, 152            ; struct stat + alignment slack
    MOV RSI, RSP
    MOV RAX, 4              ; SYS_stat
    SYSCALL
    CMP RAX, 0
    JL fs_isdir_fail
    MOV EDX, [RSP+24]       ; st_mode
    AND EDX, 0xF000         ; S_IFMT
    CMP EDX, 0x4000         ; S_IFDIR
    JNE fs_isdir_no
    MOV EAX, 1
    ADD RSP, 152
    RET
fs_isdir_no:
    XOR EAX, EAX
    ADD RSP, 152
    RET
fs_isdir_fail:
    ADD RSP, 152            ; RAX = -errno from stat
    RET

; fs.mkdir(path_vm, mode) -> 0, or -errno.
.global fs_mkdir
fs_mkdir:
    ADD RDI, R15            ; path host
    MOV RAX, 83             ; SYS_mkdir
    SYSCALL
    RET

; fs.delete(path_vm) -> 0, or -errno. Removes a FILE (unlink).
.global fs_delete
fs_delete:
    ADD RDI, R15            ; path host
    MOV RAX, 87             ; SYS_unlink
    SYSCALL
    RET

; fs.rmdir(path_vm) -> 0, or -errno. Removes an EMPTY directory.
.global fs_rmdir
fs_rmdir:
    ADD RDI, R15            ; path host
    MOV RAX, 84             ; SYS_rmdir
    SYSCALL
    RET
