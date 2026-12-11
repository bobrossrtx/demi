#include "native_compiler.hpp"
#include "ir_generator.hpp"
#include "library_manager.hpp"
#include "../diagnostics.hpp"
#include "../../config.hpp"
#include "../../codegen/disa_compiler.hpp"
#include "../../codegen/elf_emitter.hpp"
#include "../../assembler/demi_assembler.hpp"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <optional>
#include <iostream>
#include <fstream>

namespace DemiLanguage {

namespace {

// ---------------------------------------------------------------------------
// Extern library blob builder
//
// Assembles stdlib/src/stdlib.asm with the DASM x86-64 backend into a
// relocatable ELF64 object, lays its PROGBITS sections out contiguously,
// applies the object's R_X86_64_PC32 relocations against the blob-internal
// offsets, and returns the finished blob plus {extern id → blob offset} for
// every symbol the .dem program declared. PC32-only relocations mean the
// blob needs no knowledge of its final virtual address.
// ---------------------------------------------------------------------------

struct ExternLibrary {
    std::vector<uint8_t> blob;
    std::unordered_map<uint64_t, uint64_t> symbol_offsets;
    // PC32 sites (blob offsets) referencing undefined external symbols;
    // the executable's dynamic-linker PLT resolves these at load time.
    std::vector<std::pair<uint64_t, std::string>> undefined_relocs;
};

uint16_t rd16(const std::vector<uint8_t>& b, size_t off) {
    return static_cast<uint16_t>(b[off] | (b[off + 1] << 8));
}
uint32_t rd32(const std::vector<uint8_t>& b, size_t off) {
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) v |= static_cast<uint32_t>(b[off + i]) << (i * 8);
    return v;
}
uint64_t rd64(const std::vector<uint8_t>& b, size_t off) {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v |= static_cast<uint64_t>(b[off + i]) << (i * 8);
    return v;
}

// Locate a library's root DASM source: DEMI_STDLIB_SRC overrides (single-
// library dev setups), then the library's installed/development root via
// library.conf (root/src/stdlib.asm), then legacy dev-tree paths.
std::string find_library_source(const std::string& library) {
    if (const char* env = std::getenv("DEMI_STDLIB_SRC")) return env;
    auto manifest = find_library(library);
    if (manifest) {
        std::filesystem::path p = std::filesystem::path(manifest->root) / "src" / "stdlib.asm";
        std::ifstream f(p);
        if (f.good()) return p.string();
    }
    for (const char* p : {"stdlib/src/stdlib.asm", "src/stdlib/src/stdlib.asm",
                          "/usr/local/share/demi/stdlib/src/stdlib.asm"}) {
        std::ifstream f(p);
        if (f.good()) return p;
    }
    return "";
}

std::optional<ExternLibrary> build_extern_library(
    const std::vector<std::string>& symbols_needed,
    const std::vector<std::string>& symbol_libraries) {
    // Bare shared-object bindings ([dynamic("libc.so.6")] etc.) dispatch
    // through dlopen at VM load; the static blob linker cannot embed them —
    // a native build would need runtime dlopen stubs.
    for (const auto& l : symbol_libraries) {
        if (!l.empty() && (l.find('/') != std::string::npos ||
                           l.find(".so") != std::string::npos)) {
            std::cerr << "Error: extern bound to bare shared object '" << l
                      << "' — not supported in native compilation yet "
                      << "(VM mode only)" << std::endl;
            return std::nullopt;
        }
    }
    // One blob per involved library, laid out sequentially: each library's
    // sections are contiguous, its PC32 relocations resolve blob-internally,
    // and its symbols index into its own segment. Cross-library references
    // do not exist (each library is self-contained).
    ExternLibrary lib;
    std::vector<std::string> involved;
    for (const auto& l : symbol_libraries) {
        if (l.empty()) continue;
        if (std::find(involved.begin(), involved.end(), l) == involved.end())
            involved.push_back(l);
    }
    if (involved.empty()) involved.push_back("stdlib");
    std::string src = find_library_source(involved[0]);
    if (src.empty()) {
        DemiLanguage::DiagnosticEngine::instance().error(
            DemiLanguage::DiagnosticCode::LIB_NOT_FOUND,
            "native source for library '" + involved[0] + "' not found "
            "(install it with `make install-stdlib` or set DEMI_STDLIB_SRC)");
        return std::nullopt;
    }

    Assembler::DemiAssembler assembler;
    assembler.set_target(AssemblyTarget::X86Elf64);
    // Assemble in object mode regardless of the outer compile/shared flags —
    // DemiAssembler keys its executable-emission off these globals.
    bool saved_compile_only = Config::compile_only;
    bool saved_shared = Config::shared_library;
    Config::compile_only = false;
    Config::shared_library = false;
    auto obj = assembler.assemble_file(src);
    Config::compile_only = saved_compile_only;
    Config::shared_library = saved_shared;
    if (std::getenv("DEMI_DUMP_BLOB_OBJ")) {
        std::ofstream dump("/tmp/opencode/blob_obj.o", std::ios::binary);
        dump.write(reinterpret_cast<const char*>(obj.data()),
                   static_cast<std::streamsize>(obj.size()));
    }
    if (assembler.has_errors()) {
        DemiLanguage::DiagnosticEngine::instance().error(
            DemiLanguage::DiagnosticCode::NAT_ASM_FAILED,
            "library assembly failed");
        for (const auto& e : assembler.get_errors()) {
            DemiLanguage::DiagnosticEngine::instance().attach_detail(e);
        }
        return std::nullopt;
    }

    // --- ELF64 object parse ---
    if (obj.size() < 64 || std::memcmp(obj.data(), "\x7f" "ELF", 4) != 0 ||
        obj[4] != 2 /* ELFCLASS64 */) {
        DemiLanguage::DiagnosticEngine::instance().error(
            DemiLanguage::DiagnosticCode::NAT_OBJECT_MALFORMED,
            "assembled library object is not a valid ELF64 image");
        return std::nullopt;
    }
    uint64_t shoff = rd64(obj, 0x28);
    uint16_t shentsize = rd16(obj, 0x3A);
    uint16_t shnum = rd16(obj, 0x3C);
    uint16_t shstrndx = rd16(obj, 0x3E);

    struct Section { uint32_t type; uint64_t offset; uint64_t size; uint32_t link; uint32_t info; uint64_t entsize; uint32_t name_off; std::string name; };
    std::vector<Section> sections(shnum);
    for (uint16_t i = 0; i < shnum; ++i) {
        size_t sh = shoff + static_cast<size_t>(i) * shentsize;
        sections[i].type = rd32(obj, sh + 4);
        sections[i].offset = rd64(obj, sh + 24);
        sections[i].size = rd64(obj, sh + 32);
        sections[i].link = rd32(obj, sh + 40);
        sections[i].info = rd32(obj, sh + 44);
        sections[i].entsize = rd64(obj, sh + 56);
        sections[i].name_off = rd32(obj, sh);
    }
    auto read_str = [&](const Section& strtab, uint32_t name_off) {
        std::string s;
        size_t p = strtab.offset + name_off;
        size_t end = strtab.offset + strtab.size;
        while (p < end && p < obj.size() && obj[p]) s += static_cast<char>(obj[p++]);
        return s;
    };
    const Section& shstrtab = sections[shstrndx];
    for (auto& s : sections) s.name = read_str(shstrtab, s.name_off);

    auto find_section = [&](const std::string& n) -> const Section* {
        for (const auto& s : sections) if (s.name == n) return &s;
        return nullptr;
    };

    const Section* symtab = find_section(".symtab");
    if (!symtab || symtab->entsize == 0) {
        DemiLanguage::DiagnosticEngine::instance().error(
            DemiLanguage::DiagnosticCode::NAT_OBJECT_MALFORMED,
            "assembled library object has no symbol table");
        return std::nullopt;
    }
    const Section& strsec = sections[symtab->link];

    struct Sym { uint64_t value; uint16_t shndx; uint8_t type; std::string name; };
    std::vector<Sym> syms(symtab->size / symtab->entsize);
    for (size_t i = 0; i < syms.size(); ++i) {
        size_t sp = symtab->offset + i * symtab->entsize;
        syms[i].value = rd64(obj, sp + 8);
        syms[i].shndx = rd16(obj, sp + 6);
        syms[i].type = obj[sp + 4];
        uint32_t name_off = rd32(obj, sp);
        syms[i].name = name_off ? read_str(strsec, name_off) : "";
    }

    // --- Blob layout: loadable sections in section order, 16-byte aligned ---
    // Metadata tables (.symtab, .strtab, .shstrtab, .rela*) are skipped.
    // .bss (NOBITS) is included as zero space: DASM puts library scratch
    // (gfx_font_reg, stdlib_numbuf) there, and code references it, so
    // symbols and relocations must resolve against it.
    struct BlobPart { uint16_t sec_idx; uint64_t blob_off; };
    std::vector<BlobPart> parts;
    uint64_t blob_size = 0;
    for (uint16_t i = 1; i < sections.size(); ++i) {
        const Section& s = sections[i];
        bool is_meta = s.name.rfind(".rela", 0) == 0 || s.name == ".symtab" ||
                       s.name == ".strtab" || s.name == ".shstrtab";
        if (is_meta) continue;
        if (s.type == 8 /* NOBITS */) {
            if (s.size == 0) continue;
            uint64_t aligned = (blob_size + 15) & ~uint64_t{15};
            parts.push_back({i, aligned});
            blob_size = aligned + s.size;   // zero space, nothing to copy
            continue;
        }
        if (s.type != 1 /* PROGBITS */ || s.size == 0)
            continue;
        uint64_t aligned = (blob_size + 15) & ~uint64_t{15};
        parts.push_back({i, aligned});
        // RESB reservations may extend past sh_size (the DASM writer doesn't
        // grow the section for them) — pad each part so symbol scratch
        // space like stdlib_numbuf stays in-bounds.
        blob_size = aligned + s.size + 256;
    }
    std::unordered_map<uint16_t, uint64_t> sec_base;
    for (const auto& p : parts) sec_base[p.sec_idx] = p.blob_off;
    auto section_blob_base = [&](uint16_t shndx) -> std::optional<uint64_t> {
        auto it = sec_base.find(shndx);
        return it == sec_base.end() ? std::nullopt : std::optional<uint64_t>(it->second);
    };

    lib.blob.assign(static_cast<size_t>(blob_size), 0);
    for (const auto& p : parts) {
        const Section& s = sections[p.sec_idx];
        // NOBITS (.bss) has no file content — the reservation stays
        // zero (copying from s.offset=0 would embed the object's ELF
        // header into the runtime scratch space).
        if (s.type == 8 /* NOBITS */) continue;
        std::memcpy(lib.blob.data() + p.blob_off, obj.data() + s.offset, s.size);
    }

    // --- Apply R_X86_64_PC32 relocations (S + A - P, blob-internal) ---
    // Each RELA section's sh_info names the section it patches; that
    // section's blob offset is the site base P.
    for (const auto& rela_sec : sections) {
        if (rela_sec.type != 4 /* RELA */) continue;
        uint16_t target_idx = rela_sec.info;
        auto target_base = section_blob_base(target_idx);
        if (!target_base) continue; // RELA against an unloaded section
        size_t count = rela_sec.size / 24;
        for (size_t i = 0; i < count; ++i) {
            size_t rp = rela_sec.offset + i * 24;
            uint64_t r_offset = rd64(obj, rp);
            uint64_t r_info = rd64(obj, rp + 8);
            int64_t r_addend = static_cast<int64_t>(rd64(obj, rp + 16));
            uint32_t rtype = static_cast<uint32_t>(r_info & 0xFFFFFFFF);
            uint32_t rsym = static_cast<uint32_t>(r_info >> 32);
            if (rtype != 2 /* R_X86_64_PC32 */ && rtype != 4 /* R_X86_64_PLT32 */) {
                DemiLanguage::DiagnosticEngine::instance().error(
                    DemiLanguage::DiagnosticCode::NAT_RELOC_UNSUPPORTED,
                    "unsupported relocation type " + std::to_string(rtype) +
                    " in library object (only PC32/PLT32 supported)");
                return std::nullopt;
            }
            const Sym& s = syms[rsym];
            auto s_base = s.shndx < sections.size() ? section_blob_base(s.shndx) : std::nullopt;
            if (!s_base) {
                // Undefined symbol (e.g. dlopen/dlsym for the X11 window
                // bindings): leave the site untouched and record it — the
                // final executable link resolves it through the PLT.
                if (s.shndx == 0 && !s.name.empty()) {
                    lib.undefined_relocs.push_back({*target_base + r_offset, s.name});
                    continue;
                }
                DemiLanguage::DiagnosticEngine::instance().error(
                    DemiLanguage::DiagnosticCode::NAT_OBJECT_MALFORMED,
                    "library relocation against unloaded section " +
                    std::to_string(s.shndx));
                return std::nullopt;
            }
            uint64_t site = *target_base + r_offset;
            int32_t value = static_cast<int32_t>(
                static_cast<int64_t>(*s_base) + static_cast<int64_t>(s.value) +
                r_addend - static_cast<int64_t>(site));
            if (std::getenv("DABI reloc_DEBUG")) {}
            if (std::getenv("DEMI_LINK_DEBUG") && s.name.rfind("gfx_win", 0) == 0)
                std::cerr << "[blob-reloc] " << s.name << " s_base=" << *s_base
                          << " s.value=" << s.value << " addend=" << r_addend
                          << " site=" << site << " value=" << value << std::endl;
            for (int b = 0; b < 4; ++b) {
                lib.blob[site + b] = static_cast<uint8_t>((static_cast<uint32_t>(value) >> (b * 8)) & 0xFF);
            }
        }
    }

    // --- Extern symbol offsets ---
    for (size_t idx = 0; idx < symbols_needed.size(); ++idx) {
        const std::string& name = symbols_needed[idx];
        if (name.empty()) continue; // compiler intrinsic — no library symbol
        bool found = false;
        for (const auto& s : syms) {
            if (s.name != name || s.shndx == 0 /* UND */) continue;
            auto base = section_blob_base(s.shndx);
            if (!base) continue;
            lib.symbol_offsets[idx] = *base + s.value;
            found = true;
            break;
        }
        if (!found) {
            DemiLanguage::DiagnosticEngine::instance().error(
                DemiLanguage::DiagnosticCode::LIB_SYMBOL_MISSING,
                "extern symbol '" + name + "' not found in the library");
            return std::nullopt;
        }
    }

    if (std::getenv("DEMI_LINK_DEBUG"))
        std::cerr << "[blob] size=" << lib.blob.size() << " layout: text=0 data="
                  << ([&]{ for (auto& p : parts) if (p.sec_idx == 2) return p.blob_off; return (uint64_t)0; })()
                  << " bss=" << ([&]{ for (auto& p : parts) if (p.sec_idx == 4) return p.blob_off; return (uint64_t)0; })()
                  << std::endl;
    return lib;
}

} // namespace

