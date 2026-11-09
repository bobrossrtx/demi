#include "elf_emitter.hpp"
#include "../assembler/dwarf_emitter.hpp"
#include <cstring>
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
static constexpr const char* DEMI_COMMENT = "Demi native codegen v1.0.0";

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
// The compiled code additionally owns a mmap'd heap arena; its base is
// recorded at [RSI+0x1FF8] by the stub (0 = not mapped).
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
std::vector<uint8_t> ELFEmitter::build_start_stub(size_t& stub_size_out,
                                                   size_t& call_patch_offset_out) {
    std::vector<uint8_t> stub;

    const uint32_t vm_mem = static_cast<uint32_t>(vm_memory_size_);
    const uint32_t arena = static_cast<uint32_t>(native_arena_size_);

    // sub rsp, 1104  (REX.W + 81 /5 + id) = 7 bytes
    // 48 81 EC 50 04 00 00
    uint8_t sub_reg1[] = {0x48, 0x81, 0xEC, 0x50, 0x04, 0x00, 0x00};
    stub.insert(stub.end(), sub_reg1, sub_reg1 + sizeof(sub_reg1));

    // sub rsp, vm_memory_size (defaults to 64KB)
    uint8_t sub_reg2[] = {0x48, 0x81, 0xEC,
        static_cast<uint8_t>(vm_mem & 0xFF),
        static_cast<uint8_t>((vm_mem >> 8) & 0xFF),
        static_cast<uint8_t>((vm_mem >> 16) & 0xFF),
        static_cast<uint8_t>((vm_mem >> 24) & 0xFF)};
    stub.insert(stub.end(), sub_reg2, sub_reg2 + sizeof(sub_reg2));

    // mov rsi, rsp  (REX.W + 89 /r) = 3 bytes
    // 48 89 E6
    uint8_t mov_rsi_rsp[] = {0x48, 0x89, 0xE6};
    stub.insert(stub.end(), mov_rsi_rsp, mov_rsi_rsp + sizeof(mov_rsi_rsp));

    // mov rdi, rsp  (REX.W + 89 /r) = 3 bytes
    // 48 89 E7
    uint8_t mov_rdi_rsp[] = {0x48, 0x89, 0xE7};
    stub.insert(stub.end(), mov_rdi_rsp, mov_rdi_rsp + sizeof(mov_rdi_rsp));

    // add rdi, vm_memory_size (REX.W + 81 /0 + id) = 7 bytes
    uint8_t add_rdi[] = {0x48, 0x81, 0xC7,
        static_cast<uint8_t>(vm_mem & 0xFF),
        static_cast<uint8_t>((vm_mem >> 8) & 0xFF),
        static_cast<uint8_t>((vm_mem >> 16) & 0xFF),
        static_cast<uint8_t>((vm_mem >> 24) & 0xFF)};
    stub.insert(stub.end(), add_rdi, add_rdi + sizeof(add_rdi));

    // --- mmap a native heap arena (x86-64: SYS_mmap = 9) ---
    // (RSI holds the VM memory base — push it around the call)
    // push rsi                   56
    // xor edi, edi               31 FF
    // mov esi, native_arena_size (defaults to 0x100000 = 1 MiB)
    // mov edx, 3                 BA 03 00 00 00
    // mov r10d, 0x22             41 BA 22 00 00 00
    // mov r8, -1                 49 C7 C0 FF FF FF FF
    // xor r9d, r9d               45 31 C9
    // mov eax, 9                 B8 09 00 00 00
    // syscall                    0F 05
    // pop rsi                    5E
    // mov [rsi+0x1FF8], rax      48 89 86 F8 1F 00 00
    stub.push_back(0x56);                       // push rsi
    uint8_t xor_edi_edi[] = {0x31, 0xFF};
    stub.insert(stub.end(), xor_edi_edi, xor_edi_edi + sizeof(xor_edi_edi));
    uint8_t mov_esi[] = {0xBE,
        static_cast<uint8_t>(arena & 0xFF),
        static_cast<uint8_t>((arena >> 8) & 0xFF),
        static_cast<uint8_t>((arena >> 16) & 0xFF),
        static_cast<uint8_t>((arena >> 24) & 0xFF)};
    stub.insert(stub.end(), mov_esi, mov_esi + sizeof(mov_esi));
    uint8_t mov_edx[] = {0xBA, 0x03, 0x00, 0x00, 0x00};
    stub.insert(stub.end(), mov_edx, mov_edx + sizeof(mov_edx));
    uint8_t mov_r10d[] = {0x41, 0xBA, 0x22, 0x00, 0x00, 0x00};
    stub.insert(stub.end(), mov_r10d, mov_r10d + sizeof(mov_r10d));
    uint8_t mov_r8_m1[] = {0x49, 0xC7, 0xC0, 0xFF, 0xFF, 0xFF, 0xFF};
    stub.insert(stub.end(), mov_r8_m1, mov_r8_m1 + sizeof(mov_r8_m1));
    uint8_t xor_r9d[] = {0x45, 0x31, 0xC9};
    stub.insert(stub.end(), xor_r9d, xor_r9d + sizeof(xor_r9d));
    uint8_t mov_eax_9[] = {0xB8, 0x09, 0x00, 0x00, 0x00};
    stub.insert(stub.end(), mov_eax_9, mov_eax_9 + sizeof(mov_eax_9));
    uint8_t syscall_mmap[] = {0x0F, 0x05};
    stub.insert(stub.end(), syscall_mmap, syscall_mmap + sizeof(syscall_mmap));
    stub.push_back(0x5E);                       // pop rsi
    // mov [rsi+0x1FF8], rax        48 89 86 F8 1F 00 00
    uint8_t store_arena[] = {0x48, 0x89, 0x86, 0xF8, 0x1F, 0x00, 0x00};
    stub.insert(stub.end(), store_arena, store_arena + sizeof(store_arena));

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
    size_t rodata_size)
{
    // Build the _start stub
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
    write_phdr(elf, PF_R | PF_X, 0, BASE_ADDR, total_file_size, total_file_size);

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

    // Append the .comment provenance marker (readers also find it via
    // strings on section-less images).
    elf.insert(elf.end(), reinterpret_cast<const uint8_t*>(DEMI_COMMENT),
               reinterpret_cast<const uint8_t*>(DEMI_COMMENT) + std::strlen(DEMI_COMMENT) + 1);

    // If debug info requested, append ELF section headers with DWARF stubs
    if (include_debug_info) {
        add_debug_sections(elf, code_start, stub_size, compiled_code.size(), source_file, line_entries, rodata_size, std::strlen(DEMI_COMMENT) + 1);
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
    size_t rodata_size, size_t comment_size)
{
    auto push32 = [&](uint32_t v) { for(int i=0;i<4;i++) elf.push_back((v>>(i*8))&0xFF); };
    auto push64 = [&](uint64_t v) { for(int i=0;i<8;i++) elf.push_back((v>>(i*8))&0xFF); };

    // Section name strings
    const uint8_t shstr_data[] = {
        0, '.','t','e','x','t',0,
        '.','s','h','s','t','r','t','a','b',0,
        '.','s','y','m','t','a','b',0,
        '.','s','t','r','t','a','b',0,
        '.','d','e','b','u','g','_','i','n','f','o',0,
        '.','d','e','b','u','g','_','l','i','n','e',0,
        '.','d','e','b','u','g','_','a','b','b','r','e','v',0,
        '.','d','e','b','u','g','_','s','t','r',0,
        '.','r','o','d','a','t','a',0,
        '.','c','o','m','m','e','n','t',0,
    };
    std::string shstr(reinterpret_cast<const char*>(shstr_data), sizeof(shstr_data));
    uint32_t name_null=0, name_text=1, name_shstrtab=7, name_symtab=18, name_strtab=26;
    uint32_t name_debug_info=34, name_debug_line=46, name_debug_abbrev=58, name_debug_str=72;
    uint32_t name_rodata=82, name_comment=90;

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

    // Build minimal .strtab + .symtab so GDB can resolve "_start" by name
    std::string sym_name = "_start";
    std::vector<uint8_t> strtab = {0};
    strtab.insert(strtab.end(), sym_name.begin(), sym_name.end());
    strtab.push_back(0);

    std::vector<uint8_t> symtab;
    auto push32s = [&](uint32_t v) { for(int i=0;i<4;i++) symtab.push_back((v>>(i*8))&0xFF); };
    auto push64s = [&](uint64_t v) { for(int i=0;i<8;i++) symtab.push_back((v>>(i*8))&0xFF); };
    for(int i=0;i<24;i++) symtab.push_back(0);  // NULL entry
    push32s(1);                                   // st_name = 1 ("_start")
    symtab.push_back(0x12);                      // STB_GLOBAL | STT_FUNC
    symtab.push_back(0);
    symtab.push_back(1); symtab.push_back(0);    // st_shndx = 1
    push64s(BASE_ADDR + code_start + stub_size); // st_value (compiled code, past stub)
    push64s(text_size - stub_size);              // st_size (compiled code only)

    uint64_t symtab_off = elf.size(); elf.insert(elf.end(), symtab.begin(), symtab.end());
    uint64_t strtab_off = elf.size(); elf.insert(elf.end(), strtab.begin(), strtab.end());

    // .rodata and .comment: the string pool + provenance marker appended
    // after the code. compiled_code = [text][rodata], so the pool starts at
    // code_start + stub + (code_size - rodata_size) and .comment follows
    // the whole code blob. Sizes are 0 for .asm images (no pool).
    uint64_t rodata_off = code_start + stub_size + (code_size - rodata_size);
    uint64_t comment_off = code_start + stub_size + code_size;
    uint8_t shnum = 11;  // NULL + .text + .shstrtab + .symtab + .strtab + 4 DWARF + .rodata + .comment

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
    uint32_t total = 84 + stub.size() + compiled_code.size();
    w32_ph(16, total); w32_ph(20, total);
    // p_flags=RWX(7), p_align=0x1000
    w32_ph(24, 7); w32_ph(28, 0x1000);
    
    // Stub + compiled code
    elf.insert(elf.end(), stub.begin(), stub.end());
    elf.insert(elf.end(), compiled_code.begin(), compiled_code.end());
    
    return elf;
}

} // namespace CodeGen
