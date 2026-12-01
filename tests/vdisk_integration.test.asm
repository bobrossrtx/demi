; VirtualDisk Integration Tests
; Run with: demi-engine --sandbox -at tests/vdisk_integration.test.asm

.test "vdisk_sysopen_returns_fd" {
    .description "SYS_OPEN in sandbox returns a VirtualDisk fd (>= 1000)"
    .author "2026-06-09"
    .category "Sandbox"

    ; Store "test.txt\0" at 0x80
    LOAD_IMM EAX, 0x74736574   ; "test"
    STORE EAX, 0x80
    LOAD_IMM EAX, 0x00747874   ; ".txt\0"
    STORE EAX, 0x84

    ; SYS_OPEN("test.txt", O_CREAT|O_WRONLY, 0644)
    LOAD_IMM EAX, 5
    LOAD_IMM EBX, 0x80
    LOAD_IMM ECX, 65
    LOAD_IMM EDX, 420
    INT 0x80

    ; fd should be >= 1000 (VirtualDisk synthetic fd range)
    ; If sandbox is disabled, fd will be small (3 or so).
    HALT

    .assert_reg EAX, 1000
}

.test "vdisk_close_success" {
    .description "SYS_CLOSE on VirtualDisk fd returns 0"
    .author "2026-06-09"
    .category "Sandbox"

    ; Open a file first
    LOAD_IMM EAX, 0x74736574   ; "test"
    STORE EAX, 0x80
    LOAD_IMM EAX, 0x00747874   ; ".txt\0"
    STORE EAX, 0x84

    LOAD_IMM EAX, 5            ; SYS_OPEN
    LOAD_IMM EBX, 0x80
    LOAD_IMM ECX, 65
    LOAD_IMM EDX, 420
    INT 0x80

    ; EAX = fd (should be 1000+). Store for close.
    STORE EAX, 0x70

    ; SYS_CLOSE(fd)
    LOAD_IMM EAX, 6            ; SYS_CLOSE
    LOAD_IMM EBX, 1000         ; fd
    INT 0x80

    ; Should return 0
    HALT

    .assert_reg EAX, 0
}

.test "vdisk_open_rdwr_missing_creates" {
    .description "O_RDWR on a missing file creates it (SC-004 access-mode fix)"
    .category "Sandbox"

    ; Store "newfile.bin\0" at 0x80, one byte per STORE (no WIDE prefix)
    LOAD_IMM EAX, 110         ; 'n'
    STORE EAX, 0x80
    LOAD_IMM EAX, 101         ; 'e'
    STORE EAX, 0x81
    LOAD_IMM EAX, 119         ; 'w'
    STORE EAX, 0x82
    LOAD_IMM EAX, 102         ; 'f'
    STORE EAX, 0x83
    LOAD_IMM EAX, 105         ; 'i'
    STORE EAX, 0x84
    LOAD_IMM EAX, 108         ; 'l'
    STORE EAX, 0x85
    LOAD_IMM EAX, 101         ; 'e'
    STORE EAX, 0x86
    LOAD_IMM EAX, 46          ; '.'
    STORE EAX, 0x87
    LOAD_IMM EAX, 98          ; 'b'
    STORE EAX, 0x88
    LOAD_IMM EAX, 105         ; 'i'
    STORE EAX, 0x89
    LOAD_IMM EAX, 110         ; 'n'
    STORE EAX, 0x8A

    ; SYS_OPEN("newfile.bin", O_RDWR (2), 0644)
    LOAD_IMM EAX, 5
    LOAD_IMM EBX, 0x80
    LOAD_IMM ECX, 2
    LOAD_IMM EDX, 420
    INT 0x80

    ; Synthetic fd (>= 1000) proves the O_RDWR open created the file;
    ; the old flags&1 check treated O_RDWR as read-only and returned -ENOENT.
    HALT

    .assert_reg EAX, 1000
}

