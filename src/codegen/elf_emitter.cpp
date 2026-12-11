#include "elf_emitter.hpp"
#include "../assembler/dwarf_emitter.hpp"
#include <algorithm>
#include <cstring>
#include <iterator>
#include <fstream>
#include <iostream>
#include <sys/stat.h>

namespace CodeGen {

// ELF64 constants
static constexpr uint8_t  ELF_MAGIC[4]     = {0x7F, 'E', 'L', 'F'};
static constexpr uint8_t  ELF_CLASS_64     = 2;
static constexpr uint8_t  ELF_DATA_2LSB    = 1;
static constexpr uint8_t  ELF_OSABI_SYSV   = 0;
static constexpr uint8_t  ELF_ABIVERSION   = 0;
static constexpr uint16_t ET_EXEC          = 2;
static constexpr uint16_t EM_X86_64        = 62;
static constexpr uint32_t EV_CURRENT       = 1;
static constexpr uint16_t ELF_EH_SIZE      = 64;
static constexpr uint16_t ELF_PH_SIZE      = 56;
static constexpr uint64_t BASE_ADDR        = 0x400000;

static constexpr uint32_t PT_LOAD   = 1;
static constexpr uint32_t PF_R      = 4;
static constexpr uint32_t PF_W      = 2;
static constexpr uint32_t PF_X      = 1;

// Toolchain provenance marker written into .comment so RE tooling (readelf,
// strings, hashes) can identify Demi-produced binaries.
static constexpr const char* DEMI_COMMENT = "Demi native codegen v0.1.0-alpha";

// Write a little-endian uint16
static void le16(uint8_t* buf, uint16_t val) {
    buf[0] = static_cast<uint8_t>(val & 0xFF);
    buf[1] = static_cast<uint8_t>((val >> 8) & 0xFF);
}

// Write a little-endian uint32
static void le32(uint8_t* buf, uint32_t val) {
    for (int i = 0; i < 4; i++) {
        buf[i] = static_cast<uint8_t>((val >> (i * 8)) & 0xFF);
    }
}

// Write a little-endian uint64
static void le64(uint8_t* buf, uint64_t val) {
    for (int i = 0; i < 8; i++) {
        buf[i] = static_cast<uint8_t>((val >> (i * 8)) & 0xFF);
    }
}

void ELFEmitter::write_ehdr(std::vector<uint8_t>& buf, uint64_t entry, uint64_t phoff) {
    buf.resize(buf.size() + ELF_EH_SIZE);
    uint8_t* e = &buf[buf.size() - ELF_EH_SIZE];

    // e_ident[16]
    // Safe: ELF_MAGIC is a compile-time constant 4-byte array; e is buffer-sized
    // to ELF_EH_SIZE (64 bytes), guaranteed larger than 4
    std::memcpy(e, ELF_MAGIC, 4);
    e[4] = ELF_CLASS_64;
    e[5] = ELF_DATA_2LSB;
    e[6] = EV_CURRENT;
    e[7] = ELF_OSABI_SYSV;
    e[8] = ELF_ABIVERSION;
    std::memset(e + 9, 0, 7); // padding

    le16(e + 16, ET_EXEC);
    le16(e + 18, EM_X86_64);
    le32(e + 20, EV_CURRENT);
    le64(e + 24, entry);
    le64(e + 32, phoff);
    le64(e + 40, 0);          // shoff = 0 (no section headers)
    le32(e + 48, 0);          // flags
    le16(e + 52, ELF_EH_SIZE);
    le16(e + 54, ELF_PH_SIZE);
    le16(e + 56, 1);          // phnum = 1
    le16(e + 58, 0);          // shentsize
    le16(e + 60, 0);          // shnum
    le16(e + 62, 0);          // shstrndx
}

void ELFEmitter::write_phdr(std::vector<uint8_t>& buf, uint32_t flags,
                            uint64_t offset, uint64_t vaddr,
                            uint64_t filesz, uint64_t memsz) {
    buf.resize(buf.size() + ELF_PH_SIZE);
    uint8_t* p = &buf[buf.size() - ELF_PH_SIZE];

    le32(p + 0,  PT_LOAD);
    le32(p + 4,  flags);
    le64(p + 8,  offset);
    le64(p + 16, vaddr);
    le64(p + 24, vaddr);      // p_paddr = p_vaddr
    le64(p + 32, filesz);
    le64(p + 40, memsz);
    le64(p + 48, 0x1000);     // alignment
}

// Build the _start runtime stub
// Stack layout after stub:
//   RSP -> [memory: 64KB]   <- RSI   (VM low memory: code/data/strings/scratch)
//          [regfile: 1104B] <- RDI
// The stub additionally mmaps a 1 MiB scratch arena and records its base at
// [RSI+0x1FF8] (0 = not mapped). Demi-language programs no longer use it —
// the .dem heap lives inside the VM memory region at 0x10000, matching
// VM-mode addressing — but the mapping stays for low-level tooling.
//
// _start:
//   sub rsp, 1104            ; allocate register file  (48 81 EC 50 04 00 00)
//   sub rsp, 65536           ; allocate memory         (48 81 EC 00 00 01 00)
//   mov rsi, rsp             ; RSI = memory            (48 89 E6)
//   mov rdi, rsp             ; RDI = memory_base       (48 89 E7)
//   add rdi, 65536           ; RDI = regfile           (48 81 C7 00 00 01 00)
//   ; mmap(0, 1 MiB, PROT_READ|WRITE, MAP_PRIVATE|ANON) → native arena
//   xor edi, edi             ; addr = NULL
//   mov esi, 0x100000        ; len  = 1 MiB
//   mov edx, 3               ; prot = PROT_READ|PROT_WRITE
//   mov r10d, 0x22           ; flags = MAP_PRIVATE|MAP_ANONYMOUS
//   mov r8, -1               ; fd = -1
//   xor r9d, r9d             ; off = 0
//   mov eax, 9               ; SYS_mmap
//   syscall
//   mov [rsi+0x1FF8], rax    ; store arena base for the runtime
//   call compiled_func       ;                          (E8 XX XX XX XX)
//   xor edi, edi             ; exit(0)                 (31 FF)
//   mov eax, 60              ;                          (B8 3C 00 00 00)
//   syscall                  ;                          (0F 05)
//
// Emit a hand-assembled fault handler + rt_sigaction registration for the
// 64-bit stub. The handler is placed at the end of the code image; a static
// function records where it landed so the caller can bind it.
//
// D5: the handler prints the faulting PC and a full integer-register dump.
// The kernel hands the handler (rdi=signum, rsi=siginfo_t*, rdx=ucontext_t*):
// uc_mcontext.gregs lives at ucontext+40 (sys/ucontext.h) with rip at
// gregs[REG_RIP=16] (+168) and the integer registers in gregs[0..15]
// (r8,r9,r10,r11,r12,r13,r14,r15,rdi,rsi,rbp,rbx,rdx,rax,rcx,rsp).
//
// The handler is straight-line code with NO stack usage (a stack-overflow
// SIGSEGV must not double-fault), staging hex output in a per-blob scratch
// buffer and issuing one write(2) per dumped value. Syscalls clobber only
// rax/rcx/r11, so the working set (r15 ucontext, r14 scratch, r13 hex
// table, rbx offsets cursor, r10 counter, r9 greg offset) survives.
//
// Output shape:
//   demi: native fault, signal N
//     gregs (rip r8 ... rsp):
//   <one "0x%016x\n" line per gregs entry, in the dump order above>
//
// Shared tables (hex digits, greg offsets) live after the per-signal
// blobs; their vaddrs are patched as immediates per copy.

// The greg offsets the dump prints, in order (rip first, then the 16 GPRs).
static constexpr size_t kDumpRegs = 17;
static constexpr size_t kGregOffset(size_t i) {
    return 40 + (i == 0 ? 16 * 8 : (i - 1) * 8);
}

// Prefix message (29 chars incl newline, the signal digit at index 27)
// followed by the dump label (77 chars incl newline) in the same write.
static constexpr char kFaultPrefix[] = "demi: native fault, signal N\n";
static constexpr size_t kFaultPrefixLen = 29;
static constexpr size_t kFaultDigitOff = 27;
static constexpr char kGregsLabel[] =
    "  gregs (rip r8 r9 r10 r11 r12 r13 r14 r15 rdi rsi rbp rbx rdx rax rcx rsp):\n";
static constexpr size_t kGregsLabelLen = 77;
static constexpr size_t kFaultMsgLen = kFaultPrefixLen + kGregsLabelLen;  // 106, no NULs

// D5 blob-area layout arithmetic: total bytes of [5 blobs][hex digits][greg
// offsets][dump label] (the rt_sigreturn trampoline follows, not part of
// this sum). Used to place the shared tables before any bytes exist.
static uint64_t area_base_size(size_t blobs, size_t blob_size, size_t hexdigits,
                               size_t offsets_table, size_t labels) {
    return blobs * blob_size + hexdigits + offsets_table + labels;
}

// Build one handler blob's CODE (no prefix/scratch/tables). The vaddr
// immediates are patched by the caller with the final blob-area layout.
// Instruction lengths are fixed, so the code size is vaddr-independent.
static std::vector<uint8_t> build_fault_handler_code(
    uint64_t scratch_vaddr, uint64_t hexdigits_vaddr,
    uint64_t offsets_vaddr, uint32_t signum) {
    std::vector<uint8_t> c;
    auto push = [&](std::initializer_list<uint8_t> b) {
        c.insert(c.end(), b.begin(), b.end());
    };
    auto push32 = [&](uint32_t v) {
        for (int i = 0; i < 4; ++i) c.push_back((v >> (i * 8)) & 0xFF);
    };
    auto push64 = [&](uint64_t v) {
        for (int i = 0; i < 8; ++i) c.push_back((v >> (i * 8)) & 0xFF);
    };
    auto jnz8 = [&](size_t target) {
        // rel8 back-jump to `target`; caller emits at the loop end
        c.push_back(0x75);
        c.push_back(static_cast<uint8_t>(static_cast<long>(target) -
                                         static_cast<long>(c.size() + 1)));
    };

    // mov r15, rdx (ucontext): opcode 8B copies rm->reg, so r15 = the reg
    // field (111 + REX.R) and rdx = the rm field: 4C, ModRM 11 111 010.
    push({0x4C, 0x8B, 0xFA});
    // write(2, prefix, 28): the prefix lives right after this code; the
    // lea rel32 is patched once the code length is known.
    const size_t prefix_lea = c.size();
    push({0x48, 0x8D, 0x35, 0, 0, 0, 0});       // lea rsi, [rip+rel32]
    push({0xBA}); push32(static_cast<uint32_t>(kFaultMsgLen));  // mov edx, len
    push({0xBF, 0x02, 0, 0, 0});                // mov edi, 2
    push({0xB8, 0x01, 0, 0, 0});                // mov eax, 1 (SYS_write)
    push({0x0F, 0x05});                         // syscall
    // working set
    push({0x49, 0xBE}); push64(scratch_vaddr);  // mov r14, scratch
    push({0x49, 0xBD}); push64(hexdigits_vaddr);  // mov r13, hex digits
    push({0x48, 0xBB}); push64(offsets_vaddr);  // mov rbx, greg offsets
    push({0x41, 0xBA, kDumpRegs, 0, 0, 0});     // mov r10d, 17
    // gregloop: r9 = next greg offset, print "0x%016x\n" from [r15+r9]
    const size_t gregloop = c.size();
    push({0x4C, 0x8B, 0x0B});                   // mov r9, [rbx]
    push({0x48, 0x83, 0xC3, 0x08});             // add rbx, 8
    push({0x4C, 0x89, 0xF7});                   // mov rdi, r14
    push({0x66, 0xC7, 0x07, 0x30, 0x78});       // mov word [rdi], "0x"
    push({0x48, 0x83, 0xC7, 0x02});             // add rdi, 2
    // [r15+r9*1] needs mod=01 + disp8=0: SIB base=101 with mod=00 would
    // mean "no base, disp32", and SIB base bits 101 name r13 (with
    // REX.B) -- r15 is base bits 111: SIB = 00 001 111 = 0x0F.
    push({0x4B, 0x8B, 0x44, 0x0F, 0x00});       // mov rax, [r15+r9*1]
    push({0xB9, 16, 0, 0, 0});                  // mov ecx, 16
    const size_t hexloop = c.size();
    push({0x48, 0xC1, 0xC0, 0x04});             // rol rax, 4
    push({0x89, 0xC2});                         // mov edx, eax
    push({0x83, 0xE2, 0x0F});                   // and edx, 15
    // [r13+rdx*1] needs mod=01 + disp8=0: SIB base=101 with mod=00 means
    // "no base, disp32" and drops the r13 base register.
    push({0x41, 0x8A, 0x54, 0x15, 0x00});       // mov dl, [r13+rdx*1]
    push({0x88, 0x17});                         // mov [rdi], dl
    push({0x48, 0xFF, 0xC7});                   // inc rdi
    push({0xFF, 0xC9});                         // dec ecx
    jnz8(hexloop);                              // jnz hexloop
    push({0xC6, 0x07, 0x0A});                   // mov byte [rdi], '\n'
    push({0x48, 0xFF, 0xC7});                   // inc rdi
    push({0x4C, 0x89, 0xF6});                   // mov rsi, r14
    push({0x48, 0x89, 0xFA});                   // mov rdx, rdi
    push({0x48, 0x29, 0xF2});                   // sub rdx, rsi
    push({0xBF, 0x02, 0, 0, 0});                // mov edi, 2
    push({0xB8, 0x01, 0, 0, 0});                // mov eax, 1
    push({0x0F, 0x05});                         // syscall
    push({0x41, 0xFF, 0xCA});                   // dec r10d
    jnz8(gregloop);                             // jnz gregloop
    // exit(128 + signum)
    push({0xBF}); push32(128 + signum);         // mov edi, exit code
    push({0xB8, 0x3C, 0, 0, 0});                // mov eax, 60 (SYS_exit)
    push({0x0F, 0x05});                         // syscall
    return c;
}

// Register a handler for `signum` using rt_sigaction with SA_SIGINFO |
// SA_RESTORER; `handler_vaddr` is the absolute address of the handler blob
// and `restorer_vaddr` the __restore_rt trampoline. Emits the raw syscall
// with the sigaction struct + restorer pointer staged on the stack.
// rt_sigaction(int signum, const struct sigaction *act, NULL, 8)
// struct kernel_sigaction (x86-64): handler(8), flags(8), restorer(8),
// mask(8) = 32 bytes; SA_SIGINFO=4, SA_RESTORER=0x04000000.
static void emit_rt_sigaction(std::vector<uint8_t>& stub,
                              uint32_t signum,
                              uint64_t handler_vaddr,
                              uint64_t restorer_vaddr) {
    constexpr uint64_t SA_SIGINFO  = 0x00000004ull;
    constexpr uint64_t SA_RESTORER = 0x04000000ull;
    const uint64_t flags = SA_SIGINFO | SA_RESTORER;

    // sub rsp, 64                 48 83 EC 40  — struct + alignment scratch
    stub.insert(stub.end(), {0x48, 0x83, 0xEC, 0x40});
    // mov [rsp+0],  handler       48 B8+imm64 / 48 89 04 24
    stub.insert(stub.end(), {0x48, 0xB8});
    for (int i = 0; i < 8; i++) stub.push_back((handler_vaddr >> (i * 8)) & 0xFF);
    stub.insert(stub.end(), {0x48, 0x89, 0x04, 0x24});
    // mov [rsp+8],  flags         48 C7 44 24 08 imm32
    stub.insert(stub.end(), {0x48, 0xC7, 0x44, 0x24, 0x08});
    stub.push_back(flags & 0xFF);
    stub.push_back((flags >> 8) & 0xFF);
    stub.push_back((flags >> 16) & 0xFF);
    stub.push_back((flags >> 24) & 0xFF);
    // mov [rsp+16], restorer      48 B8+imm64 / 48 89 44 24 10
    stub.insert(stub.end(), {0x48, 0xB8});
    for (int i = 0; i < 8; i++) stub.push_back((restorer_vaddr >> (i * 8)) & 0xFF);
    stub.insert(stub.end(), {0x48, 0x89, 0x44, 0x24, 0x10});
    // mov [rsp+24], 0             48 C7 44 24 18 00 00 00 00  (mask low)
    stub.insert(stub.end(), {0x48, 0xC7, 0x44, 0x24, 0x18, 0x00, 0x00, 0x00, 0x00});
    // mov [rsp+32], 0             48 C7 44 24 20 00 00 00 00  (mask high)
    stub.insert(stub.end(), {0x48, 0xC7, 0x44, 0x24, 0x20, 0x00, 0x00, 0x00, 0x00});

    // mov edi, signum             BF imm32
    stub.insert(stub.end(), {0xBF});
    stub.push_back(signum & 0xFF);
    stub.push_back((signum >> 8) & 0xFF);
    stub.push_back((signum >> 16) & 0xFF);
    stub.push_back((signum >> 24) & 0xFF);
    // mov rsi, rsp                48 89 E6
    stub.insert(stub.end(), {0x48, 0x89, 0xE6});
    // xor edx, edx                31 D2  (old action = NULL)
    stub.insert(stub.end(), {0x31, 0xD2});
    // mov r10d, 8                 41 BA 08 00 00 00  (sigsetsize)
    stub.insert(stub.end(), {0x41, 0xBA, 0x08, 0x00, 0x00, 0x00});
    // mov eax, 13                 B8 0D 00 00 00  (SYS_rt_sigaction)
    stub.insert(stub.end(), {0xB8, 0x0D, 0x00, 0x00, 0x00});
    // syscall                     0F 05
    stub.insert(stub.end(), {0x0F, 0x05});
    // add rsp, 64                 48 83 C4 40
    stub.insert(stub.end(), {0x48, 0x83, 0xC4, 0x40});
}

std::vector<uint8_t> ELFEmitter::build_start_stub(size_t& stub_size_out,
                                                   size_t& call_patch_offset_out) {
    std::vector<uint8_t> stub;

    const uint32_t vm_mem = static_cast<uint32_t>(vm_memory_size_);
    const uint32_t arena = static_cast<uint32_t>(native_arena_size_);

    // --- stash the process stack pointer (argc/argv block) into the
    // mmap'd VM region's fixed hand-off slot before anything clobbers
    // it. At process entry [rsp] = argc, [rsp+8] = argv[0] ... — the
    // stub reuses that stack area, so save RSP now and let the runtime
    // copy the vector out later (SYS_ARGC / SYS_ARGV, see cpu.cpp).
    //   mov [rel dg_argc_slot]... — no fixed data address exists yet;
    // instead: mov rax, rsp / the VM base is not known until the mmap
    // below... so push rsp and store after the mmap:
    //   push rsp                  54
    {
        stub.push_back(0x54);                   // push rsp (the argv block)
    }

    // --- VM memory: mmap MAP_FIXED at 0x500000000000 ---
    // The VM memory must not live on the main stack or in the brk: the
    // dynamic linker's own allocations (link_map structures, hash
    // tables for dlopen'd libraries like libX11) sit right after the
    // image's segment, and a stack- or brk-based VM region would
    // corrupt them (the .dem's VM writes go through RSI-relative
    // addresses). MAP_FIXED at a high, otherwise-unused address is
    // collision-free.
    //   mov rdi, 0x500000000000   48 BF <imm64>
    //   mov esi, vm_mem + guard   BE <imm32>
    //   mov edx, 3                BA 03 00 00 00   (PROT_READ|WRITE)
    //   mov r10d, 0x32            41 BA 32 ...     (PRIVATE|ANON|FIXED)
    //   mov r8, -1                49 C7 C0 FF FF FF FF
    //   xor r9d, r9d              45 31 C9
    //   mov eax, 9                B8 09 00 00 00
    //   syscall                   0F 05
    //   mov rsi, rax              48 89 C6         (VM memory base)
    const uint64_t vmem_fixed = 0x500000000000ULL;
    uint8_t mov_rdi_vmem[] = {0x48, 0xBF,
        static_cast<uint8_t>((vmem_fixed >> (8 * 0)) & 0xFF),
        static_cast<uint8_t>((vmem_fixed >> (8 * 1)) & 0xFF),
        static_cast<uint8_t>((vmem_fixed >> (8 * 2)) & 0xFF),
        static_cast<uint8_t>((vmem_fixed >> (8 * 3)) & 0xFF),
        static_cast<uint8_t>((vmem_fixed >> (8 * 4)) & 0xFF),
        static_cast<uint8_t>((vmem_fixed >> (8 * 5)) & 0xFF),
        static_cast<uint8_t>((vmem_fixed >> (8 * 6)) & 0xFF),
        static_cast<uint8_t>((vmem_fixed >> (8 * 7)) & 0xFF)};
    stub.insert(stub.end(), mov_rdi_vmem, mov_rdi_vmem + sizeof(mov_rdi_vmem));
    uint32_t vmem_len = static_cast<uint32_t>(vm_mem) +
        static_cast<uint32_t>(arena) + 4096;
    uint8_t mov_esi[] = {0xBE,
        static_cast<uint8_t>(vmem_len & 0xFF),
        static_cast<uint8_t>((vmem_len >> 8) & 0xFF),
        static_cast<uint8_t>((vmem_len >> 16) & 0xFF),
        static_cast<uint8_t>((vmem_len >> 24) & 0xFF)};
    stub.insert(stub.end(), mov_esi, mov_esi + sizeof(mov_esi));
    uint8_t mov_edx[] = {0xBA, 0x03, 0x00, 0x00, 0x00};
    stub.insert(stub.end(), mov_edx, mov_edx + sizeof(mov_edx));
    uint8_t mov_r10d[] = {0x41, 0xBA, 0x32, 0x00, 0x00, 0x00};
    stub.insert(stub.end(), mov_r10d, mov_r10d + sizeof(mov_r10d));
    uint8_t mov_r8_m1[] = {0x49, 0xC7, 0xC0, 0xFF, 0xFF, 0xFF, 0xFF};
    stub.insert(stub.end(), mov_r8_m1, mov_r8_m1 + sizeof(mov_r8_m1));
    uint8_t xor_r9d[] = {0x45, 0x31, 0xC9};
    stub.insert(stub.end(), xor_r9d, xor_r9d + sizeof(xor_r9d));
    uint8_t mov_eax_9[] = {0xB8, 0x09, 0x00, 0x00, 0x00};
    stub.insert(stub.end(), mov_eax_9, mov_eax_9 + sizeof(mov_eax_9));
    uint8_t syscall_mmap[] = {0x0F, 0x05};
    stub.insert(stub.end(), syscall_mmap, syscall_mmap + sizeof(syscall_mmap));
    // mov rsi, rax  (REX.W + 89 /r) = 3 bytes
    uint8_t mov_rsi_rax[] = {0x48, 0x89, 0xC6};
    stub.insert(stub.end(), mov_rsi_rax, mov_rsi_rax + sizeof(mov_rsi_rax));

    // --- native heap arena: mmap MAP_FIXED at 0x600000000000 (1 MiB) —
    // away from the VM memory region and the ld's brk allocations; its
    // base is recorded in the VM region at +0x1FF8 for SYS_ARRAY_NEW.
    // RSI (the VM memory base) is saved in RBX across the mmap — the
    // mmap's arg setup clobbers RSI and the syscall clobbers RCX/R11.
    //   push rsi                  56
    //   mov rdi, 0x600000000000   48 BF <imm64>
    //   mov esi, arena            BE <imm32>
    //   mov edx, 3 / mov r10d, 0x32 / mov r8, -1 / xor r9d, r9d
    //   mov eax, 9 / syscall
    //   mov [rsi+0x1FF8], rax
    //   pop rsi                   5E
    const uint64_t arena_fixed = 0x600000000000ULL;
    stub.push_back(0x56);                       // push rsi (the VM base)
    uint8_t mov_rdi_arena[] = {0x48, 0xBF,
        static_cast<uint8_t>((arena_fixed >> (8 * 0)) & 0xFF),
        static_cast<uint8_t>((arena_fixed >> (8 * 1)) & 0xFF),
        static_cast<uint8_t>((arena_fixed >> (8 * 2)) & 0xFF),
        static_cast<uint8_t>((arena_fixed >> (8 * 3)) & 0xFF),
        static_cast<uint8_t>((arena_fixed >> (8 * 4)) & 0xFF),
        static_cast<uint8_t>((arena_fixed >> (8 * 5)) & 0xFF),
        static_cast<uint8_t>((arena_fixed >> (8 * 6)) & 0xFF),
        static_cast<uint8_t>((arena_fixed >> (8 * 7)) & 0xFF)};
    stub.insert(stub.end(), mov_rdi_arena, mov_rdi_arena + sizeof(mov_rdi_arena));
    uint8_t mov_esi_a[] = {0xBE,
        static_cast<uint8_t>(arena & 0xFF),
        static_cast<uint8_t>((arena >> 8) & 0xFF),
        static_cast<uint8_t>((arena >> 16) & 0xFF),
        static_cast<uint8_t>((arena >> 24) & 0xFF)};
    stub.insert(stub.end(), mov_esi_a, mov_esi_a + sizeof(mov_esi_a));
    uint8_t mov_edx_a[] = {0xBA, 0x03, 0x00, 0x00, 0x00};
    stub.insert(stub.end(), mov_edx_a, mov_edx_a + sizeof(mov_edx_a));
    uint8_t mov_r10d_a[] = {0x41, 0xBA, 0x32, 0x00, 0x00, 0x00};
    stub.insert(stub.end(), mov_r10d_a, mov_r10d_a + sizeof(mov_r10d_a));
    uint8_t mov_r8_m1_a[] = {0x49, 0xC7, 0xC0, 0xFF, 0xFF, 0xFF, 0xFF};
    stub.insert(stub.end(), mov_r8_m1_a, mov_r8_m1_a + sizeof(mov_r8_m1_a));
    uint8_t xor_r9d_a[] = {0x45, 0x31, 0xC9};
    stub.insert(stub.end(), xor_r9d_a, xor_r9d_a + sizeof(xor_r9d_a));
    uint8_t mov_eax_9_a[] = {0xB8, 0x09, 0x00, 0x00, 0x00};
    stub.insert(stub.end(), mov_eax_9_a, mov_eax_9_a + sizeof(mov_eax_9_a));
    uint8_t syscall_arena[] = {0x0F, 0x05};
    stub.insert(stub.end(), syscall_arena, syscall_arena + sizeof(syscall_arena));
    stub.push_back(0x5E);                       // pop rsi (restore the VM base)
    // mov [rsi+0x1FF8], rax — record the arena base AFTER restoring
    // RSI (the mmap's arg setup clobbered it)
    uint8_t store_arena[] = {0x48, 0x89, 0x86, 0xF8, 0x1F, 0x00, 0x00};
    stub.insert(stub.end(), store_arena, store_arena + sizeof(store_arena));
    // pop rax + store the entry rsp (argc/argv block) at +0x1FD0:
    //   pop rax                   58
    //   mov [rsi+0x1FD0], rax     48 89 86 D0 1F 00 00
    // (+0x1FF0/+0x1FF8 are the heap-top and arena slots; see
    // disa_compiler.hpp's slot map — 0x1FD0 is free.)
    stub.push_back(0x58);                       // pop rax
    uint8_t store_argv[] = {0x48, 0x89, 0x86, 0xD0, 0x1F, 0x00, 0x00};
    stub.insert(stub.end(), store_argv, store_argv + sizeof(store_argv));

    // Seed the VM SP/FP hand-off cells with the top of VM memory — the
    // .dem stack-frame model builds frames below R4 (VM SP), which the VM
    // initializes to memory.size(). The compiled entry imports them from
    // these cells.
    //   mov rax, vm_mem            48 C7 C0 <imm32>
    //   mov [rsi+0x1FE8], rax      48 89 86 E8 1F 00 00
    //   mov [rsi+0x1FE0], rax      48 89 86 E0 1F 00 00
    {
        stub.push_back(0x48); stub.push_back(0xC7); stub.push_back(0xC0);
        for (int b = 0; b < 4; ++b) stub.push_back(static_cast<uint8_t>((vm_mem >> (8 * b)) & 0xFF));
        uint8_t store_sp[] = {0x48, 0x89, 0x86, 0xE8, 0x1F, 0x00, 0x00};
        stub.insert(stub.end(), store_sp, store_sp + sizeof(store_sp));
        uint8_t store_fp[] = {0x48, 0x89, 0x86, 0xE0, 0x1F, 0x00, 0x00};
        stub.insert(stub.end(), store_fp, store_fp + sizeof(store_fp));
    }

    // --- graceful crash reporting (registration runs before user code) ---
    // The rt_sigaction registration syscalls are emitted here, before the
    // CALL into compiled code, so user programs are covered from instruction
    // zero. The handler blobs + rt_sigreturn trampoline go into a separate
    // tail area (crash_blob_area_) that generate_executable() appends after
    // the compiled code; normal execution never reaches them — signal
    // delivery jumps directly to a blob's address.
    struct FaultInfo { uint32_t signum; uint8_t digit; uint32_t exit_code; };
    static constexpr FaultInfo kFaults[] = {
        {11, '1', 139},   // SIGSEGV
        {7,  '7', 138},   // SIGBUS (mmap/truncated-buffer faults surface here)
        {4,  '4', 132},   // SIGILL
        {8,  '8', 136},   // SIGFPE
        {5,  '5', 133},   // SIGTRAP
    };

    // Load vaddr of stub byte 0: the single PT_LOAD maps the whole file at
    // BASE_ADDR, and the stub begins at code_start (= EH + PH sizes).
    // Blob area vaddr = stub_vaddr + [stub prefix + registration] + compiled
    // code size (compiled_code_size_, set by the caller before this call).
    const uint64_t stub_vaddr = BASE_ADDR + ELF_EH_SIZE + ELF_PH_SIZE;

    // rt_sigaction's encoding size is constant (fixed-size immediates), so
    // the registration length is known before its vaddr-dependent contents:
    // emit once to measure, then rebuild with real addresses.
    std::vector<uint8_t> reg_code;
    std::vector<uint64_t> handler_vaddrs;
    auto build_blob_area = [&](uint64_t base_vaddr, std::vector<uint64_t>& out_vaddrs) {
        // D5 layout: 5 blobs of [handler code][prefix+label][scratch], then
        // the shared dump tables (hex digits, greg offsets). Every element
        // has a vaddr-independent size, so the whole layout is computable
        // before any bytes are built.
        std::vector<uint8_t> probe = build_fault_handler_code(0, 0, 0, 11);
        const size_t hcode = probe.size();
        constexpr size_t kScratchSize = 512;
        const size_t blob_size = hcode + kFaultMsgLen + kScratchSize;
        const size_t nregs = kDumpRegs;
        const uint64_t hexdigits_vaddr = base_vaddr + blob_size * 5;
        const uint64_t offsets_vaddr = hexdigits_vaddr + 16;
        const size_t labels_len = std::strlen(kGregsLabel);
        

        std::vector<uint8_t> area;
        for (const auto& fault : kFaults) {
            out_vaddrs.push_back(base_vaddr + area.size());
            const uint64_t blob_vaddr = base_vaddr + area.size();
            const uint64_t scratch_vaddr = blob_vaddr + hcode + kFaultMsgLen;
            std::vector<uint8_t> code = build_fault_handler_code(
                scratch_vaddr, hexdigits_vaddr, offsets_vaddr, fault.signum);
            
            // patch the prefix write's lea rsi,[rip+rel32]: the message
            // starts at code_len, the lea ends at offset 3+3+4=10, so
            // rel32 = code_len - (lea_pos + 7) = code_len - 10.
            {
                const size_t lea_pos = 3;  // after "mov r15, rdx"
                for (int i = 0; i < 4; ++i) {
                    code[lea_pos + 3 + i] =
                        static_cast<uint8_t>(((hcode - (lea_pos + 7)) >> (8 * i)) & 0xFF);
                }
            }
            area.insert(area.end(), code.begin(), code.end());
            // prefix: "demi: native fault, signal N\n" + dump label, digit patched
            const size_t prefix_start = area.size();
            area.insert(area.end(), kFaultPrefix, kFaultPrefix + kFaultPrefixLen);
            area.insert(area.end(), kGregsLabel, kGregsLabel + kGregsLabelLen);
            area[prefix_start + kFaultDigitOff] = fault.digit;
            // scratch (zeroed; the handler overwrites it per dump)
            area.resize(area.size() + kScratchSize, 0);
        }
        // hex digits "0123456789abcdef"
        for (uint8_t d = 0; d < 16; ++d) {
            area.push_back(d < 10 ? ('0' + d) : ('a' + d - 10));
        }
        // greg offsets: rip first, then the 16 GPRs (uc_mcontext at +40)
        for (size_t i = 0; i < nregs; ++i) {
            const uint64_t off = 40 + (i == 0 ? 16 * 8 : (i - 1) * 8);
            for (int b = 0; b < 8; ++b) area.push_back((off >> (8 * b)) & 0xFF);
        }
        // rt_sigreturn trampoline after the tables (SA_RESTORER target; the
        // handlers exit directly and never return through it, but the kernel
        // validates sa_restorer on registration).
        const uint64_t restorer_vaddr = base_vaddr + area.size();
        area.insert(area.end(), {0xB8, 0x0F, 0x00, 0x00, 0x00, 0x0F, 0x05});
        reg_code.clear();
        for (size_t i = 0; i < std::size(kFaults); i++) {
            emit_rt_sigaction(reg_code, kFaults[i].signum, out_vaddrs[i], restorer_vaddr);
        }
        return area;
    };

    // Sizing pass with a dummy base (sizes don't depend on vaddr values).
    std::vector<uint64_t> measured_vaddrs;
    (void)build_blob_area(0, measured_vaddrs);
    const size_t reg_size = reg_code.size();

    // Final pass: blob area base = after [stub prefix][registration]
    // [call(5)][exit path(9)][compiled code]. The call + exit bytes (14)
    // are emitted below, after the registration.
    handler_vaddrs.clear();
    // Between the stub prefix and the blob area: push rsi(1) + reg_code +
    // pop rsi(1) + call rel32(5) + xor edi(2) + mov eax(5) + syscall(2).
    // (The push/pop pair preserves the VM base across the registrations.)
    constexpr size_t kCallAndExitSize = 1 + 1 + 5 + 2 + 5 + 2;
    const uint64_t blob_base = stub_vaddr + stub.size() + reg_size +
                               kCallAndExitSize + compiled_code_size_;
    
    crash_blob_area_ = build_blob_area(blob_base, handler_vaddrs);

    // Restore RSI = VM memory base: emit_rt_sigaction reuses RSI as the
    // &struct argument for every registration. The VM base was loaded into
    // RSI from the mmap's return value before the registrations, so save it
    // on the stack and pop it back after — the old `mov rsi, rsp` restore
    // assumed a stack-based VM region and handed the compiled entry a stack
    // pointer instead, faulting every VM-relative access.
    stub.push_back(0x56);                       // push rsi
    stub.insert(stub.end(), reg_code.begin(), reg_code.end());
    stub.push_back(0x5E);                       // pop rsi

    // call rel32  (E8 + 4 byte relative offset)
    // Save the position of the call offset for patching
    call_patch_offset_out = stub.size() + 1;  // +1 to skip the E8 opcode byte
    stub.push_back(0xE8);
    stub.push_back(0x00); stub.push_back(0x00);
    stub.push_back(0x00); stub.push_back(0x00);

    // xor edi, edi  (31 FF)
    uint8_t xor_edi[] = {0x31, 0xFF};
    stub.insert(stub.end(), xor_edi, xor_edi + sizeof(xor_edi));

    // mov eax, 60  (B8 + id) = 5 bytes (32-bit mov)
    uint8_t mov_eax[] = {0xB8, 0x3C, 0x00, 0x00, 0x00};
    stub.insert(stub.end(), mov_eax, mov_eax + sizeof(mov_eax));

    // syscall  (0F 05)
    uint8_t syscall[] = {0x0F, 0x05};
    stub.insert(stub.end(), syscall, syscall + sizeof(syscall));

    stub_size_out = stub.size();
    return stub;
}

std::vector<uint8_t> ELFEmitter::generate_executable(
    const std::vector<uint8_t>& compiled_code,
    const std::string& entry_name,
    bool include_debug_info,
    const std::string& source_file,
    const std::vector<std::pair<uint64_t, uint32_t>>* line_entries,
    size_t rodata_size,
    const std::vector<std::pair<uint64_t, std::string>>& undefined_sites,
    const std::vector<std::pair<uint64_t, std::string>>* function_symbols)
{
    // Build the _start stub (crash-handler vaddrs need the compiled size)
    compiled_code_size_ = compiled_code.size();
    crash_blob_area_.clear();
    size_t stub_size = 0;
    size_t call_patch_offset = 0;
    std::vector<uint8_t> stub = build_start_stub(stub_size, call_patch_offset);

    // Calculate layout:
    // [ELF Header]  (64 bytes)
    // [Program Header] (56 bytes)
    // [Code segment: _start stub + compiled code]
    //
    // The PT_LOAD segment covers the entire file from offset 0
    // Entry point = BASE_ADDR + stub_offset (start of _start)
    // code_start = ELF_EH_SIZE + ELF_PH_SIZE
    // compiled_code_start = code_start + stub_size

    const uint64_t code_start = ELF_EH_SIZE + ELF_PH_SIZE;
    const uint64_t total_file_size = code_start + stub_size + compiled_code.size();

    // Entry point = BASE_ADDR + code_start (pointing to _start)
    const uint64_t entry_point = BASE_ADDR + code_start;

    // Build the ELF binary
    std::vector<uint8_t> elf;
    elf.reserve(total_file_size);

    // Write ELF header
    write_ehdr(elf, entry_point, ELF_EH_SIZE);

    // Write program header: PT_LOAD covering the entire file
    // The segment is loaded at BASE_ADDR and includes everything
    // After the compiled code returns, execution falls through
    // to the exit syscall in the stub. We need both stub and code
    // to be in the same executable segment.
    //
    // p_offset = 0 (start of file)
    // p_vaddr = BASE_ADDR
    // p_filesz = total_file_size
    // p_memsz = total_file_size
    // Writable: the extern stdlib blob appended after the code contains
    // its own .data (e.g. the number-formatting scratch buffer), which the
    // blob's code mutates at runtime. The image is generated code — a
    // single RWX segment keeps the flat layout intact.
    write_phdr(elf, PF_R | PF_W | PF_X, 0, BASE_ADDR, total_file_size, total_file_size);

    // Write the _start stub
    size_t stub_start_offset = elf.size();
    elf.insert(elf.end(), stub.begin(), stub.end());

    // Patch the CALL instruction in the stub to point to the compiled code
    // CALL offset = target - (call_instruction_address + 5)
    // target = code_start + stub_size + 0 (compiled code starts right after stub)
    // call_instruction_address = code_start + (call_patch_offset - 1)
    // But we're building the file from scratch, so we need absolute positions:
    // call_instruction_addr_in_file = code_start + (call_patch_offset - 1)
    // target_addr_in_file = code_start + stub_size
    // offset = target - (call_addr + 5)
    //        = (code_start + stub_size) - ((code_start + call_patch_offset - 1) + 5)
    //        = stub_size - call_patch_offset - 4

    // Wait, call_patch_offset is the offset of the 4-byte operand within the stub.
    // In the stub: call_opcode at call_patch_offset - 1, operand at call_patch_offset
    // The instruction is at: stub_start + call_patch_offset - 1 (file position)
    // The next instruction after CALL is at: stub_start + call_patch_offset + 3
    // Target (compiled code) is at: stub_start + stub_size
    // Offset = (stub_start + stub_size) - (stub_start + call_patch_offset + 3)
    int32_t call_offset = static_cast<int32_t>(stub_size) -
                          static_cast<int32_t>(call_patch_offset) - 4;

    uint8_t* call_operand = &elf[stub_start_offset + call_patch_offset];
    le32(call_operand, call_offset);

    // Append the compiled code. compiled_code = [text][.rodata]: the DISA
    // compiler appends the string pool after the code, with rodata_size
    // recording the pool's size. .comment goes after .rodata.
    elf.insert(elf.end(), compiled_code.begin(), compiled_code.end());

    // Append the crash-handler blob area (handlers + messages + sigreturn
    // trampoline). Its vaddrs were computed in build_start_stub assuming it
    // starts right after the compiled code — before .comment — so verify.
    // build_start_stub sized it as stub_vaddr + stub_prefix + registration;
    // the compiled code sits between, so the handler vaddrs are wrong unless
    // we account for it. Recompute is impossible here (blob bytes are
    // position-independent only in their lea; sigaction immediates embed
    // vaddrs), so instead pass the compiled size via build: the stub builds
    // its blob area LAST with the final layout — see build_start_stub's
    // two-pass sizing using compiled_code_size_.
    if (!crash_blob_area_.empty()) {
        
        elf.insert(elf.end(), crash_blob_area_.begin(), crash_blob_area_.end());
    }

    // Append the .comment provenance marker (readers also find it via
    // strings on section-less images).
    elf.insert(elf.end(), reinterpret_cast<const uint8_t*>(DEMI_COMMENT),
               reinterpret_cast<const uint8_t*>(DEMI_COMMENT) + std::strlen(DEMI_COMMENT) + 1);

    // The crash-handler blob and .comment extend past the p_filesz computed
    // up front (which covered only the stub + code). The handler READS its
    // own tables and WRITES its scratch buffer, so the tail must be mapped:
    // grow the segment to the real end of file.
    le64(&elf[ELF_EH_SIZE + 32], elf.size());  // p_filesz
    le64(&elf[ELF_EH_SIZE + 40], elf.size());  // p_memsz

    // ---- Dynamic linking tail (only when undefined extern symbols exist)
    // Appends .interp/.dynstr/.dynsym/.hash/.rela.plt/.got.plt/.plt/
    // .dynamic, adds PT_INTERP + PT_DYNAMIC phdrs, and patches each
    // undefined call site's rel32 to its PLT entry. BIND_NOW resolves
    // everything at startup; the PLT entries are plain 'jmp *GOT'.
    if (!undefined_sites.empty()) {
        // unique symbol names, in first-seen order
        std::vector<std::string> names;
        for (const auto& [off, name] : undefined_sites) {
            if (std::find(names.begin(), names.end(), name) == names.end())
                names.push_back(name);
        }

        // .interp
        uint64_t interp_off = elf.size();
        const char interp[] = "/lib64/ld-linux-x86-64.so.2";
        elf.insert(elf.end(), interp, interp + sizeof(interp));

        // .dynstr: needed libs first, then symbol names
        uint64_t dynstr_off = elf.size();
        std::vector<uint8_t> dynstr;
        auto add_str = [&](const std::string& s) -> uint32_t {
            uint32_t pos = static_cast<uint32_t>(dynstr.size());
            dynstr.insert(dynstr.end(), s.begin(), s.end());
            dynstr.push_back(0);
            return pos;
        };
        uint32_t libc_name = add_str("libc.so.6");
        uint32_t libdl_name = add_str("libdl.so.2");
        std::vector<uint32_t> name_offs;
        for (const auto& n : names) name_offs.push_back(add_str(n));

        // append the string table to the image (the add_str offsets are
        // relative to dynstr_off)
        elf.insert(elf.end(), dynstr.begin(), dynstr.end());

        // .dynsym: null entry + one UND GLOBAL FUNC per symbol
        uint64_t dynsym_off = elf.size();
        if (dynsym_off % 8) elf.resize(dynsym_off + (8 - dynsym_off % 8), 0);
        dynsym_off = elf.size();
        auto push_sym = [&](uint32_t name_off) {
            uint8_t sym[24];
            le32(sym, static_cast<uint32_t>(name_off)); // st_name
            sym[4] = static_cast<uint8_t>((2 << 4) | 2); // STB_GLOBAL|STT_FUNC
            sym[5] = 0;                          // st_other
            sym[6] = 0; sym[7] = 0;              // st_shndx = SHN_UNDEF (u16)
            for (int i = 8; i < 24; i++) sym[i] = 0; // st_value, st_size
            elf.insert(elf.end(), sym, sym + 24);
        };
        elf.resize(dynsym_off + 24, 0);          // null symbol
        std::vector<uint32_t> sym_idx;
        for (uint32_t no : name_offs) {
            sym_idx.push_back(static_cast<uint32_t>(
                (elf.size() - dynsym_off) / 24));
            push_sym(no);
        }
        uint64_t dynsym_size = elf.size() - dynsym_off;

        // .hash: nbucket = nsym (identity), nchain = nsym
        uint64_t hash_off = elf.size();
        uint32_t nsym = static_cast<uint32_t>(names.size() + 1);
        uint8_t w4[4];
        le32(w4, nsym); elf.insert(elf.end(), w4, w4 + 4);
        le32(w4, nsym); elf.insert(elf.end(), w4, w4 + 4);
        for (uint32_t b = 0; b < nsym; b++) { le32(w4, b % nsym); elf.insert(elf.end(), w4, w4 + 4); }
        for (uint32_t c = 0; c < nsym; c++) { le32(w4, c + 1 < nsym ? c + 1 : 0); elf.insert(elf.end(), w4, w4 + 4); }
        uint64_t hash_size = elf.size() - hash_off;

        // .rela.plt: JUMP_SLOT entries; r_offset = the GOT slot vaddr
        uint64_t rela_off = elf.size();
        uint64_t got_base_vaddr = BASE_ADDR + elf.size() + 24 * names.size() + 24;
        // (24 = PLT0 placeholder we no longer need; keep GOT[0..2] reserved)
        // Reserve the rela table first so the GOT vaddr is stable:
        elf.resize(rela_off + 24 * names.size(), 0);
        // .got.plt: 3 reserved + one slot per symbol (BIND_NOW: the ld
        // fills them with the resolved addresses at startup)
        while (elf.size() % 8) elf.push_back(0);
        uint64_t got_off = elf.size();
        elf.resize(got_off + 24 + 8 * names.size(), 0);
        for (size_t z = rela_off; z < elf.size(); z++) elf[z] = 0;
        for (size_t i = 0; i < names.size(); i++) {
            uint64_t slot_vaddr = BASE_ADDR + got_off + 24 + 8 * i;
            uint8_t* r = &elf[rela_off + 24 * i];
            le64(r, slot_vaddr);                 // r_offset
            le64(r + 8, (static_cast<uint64_t>(sym_idx[i]) << 32) | 7u); // JUMP_SLOT
            le64(r + 16, 0);                     // r_addend
        }

        // .plt: one 16-byte entry per symbol: jmp *off(%rip); ud2; ud2...
        // rel32 = got_slot - (plt_entry + 6)
        while (elf.size() % 16) elf.push_back(0);
        uint64_t plt_off = elf.size();
        if (std::getenv("DEMI_LINK_DEBUG"))
            std::cerr << "[dyn-tail] rela_off=" << rela_off << " got_off="
                      << got_off << " plt_off=" << plt_off << " nsym="
                      << names.size() << " sites=" << undefined_sites.size()
                      << std::endl;
        for (const auto& [off, nm] : undefined_sites) {
            if (std::getenv("DEMI_LINK_DEBUG"))
                std::cerr << "[dyn-tail] site img_off=" << off << " sym="
                          << nm << std::endl;
        }
        for (size_t i = 0; i < names.size(); i++) {
            uint64_t plt_entry = BASE_ADDR + plt_off + 16 * i;
            uint64_t got_slot = BASE_ADDR + got_off + 24 + 8 * i;
            elf.push_back(0xFF); elf.push_back(0x25);
            int32_t rel = static_cast<int32_t>(got_slot - (plt_entry + 6));
            for (int b = 0; b < 4; b++)
                elf.push_back(static_cast<uint8_t>((static_cast<uint32_t>(rel) >> (b * 8)) & 0xFF));
            elf.push_back(0x0F); elf.push_back(0x0B); // ud2 padding
            elf.resize(plt_off + 16 * (i + 1), 0x90);
        }

        // .dynamic
        uint64_t dyn_off = elf.size();
        auto dt = [&](uint64_t tag, uint64_t val) {
            uint8_t ent[16];
            le64(ent, tag); le64(ent + 8, val);
            elf.insert(elf.end(), ent, ent + 16);
        };
        dt(1, libc_name);                       // DT_NEEDED libc.so.6
        dt(1, libdl_name);                      // DT_NEEDED libdl.so.2
        dt(5, BASE_ADDR + dynstr_off);          // DT_STRTAB
        dt(10, dynstr.size());                  // DT_STRSZ
        dt(6, BASE_ADDR + dynsym_off);          // DT_SYMTAB
        dt(11, 24);                             // DT_SYMENT
        dt(4, BASE_ADDR + hash_off);            // DT_HASH
        dt(3, BASE_ADDR + got_off);             // DT_PLTGOT
        dt(2, 24 * names.size());               // DT_PLTRELSZ
        dt(20, 7);                              // DT_PLTREL = RELA
        dt(23, BASE_ADDR + rela_off);           // DT_JMPREL
        dt(30, 8);                              // DT_FLAGS = BIND_NOW
        dt(0x6ffffffb, 1);                      // DT_FLAGS_1 = NOW
        dt(0, 0);                               // DT_NULL
        uint64_t dyn_size = elf.size() - dyn_off;

        // Patch the undefined call sites: rel32 = plt_entry - (site + 4).
        // site vaddr = BASE_ADDR + file offset of the rel32 operand.
        for (const auto& [img_off, name] : undefined_sites) {
            size_t idx = 0;
            for (size_t k = 0; k < names.size(); k++)
                if (names[k] == name) { idx = k; break; }
            uint64_t site_vaddr = BASE_ADDR + code_start + stub_size + img_off;
            uint64_t plt_entry = BASE_ADDR + plt_off + 16 * idx;
            int32_t rel = static_cast<int32_t>(plt_entry - (site_vaddr + 4));
            uint8_t* p = &elf[code_start + stub_size + img_off];
            if (std::getenv("DEMI_LINK_DEBUG"))
                std::cerr << "[dyn-tail] patch file_off=" << (code_start + stub_size + img_off)
                          << " plt=" << plt_entry << " rel=" << rel << std::endl;
            for (int b = 0; b < 4; b++)
                p[b] = static_cast<uint8_t>((static_cast<uint32_t>(rel) >> (b * 8)) & 0xFF);
        }

        // Program headers: the original PT_LOAD is phdr 0 at ELF_EH_SIZE.
        // Widen it to cover the tail, then add PT_INTERP + PT_DYNAMIC.
        // The file grows; patch p_filesz/p_memsz of phdr 0 and append two
        // phdrs AFTER it — but phdr order for a static image doesn't
        // matter to the kernel as long as they're contiguous before the
        // first PT_LOAD's file data... PT_INTERP must precede PT_LOAD for
        // some loaders; keep the kernel happy by rebuilding the header
        // region: we cannot insert without shifting. Instead: phdr count
        // grows from 1 to 3 — reserve space by rewriting the ELF header
        // (e_phnum=3, e_phoff unchanged) and writing the two extra phdrs
        // at ELF_EH_SIZE + 56 and +112, MOVING the original PT_LOAD to
        // the third slot... the original content (code) starts at
        // ELF_EH_SIZE + 56 already — no room. Simplest robust layout:
        // rebuild the header area with 3 phdrs and shift all content by
        // 2 * 56 bytes. The stub/code vaddrs assume code_start = 64+56;
        // with 3 phdrs it becomes 64 + 168 — the compiled code's
        // absolute references (crash-handler sigaction immediates, BASE_
        // ADDR-relative leas) would need re-relocation. AVOID shifting:
        // keep ONE PT_LOAD covering everything (RWX, as before) and add
        // PT_INTERP/PT_DYNAMIC phdrs in NEW space — the ELF header's
        // phoff region only has room for 1 phdr (56 bytes).
        // SOLUTION: the kernel reads e_phnum phdrs from e_phoff; place
        // the two extra phdrs at the END of the file and point e_phoff
        // there? phdrs must be consecutive. So: write phdr0 (PT_LOAD)
        // at ELF_EH_SIZE as today, and place PT_INTERP+PT_DYNAMIC in a
        // SECOND phdr table? Not supported.
        // REAL SOLUTION: reserve room up front — append the tail FIRST
        // (before writing the header), compute everything, then write
        // the header + 3 phdrs + shift content. To avoid moving the
        // compiled code (absolute vaddrs inside), place the phdr table
        // AFTER the last content but set e_phoff there; the kernel only
        // requires phdrs be readable within some PT_LOAD... phdrs are
        // usually before PT_LOAD but the spec just needs them in a
        // loaded segment. Our single PT_LOAD covers the whole file ✓ —
        // put the phdr table at the END (covered by PT_LOAD, RWX ✓).
        // Rewrite: phdr0 at ELF_EH_SIZE (PT_LOAD, covering the whole
        // file INCLUDING the appended phdr table), phdr1 (PT_INTERP)
        // and phdr2 (PT_DYNAMIC) in the trailing table.
        // Because the content already sits at fixed offsets, the trailing
        // phdr table is appended last; nothing shifts ✓.
        uint64_t phdr_table_off = elf.size();
        // Trailing phdr table: PT_INTERP, PT_DYNAMIC, then phdr0 (PT_LOAD)
        // copied from its original slot — three 56-byte entries. The
        // segment's filesz is widened AFTER the appends so the whole
        // table is covered: when the table straddles a page boundary
        // (e_phoff near the segment end), a short filesz leaves the last
        // phdr's tail unmapped and ld.so faults reading it at startup.
        uint8_t ph[56];
        // PT_INTERP
        std::memset(ph, 0, 56);
        le32(ph, 3);                             // PT_INTERP
        le64(ph + 8, interp_off);                // p_offset
        le64(ph + 16, BASE_ADDR + interp_off);   // p_vaddr
        le64(ph + 24, BASE_ADDR + interp_off);   // p_paddr
        le64(ph + 32, sizeof(interp));           // p_filesz
        le64(ph + 40, sizeof(interp));           // p_memsz
        le64(ph + 48, 0x4);                      // align = 4? page
        elf.insert(elf.end(), ph, ph + 56);
        // PT_DYNAMIC
        std::memset(ph, 0, 56);
        le32(ph, 2);                             // PT_DYNAMIC
        le64(ph + 8, dyn_off);
        le64(ph + 16, BASE_ADDR + dyn_off);
        le64(ph + 24, BASE_ADDR + dyn_off);
        le64(ph + 32, dyn_size);
        le64(ph + 40, dyn_size);
        le64(ph + 48, 8);
        elf.insert(elf.end(), ph, ph + 56);
        // e_phnum = 3, e_phoff moves to the trailing table; phdr0
        // (PT_LOAD) is copied there too — the kernel reads e_phnum
        // phdrs consecutively from e_phoff, and there was no room for
        // three consecutive phdrs before the code (the compiled code's
        // absolute vaddrs forbid shifting it).
        // Copy phdr0 into the trailing table and blank the original.
        std::memcpy(ph, &elf[ELF_EH_SIZE], 56);
        elf.insert(elf.end(), ph, ph + 56);
        std::memset(&elf[ELF_EH_SIZE], 0, 56);
        // Widen phdr0's filesz/memsz to cover the file including the
        // full 3-phdr trailing table (do this AFTER the copies above so
        // the copied phdr0 also carries the widened sizes).
        uint64_t total = elf.size();
        le64(&elf[phdr_table_off + 2 * 56 + 32], total);  // copied phdr0 p_filesz
        le64(&elf[phdr_table_off + 2 * 56 + 40], total);  // copied phdr0 p_memsz
        le64(elf.data() + 32, phdr_table_off);   // e_phoff
        le16(elf.data() + 56, 3);                // e_phnum
        // The trailing table order: PT_INTERP, PT_DYNAMIC, PT_LOAD —
        // PT_INTERP should come first; we inserted INTERP, DYNAMIC,
        // then LOAD — acceptable (kernel scans all phdrs; p_offset
        // fields carry the meaning).
    }

    // If debug info requested, append ELF section headers with DWARF stubs
    if (include_debug_info) {
        add_debug_sections(elf, code_start, stub_size, compiled_code.size(), source_file, line_entries, rodata_size, std::strlen(DEMI_COMMENT) + 1, function_symbols);
        // Fix PT_LOAD filesz/memsz to cover the appended sections
        le64(&elf[ELF_EH_SIZE + 32], elf.size());  // p_filesz
        le64(&elf[ELF_EH_SIZE + 40], elf.size());  // p_memsz
    }
    return elf;
}

// Add ELF section headers and minimal DWARF debug sections
void ELFEmitter::add_debug_sections(std::vector<uint8_t>& elf,
    uint64_t code_start, size_t stub_size, size_t code_size,
    const std::string& source_file,
    const std::vector<std::pair<uint64_t, uint32_t>>* line_entries,
    size_t rodata_size, size_t comment_size,
    const std::vector<std::pair<uint64_t, std::string>>* function_symbols)
{
    auto push32 = [&](uint32_t v) { for(int i=0;i<4;i++) elf.push_back((v>>(i*8))&0xFF); };
    auto push64 = [&](uint64_t v) { for(int i=0;i<8;i++) elf.push_back((v>>(i*8))&0xFF); };

    // Section name string table, built programmatically so the name offsets
    // can never drift (D1: the hand-written offsets were off by one, which
    // stripped the leading dot from every section name readelf/gdb saw).
    std::string shstr(1, '\0');
    auto add_name = [&](const std::string& n) -> uint32_t {
        uint32_t off = static_cast<uint32_t>(shstr.size());
        shstr.insert(shstr.end(), n.begin(), n.end());
        shstr.push_back('\0');
        return off;
    };
    const uint32_t name_text = add_name(".text");
    const uint32_t name_shstrtab = add_name(".shstrtab");
    const uint32_t name_symtab = add_name(".symtab");
    const uint32_t name_strtab = add_name(".strtab");
    const uint32_t name_debug_info = add_name(".debug_info");
    const uint32_t name_debug_line = add_name(".debug_line");
    const uint32_t name_debug_abbrev = add_name(".debug_abbrev");
    const uint32_t name_debug_str = add_name(".debug_str");
    const uint32_t name_rodata = add_name(".rodata");
    const uint32_t name_comment = add_name(".comment");

    uint64_t text_size = stub_size + code_size;
    uint64_t text_offset = code_start;
    uint64_t shstr_offset = elf.size();
    elf.insert(elf.end(), shstr.begin(), shstr.end());

    // Generate real DWARF sections or empty stubs
    std::vector<uint8_t> debug_line_data, debug_info_data, debug_abbrev_data, debug_str_data;

    if (line_entries && !line_entries->empty()) {
        // Build LineEntry vector from the pairs
        std::vector<Assembler::LineEntry> entries;
        for (const auto& [addr, line] : *line_entries) {
            entries.push_back({BASE_ADDR + code_start + stub_size + addr, line});
        }
        auto dwarf = Assembler::generate_dwarf(
            source_file.empty() ? "<stdin>" : source_file,
            BASE_ADDR + code_start + stub_size, entries, ".");
        debug_line_data = dwarf.debug_line;
        debug_info_data = dwarf.debug_info;
        debug_abbrev_data = dwarf.debug_abbrev;
        debug_str_data = dwarf.debug_str;
    }

    // Write DWARF section data
    auto write_dwarf = [&](const std::vector<uint8_t>& data) {
        uint64_t off = elf.size();
        elf.insert(elf.end(), data.begin(), data.end());
        return off;
    };
    uint64_t debug_info_off = write_dwarf(debug_info_data);
    uint64_t debug_line_off = write_dwarf(debug_line_data);
    uint64_t debug_abbrev_off = write_dwarf(debug_abbrev_data);
    uint64_t debug_str_off = write_dwarf(debug_str_data);

    // Build .strtab + .symtab (D3): one FUNC symbol per function boundary
    // plus the runtime stub and the compiled program, so GDB can name
    // frames and break on real functions. `_start` is the ELF entry point
    // (the runtime stub) — previously it named the compiled code while the
    // entry pointed at the stub, so `break _start` missed the entry.
    std::vector<uint8_t> strtab = {0};
    auto add_sym_name = [&](const std::string& n) -> uint32_t {
        uint32_t off = static_cast<uint32_t>(strtab.size());
        strtab.insert(strtab.end(), n.begin(), n.end());
        strtab.push_back(0);
        return off;
    };

    struct SymEntry { uint32_t name; uint8_t info; uint32_t shndx; uint64_t value; uint64_t size; };
    std::vector<SymEntry> syms;

    const uint64_t stub_vaddr = BASE_ADDR + code_start;
    const uint64_t main_vaddr = BASE_ADDR + code_start + stub_size;
    const uint32_t text_shndx = 1;
    syms.push_back({add_sym_name("_start"), 0x12, text_shndx, stub_vaddr, stub_size});
    syms.push_back({add_sym_name("demi_main"), 0x12, text_shndx, main_vaddr,
                    static_cast<uint64_t>(code_size - rodata_size)});
    if (function_symbols) {
        // Sizes = distance to the next function (native offset order);
        // the last one runs to the end of the compiled text.
        std::vector<std::pair<uint64_t, std::string>> fns = *function_symbols;
        std::sort(fns.begin(), fns.end());
        for (size_t i = 0; i < fns.size(); ++i) {
            const uint64_t start = fns[i].first;
            const uint64_t end = (i + 1 < fns.size()) ? fns[i + 1].first
                                                      : (code_size - rodata_size);
            if (start >= end) continue;
            syms.push_back({add_sym_name(fns[i].second), 0x12, text_shndx,
                            main_vaddr + start, end - start});
        }
    }

    std::vector<uint8_t> symtab;
    auto push32s = [&](uint32_t v) { for(int i=0;i<4;i++) symtab.push_back((v>>(i*8))&0xFF); };
    auto push64s = [&](uint64_t v) { for(int i=0;i<8;i++) symtab.push_back((v>>(i*8))&0xFF); };
    for(int i=0;i<24;i++) symtab.push_back(0);  // NULL entry
    for (const auto& s : syms) {
        push32s(s.name);                            // st_name
        symtab.push_back(s.info);                   // STB_GLOBAL | STT_FUNC
        symtab.push_back(0);                        // st_other
        symtab.push_back(s.shndx); symtab.push_back(0);  // st_shndx
        push64s(s.value);                           // st_value
        push64s(s.size);                            // st_size
    }

    uint64_t symtab_off = elf.size(); elf.insert(elf.end(), symtab.begin(), symtab.end());
    uint64_t strtab_off = elf.size(); elf.insert(elf.end(), strtab.begin(), strtab.end());

    // .rodata and .comment: the string pool + provenance marker appended
    // after the code. compiled_code = [text][rodata], so the pool starts at
    // code_start + stub + (code_size - rodata_size) and .comment follows
    // the whole code blob. Sizes are 0 for .asm images (no pool).
    uint64_t rodata_off = code_start + stub_size + (code_size - rodata_size);
    uint64_t comment_off = code_start + stub_size + code_size;
    // NULL + .text + .shstrtab + .symtab + .strtab + 4 DWARF + .rodata + .comment
    uint8_t shnum = 11;

    // Section headers — rewrite: remove old shnum declaration
    uint64_t shdr_start = elf.size();

    le64(&elf[0x28], shdr_start);
    le16(&elf[0x3C], shnum);
    le16(&elf[0x3E], 2);  // shstrndx
    le16(&elf[0x3A], 64); // shentsize

    for(int i=0;i<64;i++) elf.push_back(0);  // NULL

    push32(name_text); push32(1); push64(6);
    push64(BASE_ADDR + code_start); push64(text_offset); push64(text_size);
    push32(0); push32(0); push64(16); push64(0);

    push32(name_shstrtab); push32(3); push64(0);
    push64(0); push64(shstr_offset); push64(shstr.size());
    push32(0); push32(0); push64(1); push64(0);

    push32(name_symtab); push32(2); push64(0);
    push64(0); push64(symtab_off); push64(symtab.size());
    push32(4); push32(1); push64(8); push64(24);

    push32(name_strtab); push32(3); push64(0);
    push64(0); push64(strtab_off); push64(strtab.size());
    push32(0); push32(0); push64(1); push64(0);

    push32(name_debug_info); push32(1); push64(0);
    push64(0); push64(debug_info_off); push64(debug_info_data.size());
    push32(0); push32(0); push64(1); push64(0);

    push32(name_debug_line); push32(1); push64(0);
    push64(0); push64(debug_line_off); push64(debug_line_data.size());
    push32(0); push32(0); push64(1); push64(0);

    push32(name_debug_abbrev); push32(1); push64(0);
    push64(0); push64(debug_abbrev_off); push64(debug_abbrev_data.size());
    push32(0); push32(0); push64(1); push64(0);

    push32(name_debug_str); push32(1); push64(0);
    push64(0); push64(debug_str_off); push64(debug_str_data.size());
    push32(0); push32(0); push64(1); push64(0);

    // .rodata — SHT_PROGBITS, allocatable, read-only. Covers the string
    // pool appended after the code (size 0 when the image has none).
    push32(name_rodata); push32(1); push64(2);   // SHF_ALLOC
    push64(BASE_ADDR + rodata_off); push64(rodata_off); push64(rodata_size);
    push32(0); push32(0); push64(1); push64(0);

    // .comment — SHT_PROGBITS, non-allocatable. The Demi version marker.
    push32(name_comment); push32(1); push64(0);
    push64(0); push64(comment_off); push64(comment_size);
    push32(0); push32(0); push64(1); push64(0);
}

// Standard CRC-32 (IEEE 802.3, reflected), the polynomial objcopy's
// .gnu_debuglink payload uses.
static uint32_t debuglink_crc32(const uint8_t* data, size_t size) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

// G9: stripped companion of a -g image. Removes .symtab, its .strtab, and
// the .debug_* sections; keeps .text/.rodata/.comment/.shstrtab and any
// dynamic-linking tail (their file offsets are untouched); appends a
// .gnu_debuglink section naming `debug_filename` with the CRC32 of the
// debug image, so `gdb ./out` auto-loads ./out.debug.
std::vector<uint8_t> ELFEmitter::build_stripped_with_debuglink(
    const std::vector<uint8_t>& debug_elf,
    const std::string& debug_filename)
{
    auto rd16 = [&](size_t off) -> uint16_t {
        return static_cast<uint16_t>(debug_elf[off] |
                                     (static_cast<uint16_t>(debug_elf[off + 1]) << 8));
    };
    auto rd32 = [&](size_t off) -> uint32_t {
        return static_cast<uint32_t>(debug_elf[off]) |
               (static_cast<uint32_t>(debug_elf[off + 1]) << 8) |
               (static_cast<uint32_t>(debug_elf[off + 2]) << 16) |
               (static_cast<uint32_t>(debug_elf[off + 3]) << 24);
    };
    auto rd64 = [&](size_t off) -> uint64_t {
        uint64_t v = 0;
        for (int i = 0; i < 8; ++i) v |= static_cast<uint64_t>(debug_elf[off + i]) << (8 * i);
        return v;
    };
    auto le32 = [&](std::vector<uint8_t>& buf, uint32_t v) {
        for (int i = 0; i < 4; ++i) buf.push_back((v >> (i * 8)) & 0xFF);
    };
    auto le64 = [&](std::vector<uint8_t>& buf, uint64_t v) {
        for (int i = 0; i < 8; ++i) buf.push_back((v >> (i * 8)) & 0xFF);
    };

    const uint64_t shoff = rd64(0x28);
    const uint16_t shnum = rd16(0x3C);
    const uint16_t shentsize = rd16(0x3A);
    const uint16_t shstrndx = rd16(0x3E);

    // Section header i lives at shoff + i * shentsize; fields per ELF64:
    // name(4) type(4) flags(8) addr(8) offset(8) size(8) link(4) info(4)
    // addralign(8) entsize(8).
    auto sh_name = [&](size_t h) { return rd32(h + 0); };
    auto sh_type = [&](size_t h) { return rd32(h + 4); };
    auto sh_offset = [&](size_t h) { return rd64(h + 24); };
    auto sh_size = [&](size_t h) { return rd64(h + 32); };
    auto sh_link = [&](size_t h) { return rd32(h + 40); };

    // shstrtab bytes (kept verbatim so kept sections' name offsets stay valid)
    const size_t shstr_h = shoff + static_cast<size_t>(shstrndx) * shentsize;
    const uint64_t shstr_off = sh_offset(shstr_h);
    const uint64_t shstr_size = sh_size(shstr_h);

    // Build the removal set: .symtab (and its linked .strtab) plus every
    // .debug_* section. Everything else keeps its data and header. Section
    // names live in .shstrtab at each header's sh_name offset.
    const char* shstr_base = reinterpret_cast<const char*>(&debug_elf[shstr_off]);
    auto sec_name = [&](size_t h) -> std::string {
        const uint32_t noff = sh_name(h);
        if (noff >= shstr_size) return "";
        return std::string(shstr_base + noff);
    };
    std::vector<bool> remove(shnum, false);
    uint32_t symtab_link_strtab = 0xFFFFFFFFu;
    for (uint16_t i = 0; i < shnum; ++i) {
        const size_t h = shoff + static_cast<size_t>(i) * shentsize;
        const std::string name = sec_name(h);
        if (sh_type(h) == 2 /*SHT_SYMTAB*/) {
            remove[i] = true;
            symtab_link_strtab = sh_link(h);
        } else if (name.rfind(".debug", 0) == 0) {
            remove[i] = true;
        }
    }
    if (symtab_link_strtab != 0xFFFFFFFFu && symtab_link_strtab < shnum) {
        remove[symtab_link_strtab] = true;
    }

    // The region up to the end of .shstrtab is kept verbatim: ELF headers,
    // program headers, code, crash blob, .comment, any dynamic-linking
    // tail, then the section-name table. Everything from the first removed
    // section after that to shoff is dropped.
    uint64_t kept_end = shstr_off + shstr_size;
    std::vector<uint8_t> out(debug_elf.begin(), debug_elf.begin() + static_cast<long>(kept_end));

    // New shstrtab = the old bytes + ".gnu_debuglink\0" (old offsets valid);
    // the copied .shstrtab header's size is patched below to cover it.
    const uint32_t name_debuglink = static_cast<uint32_t>(shstr_size);
    out.insert(out.end(), {'.', 'g', 'n', 'u', '_', 'd', 'e', 'b', 'u', 'g',
                           'l', 'i', 'n', 'k', '\0'});

    // .gnu_debuglink payload: file name, NUL-padded to 4-byte alignment,
    // then the CRC32 of the debug file.
    const uint32_t crc = debuglink_crc32(debug_elf.data(), debug_elf.size());
    const uint64_t dl_data_off = out.size();
    out.insert(out.end(), debug_filename.begin(), debug_filename.end());
    out.push_back('\0');
    // gdb aligns the CRC within the section payload (name NUL-padded to a
    // 4-byte boundary from the section start), not the file offset.
    while ((out.size() - dl_data_off) % 4 != 0) out.push_back('\0');
    le32(out, crc);
    const uint64_t dl_payload_size = out.size() - dl_data_off;

    // Section headers: keep headers in their original order (header 0 is
    // the mandatory NULL section and is kept like any other; removed
    // sections are skipped), then the debuglink header. Track the
    // shstrtab's new index.
    const uint64_t new_shoff = out.size();
    uint16_t new_shstrndx = 0;
    uint16_t count = 0;
    auto emit_header = [&](const uint8_t* src) {
        out.insert(out.end(), src, src + shentsize);
        ++count;
    };
    for (uint16_t i = 0; i < shnum; ++i) {
        if (remove[i]) continue;
        const size_t h = shoff + static_cast<size_t>(i) * shentsize;
        if (i == shstrndx) new_shstrndx = count;
        emit_header(&debug_elf[h]);
    }
    // The copied .shstrtab header still declares the OLD table size; the
    // appended ".gnu_debuglink" name extends it in place.
    {
        uint8_t* shstr_hdr = &out[new_shoff + static_cast<size_t>(new_shstrndx) * shentsize];
        const uint64_t old_size = static_cast<uint64_t>(shstr_size);
        for (int i = 0; i < 8; ++i) {
            shstr_hdr[32 + i] = static_cast<uint8_t>((old_size + 15) >> (8 * i));
        }
    }

    // .gnu_debuglink: SHT_PROGBITS, no flags/addr, points at the payload.
    {
        std::vector<uint8_t> hdr(shentsize, 0);
        auto st32 = [&](size_t off, uint32_t v) {
            for (int i = 0; i < 4; ++i) hdr[off + i] = (v >> (i * 8)) & 0xFF;
        };
        auto st64 = [&](size_t off, uint64_t v) {
            for (int i = 0; i < 8; ++i) hdr[off + i] = (v >> (i * 8)) & 0xFF;
        };
        st32(0, name_debuglink);
        st32(4, 1);  // SHT_PROGBITS
        st64(24, dl_data_off);
        st64(32, dl_payload_size);
        st64(48, 4);  // sh_addralign
        out.insert(out.end(), hdr.begin(), hdr.end());
        ++count;
    }

    // Patch the ELF header and the first PT_LOAD segment.
    auto put16 = [&](size_t off, uint16_t v) {
        out[off] = v & 0xFF;
        out[off + 1] = (v >> 8) & 0xFF;
    };
    auto put32 = [&](size_t off, uint32_t v) {
        for (int i = 0; i < 4; ++i) out[off + i] = (v >> (i * 8)) & 0xFF;
    };
    auto put64 = [&](size_t off, uint64_t v) {
        for (int i = 0; i < 8; ++i) out[off + i] = (v >> (i * 8)) & 0xFF;
    };
    put64(0x28, new_shoff);                 // e_shoff
    put16(0x3A, static_cast<uint16_t>(shentsize));  // e_shentsize
    put16(0x3C, count);                     // e_shnum
    put16(0x3E, new_shstrndx);              // e_shstrndx
    // The loadable content ends where the section-name table began; the
    // stripped file only carries that part of the segment. The first
    // program header sits at ELF_EH_SIZE (64) — p_filesz @ +32, p_memsz @ +40.
    put64(64 + 32, kept_end);  // p_filesz
    put64(64 + 40, kept_end);  // p_memsz

    return out;
}

bool ELFEmitter::write_to_file(const std::vector<uint8_t>& elf_data,
                                const std::string& output_path) {
    std::ofstream out(output_path, std::ios::binary);
    if (!out) {
        std::cerr << "Error: Cannot create output file: " << output_path << std::endl;
        return false;
    }
    out.write(reinterpret_cast<const char*>(elf_data.data()),
              static_cast<std::streamsize>(elf_data.size()));
    if (!out) {
        std::cerr << "Error: Failed to write ELF data to: " << output_path << std::endl;
        return false;
    }

    // Make the file executable
    if (chmod(output_path.c_str(), 0755) != 0) {
        std::cerr << "Warning: Failed to set executable permission on: " << output_path << std::endl;
    }

    return true;
}

// ============================================================
// ELF32 executable generator
// ============================================================
namespace {

// 32-bit fault handler template, same contract as the 64-bit one but with
// int 0x80 syscalls and a shorter message. PIC message addressing: `call
// next` pushes the return address (blob+5), which is exactly where the
// message sits — `pop esi` loads it directly.
//   E8 0F 00 00 00     call next      ; rel32 = 15 → lands past the message
//   <15 message bytes>                ; data only — control never lands here
//   next: 5E           pop esi        ; esi = &message (= call return addr)
//   89 F1              mov ecx, esi
//   BA 0D 00 00 00     mov edx, 13    ; "demi: fault N\n" (no NUL)
//   BB 02 00 00 00     mov ebx, 2
//   B8 04 00 00 00     mov eax, 4     ; sys_write
//   CD 80              int 0x80
//   BB <exit>          mov ebx, 128+signal
//   B8 01 00 00 00     mov eax, 1     ; sys_exit
//   CD 80              int 0x80
static const uint8_t kFaultHandler32[] = {
    0xE8, 0x0F, 0x00, 0x00, 0x00,               // call next (skips 15-byte message)
    0x64, 0x65, 0x6D, 0x69, 0x3A, 0x20, 0x66,   // message "demi: fault N\n" + NUL
    0x61, 0x75, 0x6C, 0x74, 0x20, 0x35, 0x0A, 0x00,
    0x5E,                                       // next: pop esi (=&message)
    0x89, 0xF1,                                 // mov ecx, esi
    0xBA, 0x0D, 0x00, 0x00, 0x00,               // mov edx, 13
    0xBB, 0x02, 0x00, 0x00, 0x00,               // mov ebx, 2
    0xB8, 0x04, 0x00, 0x00, 0x00,               // mov eax, 4 (sys_write)
    0xCD, 0x80,                                 // int 0x80
    0xBB, 0x8B, 0x00, 0x00, 0x00,               // mov ebx, 139 (patched exit)
    0xB8, 0x01, 0x00, 0x00, 0x00,               // mov eax, 1 (sys_exit)
    0xCD, 0x80,                                 // int 0x80
};
static constexpr size_t kMsg32Offset   = 5;     // message offset in blob
static constexpr size_t kDigit32Offset = kMsg32Offset + 12;
static constexpr size_t kExit32Offset  = 44;    // imm32 of "mov ebx, <exit>"

// Register one i386 handler: rt_sigaction(signum, &act, NULL, 8) is syscall
// 174 on int 0x80. struct old_sigaction (i386): handler(4), mask(4),
// flags(4), restorer(4) = 16 bytes; SA_SIGINFO = 4.
static void append_fault_handlers_32(std::vector<uint8_t>& stub, uint32_t stub_vaddr) {
    struct FaultInfo { uint32_t signum; uint8_t digit; uint32_t exit_code; };
    static constexpr FaultInfo kFaults32[] = {
        {11, '1', 139},   // SIGSEGV
        {4,  '4', 132},   // SIGILL
        {8,  '8', 136},   // SIGFPE
        {5,  '5', 133},   // SIGTRAP
    };

    // Sizing pass: registration length is fixed (immediate-encoded), so
    // measure with dummy addresses, then emit for real. Layout produced:
    // [registration][jmp user_code][handler blobs (data)]. The stub falls
    // through into registration; the jmp skips the blobs into user code.
    std::vector<uint8_t> reg_code;
    auto emit_registration = [&](std::vector<uint8_t>& out,
                                 const std::vector<uint32_t>& vaddrs) {
        for (size_t i = 0; i < std::size(kFaults32); i++) {
            const uint32_t signum = kFaults32[i].signum;
            const uint32_t handler = vaddrs[i];
            // sub esp, 32                83 EC 20
            out.insert(out.end(), {0x83, 0xEC, 0x20});
            // mov [esp+0], handler       C7 04 24 imm32
            out.insert(out.end(), {0xC7, 0x04, 0x24});
            out.push_back(handler & 0xFF); out.push_back((handler >> 8) & 0xFF);
            out.push_back((handler >> 16) & 0xFF); out.push_back((handler >> 24) & 0xFF);
            // mov dword [esp+4], 4       C7 44 24 04 04 00 00 00  (sa_flags =
            // SA_SIGINFO — rt_sigaction(174) uses the NEW struct layout on
            // i386 too: handler, flags, restorer, mask)
            out.insert(out.end(), {0xC7, 0x44, 0x24, 0x04, 0x04, 0x00, 0x00, 0x00});
            // mov dword [esp+8], 0       C7 44 24 08 00 00 00 00  (sa_restorer:
            // i386 handlers exit directly, no restorer needed)
            out.insert(out.end(), {0xC7, 0x44, 0x24, 0x08, 0x00, 0x00, 0x00, 0x00});
            // mov dword [esp+12], 0      C7 44 24 0C 00 00 00 00  (sa_mask low)
            out.insert(out.end(), {0xC7, 0x44, 0x24, 0x0C, 0x00, 0x00, 0x00, 0x00});
            // mov dword [esp+16], 0      C7 44 24 10 00 00 00 00  (sa_mask high)
            out.insert(out.end(), {0xC7, 0x44, 0x24, 0x10, 0x00, 0x00, 0x00, 0x00});
            // mov eax, 174 (rt_sigaction)   B8 AE 00 00 00
            out.insert(out.end(), {0xB8, 0xAE, 0x00, 0x00, 0x00});
            // mov ebx, signum            BB imm32
            out.insert(out.end(), {0xBB});
            out.push_back(signum & 0xFF); out.push_back((signum >> 8) & 0xFF);
            out.push_back((signum >> 16) & 0xFF); out.push_back((signum >> 24) & 0xFF);
            // mov ecx, esp               89 E1
            out.insert(out.end(), {0x89, 0xE1});
            // xor edx, edx               31 D2
            out.insert(out.end(), {0x31, 0xD2});
            // mov esi, 8                 BE 08 00 00 00  (sigsetsize — 4th arg
            // on i386 lives in ESI, not r10 as on x86-64)
            out.insert(out.end(), {0xBE, 0x08, 0x00, 0x00, 0x00});
            // int 0x80                   CD 80
            out.insert(out.end(), {0xCD, 0x80});
            // add esp, 32                83 C4 20
            out.insert(out.end(), {0x83, 0xC4, 0x20});
        }
    };

    // Measure registration size, then compute blob vaddrs for the layout
    // [pushad][registration][popad][jmp][blobs]. The guard adds 2 bytes.
    std::vector<uint32_t> dummy(std::size(kFaults32), 0);
    emit_registration(reg_code, dummy);
    const uint32_t reg_size =
        static_cast<uint32_t>(reg_code.size()) + 2;  // pushad + popad
    const uint32_t jmp_size = 5;

    std::vector<uint32_t> handler_vaddrs;
    for (size_t i = 0; i < std::size(kFaults32); i++) {
        handler_vaddrs.push_back(stub_vaddr + reg_size + jmp_size +
                                 static_cast<uint32_t>(i) * sizeof(kFaultHandler32));
    }

    // Re-emit with the real handler addresses — the sizing pass encoded
    // dummies that would register SIG_DFL.
    reg_code.clear();
    emit_registration(reg_code, handler_vaddrs);

    // The 32-bit stub hands ESI (VM memory base) and EDI (regfile) to the
    // compiled code by fallthrough — the registration syscalls clobber
    // EAX/EBX/ECX/EDX/ESI, so save/restore everything around the block.
    // pushad/popad (60/61) covers all eight GP registers.
    std::vector<uint8_t> guarded;
    guarded.push_back(0x60);  // pushad
    guarded.insert(guarded.end(), reg_code.begin(), reg_code.end());
    guarded.push_back(0x61);  // popad
    reg_code = std::move(guarded);

    stub.insert(stub.end(), reg_code.begin(), reg_code.end());

    // Trampoline back to the compiled code (jmp rel32; patched by the caller
    // once the final layout is known — it appends the jmp).
    (void)stub_vaddr;
}

} // namespace

std::vector<uint8_t> ELFEmitter::generate_executable_32(
    const std::vector<uint8_t>& compiled_code,
    const std::string& entry_name)
{
    // 32-bit stub: allocate regfile + memory, then fall through to compiled code
    // Uses int 0x80 for syscalls (32-bit ABI)
    std::vector<uint8_t> stub = {
        0x55,                               // push ebp
        0x89, 0xE5,                         // mov ebp, esp
        // sys_brk to allocate 64KB memory
        0xB8, 0x2D, 0x00, 0x00, 0x00,       // mov eax, 45 (brk)
        0x31, 0xDB,                         // xor ebx, ebx
        0xCD, 0x80,                         // int 0x80
        0x89, 0xC6,                         // mov esi, eax (memory base)
        0x89, 0xC3,                         // mov ebx, eax (old break)
        0x81, 0xC3, 0x00, 0x00, 0x01, 0x00, // add ebx, 65536
        0xB8, 0x2D, 0x00, 0x00, 0x00,       // mov eax, 45
        0xCD, 0x80,                         // int 0x80
        // Allocate register file: edi = esi + 1104
        0x89, 0xF7,                         // mov edi, esi
        0x81, 0xC7, 0x50, 0x04, 0x00, 0x00, // add edi, 1104
        // Fall through to compiled code
    };
    
    const uint32_t BASE = 0x08048000;
    uint32_t entry = BASE + 0x54; // ELF header (52) + program header (32)
    
    std::vector<uint8_t> elf;
    elf.resize(52);  // ELF32 header
    uint8_t* e = elf.data();
    
    // e_ident
    e[0]=0x7F; e[1]='E'; e[2]='L'; e[3]='F';
    e[4]=1; e[5]=1; e[6]=1; e[7]=0;  // 32-bit, LE, v1
    
    // e_type=ET_EXEC, e_machine=EM_386
    e[0x10]=2; e[0x11]=0; e[0x12]=3; e[0x13]=0;
    
    // e_version
    e[0x14]=1; e[0x15]=0; e[0x16]=0; e[0x17]=0;
    
    // e_entry
    auto w32_elf = [&](size_t off, uint32_t v){e[off]=v&0xFF;e[off+1]=(v>>8)&0xFF;e[off+2]=(v>>16)&0xFF;e[off+3]=(v>>24)&0xFF;};
    w32_elf(0x18, entry);
    
    // e_phoff=52, e_shoff=0
    w32_elf(0x1C, 52); w32_elf(0x20, 0);
    
    // e_flags=0
    w32_elf(0x24, 0);
    
    // e_ehsize=52, e_phentsize=32, e_phnum=1, e_shentsize=0, e_shnum=0, e_shstrndx=0
    e[0x28]=52; e[0x29]=0;
    e[0x2A]=32; e[0x2B]=0;
    e[0x2C]=1;  e[0x2D]=0;
    e[0x2E]=0;  e[0x2F]=0;
    e[0x30]=0;  e[0x31]=0;
    e[0x32]=0;  e[0x33]=0;
    
    // Program header
    elf.resize(84);
    uint8_t* p = elf.data() + 52;
    auto w32_ph = [&](size_t off, uint32_t v){p[off]=v&0xFF;p[off+1]=(v>>8)&0xFF;p[off+2]=(v>>16)&0xFF;p[off+3]=(v>>24)&0xFF;};
    // p_type=PT_LOAD, p_offset=0
    w32_ph(0, 1); w32_ph(4, 0);
    // p_vaddr=BASE, p_paddr=BASE
    w32_ph(8, BASE); w32_ph(12, BASE);
    // p_filesz, p_memsz
    // The fault handlers + rt_sigaction registration are appended after the
    // compiled code (registration must run before user code, so the stub
    // calls it via a jmp over the code — see below), so reserve their space
    // in the PT_LOAD first.
    std::vector<uint8_t> handlers_blob;
    {
        // Layout: [ELF header][program header][stub][registration][jmp][blobs][user code].
        // The registration code runs after the stub's brk setup and before
        // user code; handler blobs sit AFTER the jmp as data (executed only
        // via signal delivery). append_fault_handlers_32 emits only the
        // registration and computes blob vaddrs for [registration][jmp].
        const uint32_t code_vaddr = BASE + 84 + static_cast<uint32_t>(stub.size());
        append_fault_handlers_32(handlers_blob, code_vaddr);
        // After registration: the handler blobs (data-only from the fallthrough's
        // perspective — the jmp below skips them).
        const uint32_t jmp_site = code_vaddr + static_cast<uint32_t>(handlers_blob.size());
        const uint32_t blobs_start = jmp_site + 5;
        const uint32_t blobs_size = static_cast<uint32_t>(std::size(kFaultHandler32)) * 4;
        const uint32_t user_code_vaddr = blobs_start + blobs_size;
        handlers_blob.push_back(0xE9);
        handlers_blob.push_back(user_code_vaddr - (jmp_site + 5) & 0xFF);
        handlers_blob.push_back(((user_code_vaddr - (jmp_site + 5)) >> 8) & 0xFF);
        handlers_blob.push_back(((user_code_vaddr - (jmp_site + 5)) >> 16) & 0xFF);
        handlers_blob.push_back(((user_code_vaddr - (jmp_site + 5)) >> 24) & 0xFF);
        // Blob copies (digit + exit code patched per signal).
        struct FaultInfo32 { uint32_t signum; uint8_t digit; uint32_t exit_code; };
        static constexpr FaultInfo32 kFaults32b[] = {
            {11, '1', 139}, {4, '4', 132}, {8, '8', 136}, {5, '5', 133},
        };
        for (const auto& fault : kFaults32b) {
            const size_t blob_start = handlers_blob.size();
            handlers_blob.insert(handlers_blob.end(), kFaultHandler32,
                                 kFaultHandler32 + sizeof(kFaultHandler32));
            handlers_blob[blob_start + kDigit32Offset] = fault.digit;
            handlers_blob[blob_start + kExit32Offset + 0] = fault.exit_code & 0xFF;
            handlers_blob[blob_start + kExit32Offset + 1] = (fault.exit_code >> 8) & 0xFF;
            handlers_blob[blob_start + kExit32Offset + 2] = (fault.exit_code >> 16) & 0xFF;
            handlers_blob[blob_start + kExit32Offset + 3] = (fault.exit_code >> 24) & 0xFF;
        }
    }
    const uint32_t total = 84 + stub.size() + handlers_blob.size() + compiled_code.size();
    w32_ph(16, total); w32_ph(20, total);
    // p_flags=RWX(7), p_align=0x1000
    w32_ph(24, 7); w32_ph(28, 0x1000);

    // Stub + registration/handlers + compiled code
    elf.insert(elf.end(), stub.begin(), stub.end());
    elf.insert(elf.end(), handlers_blob.begin(), handlers_blob.end());
    elf.insert(elf.end(), compiled_code.begin(), compiled_code.end());

    return elf;
}

} // namespace CodeGen
