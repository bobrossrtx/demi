; crypto.asm — stdlib.crypto.hash: CRC-32 (bit-wise, no table), XOR
; obfuscation, and FNV-1a over VM-space buffers.

; crypto.hash.crc32(buf_vm, n) -> CRC-32 (IEEE, reflected)
.global crypto_hash_crc32
crypto_hash_crc32:
    ADD RDI, R15
    MOV RAX, 0xFFFFFFFF     ; initial CRC = ~0
    XOR RCX, RCX
crypto_crc32_byte:
    CMP RCX, RSI
    JGE crypto_crc32_done
    MOVZX RDX, byte [RDI+RCX]   ; clean load — no stale upper bits
    XOR RDX, RAX            ; byte ^= crc low byte
    AND RDX, 0xFF
    MOV R8, 8               ; 8 bit steps
crypto_crc32_bits:
    MOV R9, RDX
    AND R9, 1
    JZ crypto_crc32_shift
    SHR RDX, 1
    XOR RDX, 0xEDB88320     ; reflected polynomial
    JMP crypto_crc32_next
crypto_crc32_shift:
    SHR RDX, 1
crypto_crc32_next:
    DEC R8
    JNZ crypto_crc32_bits
    SHR RAX, 8
    XOR RAX, RDX
    INC RCX
    JMP crypto_crc32_byte
crypto_crc32_done:
    NOT RAX                 ; final xor
    RET

; crypto.hash.xor_inplace(buf_vm, n, key) — XOR each byte with key&0xFF
.global crypto_hash_xor_inplace
crypto_hash_xor_inplace:
    ADD RDI, R15
    MOV R9, RSI
    AND R9, 0xFF            ; the key byte
    XOR RCX, RCX
crypto_xor_loop:
    CMP RCX, RDX
    JGE crypto_xor_done
    MOVZX EAX, byte [RDI+RCX]
    XOR EAX, R9D
    MOV byte [RDI+RCX], AL
    INC RCX
    JMP crypto_xor_loop
crypto_xor_done:
    RET

; crypto.hash.fnv1a(buf_vm, n) -> 32-bit FNV-1a
.global crypto_hash_fnv1a
crypto_hash_fnv1a:
    ADD RDI, R15
    MOV RAX, 2166136261     ; FNV offset basis
    XOR RCX, RCX
crypto_fnv_loop:
    CMP RCX, RSI
    JGE crypto_fnv_done
    MOVZX RDX, byte [RDI+RCX]
    XOR RAX, RDX
    MOV R8, 16777619        ; FNV prime
    IMUL RAX, R8
    INC RCX
    JMP crypto_fnv_loop
crypto_fnv_done:
    RET

; crypto.hash.xor_to(dst_vm, src_vm, n, key) — XOR src into dst
.global crypto_hash_xor_to
crypto_hash_xor_to:
    ADD RDI, R15
    ADD RSI, R15
    MOV R9, RCX
    AND R9, 0xFF
    XOR RCX, RCX
crypto_xor_to_loop:
    CMP RCX, RDX
    JGE crypto_xor_to_done
    MOVZX EAX, byte [RSI+RCX]
    XOR EAX, R9D
    MOV byte [RDI+RCX], AL
    INC RCX
    JMP crypto_xor_to_loop
crypto_xor_to_done:
    RET