.test "vdisk_open_rdonly_missing_enoent" {
    .description "O_RDONLY on a missing file returns -ENOENT, not -EACCES"
    .category "Sandbox"

    ; Store "nofile.txt\0" at 0x80, one byte per STORE
    LOAD_IMM EAX, 110         ; 'n'
    STORE EAX, 0x80
    LOAD_IMM EAX, 111         ; 'o'
    STORE EAX, 0x81
    LOAD_IMM EAX, 102         ; 'f'
    STORE EAX, 0x82
    LOAD_IMM EAX, 105         ; 'i'
    STORE EAX, 0x83
    LOAD_IMM EAX, 108         ; 'l'
    STORE EAX, 0x84
    LOAD_IMM EAX, 101         ; 'e'
    STORE EAX, 0x85
    LOAD_IMM EAX, 46          ; '.'
    STORE EAX, 0x86
    LOAD_IMM EAX, 116         ; 't'
    STORE EAX, 0x87
    LOAD_IMM EAX, 120         ; 'x'
    STORE EAX, 0x88
    LOAD_IMM EAX, 116         ; 't'
    STORE EAX, 0x89

    ; SYS_OPEN("nofile.txt", O_RDONLY (0), 0)
    LOAD_IMM EAX, 5
    LOAD_IMM EBX, 0x80
    LOAD_IMM ECX, 0
    LOAD_IMM EDX, 0
    INT 0x80

    ; -ENOENT = -2 = 0xFFFFFFFE
    HALT

    .assert_reg EAX, 0xFFFFFFFE
}

.test "vdisk_open_truncates_existing" {
    .description "O_TRUNC on an existing file discards its contents"
    .category "Sandbox"

    ; Open "truncme.txt" O_CREAT|O_WRONLY and write 4 bytes
    ; Name stored one byte per STORE: "truncme.txt\0"
    LOAD_IMM EAX, 116         ; 't'
    STORE EAX, 0x80
    LOAD_IMM EAX, 114         ; 'r'
    STORE EAX, 0x81
    LOAD_IMM EAX, 117         ; 'u'
    STORE EAX, 0x82
    LOAD_IMM EAX, 110         ; 'n'
    STORE EAX, 0x83
    LOAD_IMM EAX, 99          ; 'c'
    STORE EAX, 0x84
    LOAD_IMM EAX, 109         ; 'm'
    STORE EAX, 0x85
    LOAD_IMM EAX, 101         ; 'e'
    STORE EAX, 0x86
    LOAD_IMM EAX, 46          ; '.'
    STORE EAX, 0x87
    LOAD_IMM EAX, 116         ; 't'
    STORE EAX, 0x88
    LOAD_IMM EAX, 120         ; 'x'
    STORE EAX, 0x89
    LOAD_IMM EAX, 116         ; 't'
    STORE EAX, 0x8A

    LOAD_IMM EAX, 5           ; SYS_OPEN
    LOAD_IMM EBX, 0x80
    LOAD_IMM ECX, 65          ; O_CREAT|O_WRONLY
    LOAD_IMM EDX, 420
    INT 0x80

    ; Write a 4-byte payload through the fd (bytes at 0x90..0x93)
    LOAD_IMM EAX, 239         ; 0xEF
    STORE EAX, 0x90
    LOAD_IMM EAX, 190         ; 0xBE
    STORE EAX, 0x91
    LOAD_IMM EAX, 173         ; 0xAD
    STORE EAX, 0x92
    LOAD_IMM EAX, 222         ; 0xDE
    STORE EAX, 0x93

    LOAD_IMM EAX, 4           ; SYS_WRITE
    LOAD_IMM EBX, 1000        ; fd
    LOAD_IMM ECX, 0x90        ; buf
    LOAD_IMM EDX, 4           ; len
    INT 0x80

    LOAD_IMM EAX, 6           ; SYS_CLOSE
    LOAD_IMM EBX, 1000
    INT 0x80

    ; Reopen with O_TRUNC|O_WRONLY (0x201): contents must be discarded
    LOAD_IMM EAX, 5           ; SYS_OPEN
    LOAD_IMM EBX, 0x80
    LOAD_IMM ECX, 0x201
    LOAD_IMM EDX, 420
    INT 0x80

    ; Read back from the fresh fd: first read must return 0 bytes
    ; (fd numbering reuses 1000 — the earlier fd was closed)
    LOAD_IMM EAX, 3           ; SYS_READ
    LOAD_IMM EBX, 1000        ; fd from the O_TRUNC reopen
    LOAD_IMM ECX, 0xA0        ; buf
    LOAD_IMM EDX, 4           ; len
    INT 0x80

    ; 0 bytes read proves the truncate happened
    HALT

    .assert_reg EAX, 0
}
