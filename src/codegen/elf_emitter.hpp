#pragma once
#include <vector>
#include <cstdint>
#include <string>

namespace CodeGen {

// Generates ELF64 executable binaries from compiled x86-64 machine code.
// Produces standalone Linux ELF executables with a _start stub that
// sets up the VM register file and memory, calls the compiled code, and exits.
class ELFEmitter {
public:
    ELFEmitter() = default;

    // VM memory size baked into the _start stub (VM low memory region).
    // The native backend also maps a separate native heap arena; its size
    // is set independently below.
    void set_vm_memory_size(uint64_t bytes) { vm_memory_size_ = bytes; }

    // Native heap arena size (mmap'd by the _start stub; heap_ptr_-style
    // allocations from compiled code live here).
    void set_native_arena_size(uint64_t bytes) { native_arena_size_ = bytes; }

    // Generate a complete ELF64 executable binary
    // compiled_code: native x86-64 machine code (from DISAToX86Compiler)
    // entry_name: entry point symbol name (default: _start)
    // rodata_size: bytes appended after the code belonging to .rodata
    // function_symbols: optional per-function symbols as (native offset
    //   within compiled_code, name), emitted as FUNC symbols into .symtab
    //   when debug info is requested (D3)
    // Returns the complete ELF binary data ready to write to a file
    std::vector<uint8_t> generate_executable(
        const std::vector<uint8_t>& compiled_code,
        const std::string& entry_name = "_start",
        bool include_debug_info = false,
        const std::string& source_file = "",
        const std::vector<std::pair<uint64_t, uint32_t>>* line_entries = nullptr,
        size_t rodata_size = 0,
        const std::vector<std::pair<uint64_t, std::string>>& undefined_sites = {},
        const std::vector<std::pair<uint64_t, std::string>>* function_symbols = nullptr);

    // G9: stripped companion of a -g image. Removes .symtab, its .strtab,
    // and the .debug_* sections; keeps .text/.rodata/.comment/.shstrtab and
    // any dynamic-linking tail intact; appends a .gnu_debuglink section
    // naming `debug_filename` whose payload carries the CRC32 of the debug
    // image (objcopy convention) so `gdb ./out` auto-loads ./out.debug.
    std::vector<uint8_t> build_stripped_with_debuglink(
        const std::vector<uint8_t>& debug_elf,
        const std::string& debug_filename);

    // Write the generated ELF to a file
    bool write_to_file(const std::vector<uint8_t>& elf_data,
                       const std::string& output_path);

    // Generate ELF32 executable (for 32-bit compiled code)
    std::vector<uint8_t> generate_executable_32(
        const std::vector<uint8_t>& compiled_code,
        const std::string& entry_name = "_start");

private:
    // VM memory (low region) and native heap arena sizes for the _start stub
    uint64_t vm_memory_size_ = 64ULL * 1024;          // 64KB VM low memory
    uint64_t native_arena_size_ = 1024ULL * 1024;     // 1MB native heap arena

    // Crash-handler blob area (handler code + messages + rt_sigreturn
    // trampoline) built by build_start_stub; generate_executable appends it
    // after the compiled code. Never executed during normal operation.
    std::vector<uint8_t> crash_blob_area_;

    // Size of the compiled code, set by generate_executable before
    // build_start_stub so the crash-handler vaddrs account for the code
    // sitting between the stub and the blob area.
    uint64_t compiled_code_size_ = 0;

    // Build the _start runtime stub that sets up VM state and calls compiled code
    // Returns the stub machine code bytes
    // stub_size_out: receives the stub size in bytes
    // call_offset_out: receives the offset within the stub where the CALL instruction
    //   operand (4 bytes) should be written
    std::vector<uint8_t> build_start_stub(size_t& stub_size_out,
                                          size_t& call_patch_offset_out);

    // ELF64 structure helpers
    void write_ehdr(std::vector<uint8_t>& buf, uint64_t entry, uint64_t phoff);
    void write_phdr(std::vector<uint8_t>& buf, uint32_t flags,
                    uint64_t offset, uint64_t vaddr,
                    uint64_t filesz, uint64_t memsz);

    // Add ELF section headers with DWARF debug info stubs
    void add_debug_sections(std::vector<uint8_t>& elf,
        uint64_t code_start, size_t stub_size, size_t code_size,
        const std::string& source_file,
        const std::vector<std::pair<uint64_t, uint32_t>>* line_entries,
        size_t rodata_size, size_t comment_size,
        const std::vector<std::pair<uint64_t, std::string>>* function_symbols = nullptr);
};

} // namespace CodeGen