bool compile_dem_to_native(const std::string& source_path,
                           const std::string& output_path,
                           const CodegenResult& result,
                           bool include_debug_info) {
    // Compile Demi bytecode → native x86-64. The string pool (.rodata) is
    // appended inside compile_program so LEA_RODATA RIP-relative targets
    // resolve against code_end. A bytecode→line map isn't available in the
    // .dem pipeline (the IR generator doesn't track one), so DWARF line
    // info is stub-only; section headers (.text/.rodata/.comment) still emit.
    CodeGen::DISAToX86Compiler compiler;
    if (!result.extern_symbols.empty()) {
        auto lib = build_extern_library(result.extern_symbols, result.extern_libraries);
        if (!lib) {
            DemiLanguage::DiagnosticEngine::instance().flush();
            return false;
        }
        compiler.set_extern_library(std::move(lib->blob), std::move(lib->symbol_offsets),
                                    std::move(lib->undefined_relocs));
    }
    auto native_code = compiler.compile_program(result.bytecode, 0,
        include_debug_info ? &result.line_map : nullptr, true, &result.rodata);

    auto& diag = DemiLanguage::DiagnosticEngine::instance();
    if (native_code.empty()) {
        DemiLanguage::DiagnosticEngine::instance().error(
            DemiLanguage::DiagnosticCode::NAT_NO_TARGET,
            "native compilation produced no code");
        return false;
    }

    std::cout << "Compiled to " << native_code.size() << " bytes of native x86-64 code" << std::endl;

    // Generate ELF executable — rodata_size = the string pool bytes the
    // compiler appended after the code (0 when none).
    CodeGen::ELFEmitter elf_emitter;
    elf_emitter.set_vm_memory_size(Config::memory_size);
    size_t rodata_size = compiler.rodata_used() ? result.rodata.size() : 0;

    // D3: per-function symbols — .dem function labels (bytecode offsets)
    // mapped to native offsets by the compiler.
    std::vector<std::pair<uint64_t, std::string>> function_symbols;
    if (include_debug_info) {
        for (const auto& [bc_pos, nat_off] : compiler.function_native_entries()) {
            for (const auto& [name, off] : result.symbol_offsets) {
                if (off == bc_pos) {
                    function_symbols.push_back({nat_off, name});
                    break;
                }
            }
        }
    }

    auto elf_data = elf_emitter.generate_executable(native_code, "_start", include_debug_info, source_path,
        include_debug_info ? &compiler.get_line_entries() : nullptr, rodata_size,
        compiler.undefined_sites(),
        include_debug_info ? &function_symbols : nullptr);

    std::cout << "ELF image: " << elf_data.size() << " bytes" << std::endl;

    // G9: with -g, write the split pair — the executable (stripped, with a
    // .gnu_debuglink naming the companion) plus `<out>.debug` carrying the
    // symtab + DWARF + section headers. Code bytes are identical.
    if (include_debug_info) {
        const std::string debug_path = output_path + ".debug";
        const std::string debug_name =
            std::filesystem::path(output_path).filename().string() + ".debug";
        const std::vector<uint8_t> debug_image = elf_data;
        elf_data = elf_emitter.build_stripped_with_debuglink(debug_image, debug_name);
        if (!elf_emitter.write_to_file(debug_image, debug_path)) {
            diag.error(DemiLanguage::DiagnosticCode::CLI_INVALID_VALUE,
                       "failed to write ELF file: " + debug_path);
            diag.flush();
            return false;
        }
        std::cout << "Debug info: " << debug_path << std::endl;
    }

    // Write to file, then make executable
    if (elf_emitter.write_to_file(elf_data, output_path)) {
        std::string cmd = "chmod +x " + output_path;
        if (std::system(cmd.c_str()) != 0) {
            diag.warning(DemiLanguage::DiagnosticCode::CLI_INVALID_VALUE,
                         "could not chmod +x " + output_path);
        }
        std::cout << "Successfully compiled to: " << output_path << std::endl;
        std::string run_path = output_path;
        if (run_path.substr(0, 2) != "./" && run_path.find('/') == std::string::npos) {
            run_path = "./" + run_path;
        }
        std::cout << "Run with: " << run_path << std::endl;
        diag.flush();
        return true;
    }

    diag.error(DemiLanguage::DiagnosticCode::CLI_INVALID_VALUE,
               "failed to write ELF file: " + output_path);
    diag.flush();
    return false;
}

} // namespace DemiLanguage
