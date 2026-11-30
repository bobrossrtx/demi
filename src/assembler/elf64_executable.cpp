// ELF64 executable converter — converts relocatable .o to standalone executable

#include "elf32_executable.hpp"   // reuse IRProgram
#include "dwarf_emitter.hpp"
#include <cstring>
#include <unordered_map>
#include <algorithm>

namespace Assembler {

static void w64(std::vector<uint8_t>& v, size_t off, uint64_t val) {
    for (int i = 0; i < 8; i++) v[off + i] = static_cast<uint8_t>((val >> (i * 8)) & 0xFF);
}
static void w32(std::vector<uint8_t>& v, size_t off, uint32_t val) {
    for (int i = 0; i < 4; i++) v[off + i] = static_cast<uint8_t>((val >> (i * 8)) & 0xFF);
}
static void w16(std::vector<uint8_t>& v, size_t off, uint16_t val) {
    v[off] = static_cast<uint8_t>(val & 0xFF);
    v[off+1] = static_cast<uint8_t>((val >> 8) & 0xFF);
}
static uint64_t r64(const std::vector<uint8_t>& v, size_t off) {
    uint64_t r = 0;
    for (int i = 0; i < 8; i++) r |= static_cast<uint64_t>(v[off + i]) << (i * 8);
    return r;
}
static uint32_t r32(const std::vector<uint8_t>& v, size_t off) {
    uint32_t r = 0;
    for (int i = 0; i < 4; i++) r |= static_cast<uint32_t>(v[off + i]) << (i * 8);
    return r;
}
static uint16_t r16(const std::vector<uint8_t>& v, size_t off) {
    return (uint16_t)v[off] | ((uint16_t)v[off+1] << 8);
}
static uint64_t align_up(uint64_t addr, uint64_t a) { return (addr + a - 1) & ~(a - 1); }

// Build a loadable, dlopen-able ET_DYN shared object from the relocatable
// object produced by the x86 backend. Layout is computed sequentially with
// one bookkeeping pass so every vaddr/offset pair is written exactly once:
//
//   [0 .. seg0)            RX: EHDR+PHDRs, pad, .text, pad, .rodata
//   [seg0 .. seg1)         RW: .data, dynsym, dynstr, .hash, .dynamic
//   [shdr ..)              section headers (not in any segment)
//
// DT_SYMTAB/STRTAB/HASH point into the RW segment; symbols whose section is
// Text resolve to text_vaddr + offset (load-bias-relative st_value, so
// dlsym returns usable pointers after the loader slides the image).
static std::vector<uint8_t> make_elf64_shared(const IRProgram& program,
                                              const std::vector<uint8_t>& text_sec,
                                              const std::vector<uint8_t>& data_sec,
                                              const std::vector<uint8_t>& rodata_sec) {
    auto push16 = [](std::vector<uint8_t>& v, uint16_t val) {
        v.push_back(static_cast<uint8_t>(val & 0xFF));
        v.push_back(static_cast<uint8_t>((val >> 8) & 0xFF));
    };
    auto push32v = [](std::vector<uint8_t>& v, uint32_t val) {
        for (int i = 0; i < 4; i++) v.push_back(static_cast<uint8_t>((val >> (i * 8)) & 0xFF));
    };
    auto push64v = [](std::vector<uint8_t>& v, uint64_t val) {
        for (int i = 0; i < 8; i++) v.push_back(static_cast<uint8_t>((val >> (i * 8)) & 0xFF));
    };
    auto app_str = [](std::vector<uint8_t>& t, const std::string& s) -> uint32_t {
        uint32_t pos = static_cast<uint32_t>(t.size());
        t.insert(t.end(), s.begin(), s.end());
        t.push_back(0);
        return pos;
    };
    const auto page_up = [](uint64_t v) { return align_up(v, 0x1000); };

    // ── dynamic symbol/string tables from global defined symbols ──
    // .text symbols resolve directly (their offsets are the text-section
    // positions and the RX segment maps them 1:1). Data symbols' offsets
    // are file positions in the data section — the dynsym entry needs
    // data_vaddr + (offset - data_off), which is only known after the
    // layout; data symbols are collected and emitted post-layout.
    std::vector<uint8_t> dynstr{0};
    std::vector<uint8_t> dynsym;  // starts with the null symbol
    dynsym.insert(dynsym.end(), 24, 0);
    // Data symbols' dynsym entries: st_value patched after the layout
    // (their raw offsets are file positions; the RW segment's vaddr is
    // offset by the segment alignment).
    struct DynsymPatch { size_t st_value_off; uint64_t raw_offset; };
    std::vector<DynsymPatch> data_sym_patches;
    for (const auto& sym : program.symbols) {
        if (!sym.defined || sym.binding != IRSymbolBinding::Global) continue;
        uint16_t shn = 1;  // only .text symbols are exported (stdlib is pure code)
        uint32_t nm = app_str(dynstr, sym.name);
        push32v(dynsym, nm);
        dynsym.push_back(static_cast<uint8_t>((1 << 4) | (sym.is_function ? 2 : 1)));
        dynsym.push_back(0);  // st_other
        push16(dynsym, shn);
        // st_value position within dynsym: nm(4) + info(1) + other(1) + shn(2)
        size_t st_value_off = dynsym.size();
        push64v(dynsym, sym.offset);  // section-relative value; loader adds bias
        push64v(dynsym, sym.size);
        // A data symbol's offset is past the text/rodata sections; a text
        // symbol's offset is within the text section. Distinguish by the
        // offset vs the (upcoming) layout — record every symbol and patch
        // the data ones after data_off is known. is_function distinguishes:
        // data symbols are objects, text symbols are functions.
        if (!sym.is_function) {
            data_sym_patches.push_back({st_value_off, sym.offset});
        }
    }

    // ── SysV hash table (nbucket=1, linear chain) ──
    const uint32_t nsym = static_cast<uint32_t>(dynsym.size() / 24);
    std::vector<uint8_t> hash;
    auto h32 = [&](uint32_t v) {
        for (int i = 0; i < 4; i++) hash.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFF));
    };
    h32(1);
    h32(nsym);                       // nchain == nsym
    h32(nsym > 1 ? 1 : 0);           // bucket[0]: first real symbol
    for (uint32_t i = 0; i < nsym; i++) h32(i + 1 < nsym ? i + 1 : 0);

    // ── .dynamic ──
    std::vector<uint8_t> dyn;  // filled after vaddrs are known

    // ── .shstrtab ──
    std::vector<uint8_t> shstr{0};
    auto shname = [&](const std::string& n) { return app_str(shstr, n); };
    uint32_t nm_text   = shname(".text");
    uint32_t nm_rodata = shname(".rodata");
    uint32_t nm_data   = shname(".data");
    uint32_t nm_symtab = shname(".symtab");
    uint32_t nm_strtab = shname(".strtab");
    uint32_t nm_shstr  = shname(".shstrtab");
    uint32_t nm_dyn    = shname(".dynamic");
    uint32_t nm_dynsym = shname(".dynsym");
    uint32_t nm_dynstr = shname(".dynstr");
    uint32_t nm_hash   = shname(".hash");
    uint32_t nm_com    = shname(".comment");
    uint32_t nm_nstack = shname(".note.GNU-stack");
    std::vector<uint8_t> comment;
    const std::string com_str = "DASM x86-64 assembler (DemiEngine v1.0)";
    comment.insert(comment.end(), com_str.begin(), com_str.end());
    comment.push_back(0);

    // Regular symtab (debug-only, all defined symbols)
    std::vector<uint8_t> symtab;  symtab.insert(symtab.end(), 24, 0);
    std::vector<uint8_t> strtab{0};
    for (const auto& sym : program.symbols) {
        if (!sym.defined) continue;
        uint32_t nm = app_str(strtab, sym.name);
        push32v(symtab, nm);
        symtab.push_back(static_cast<uint8_t>(
            ((sym.binding == IRSymbolBinding::Global ? 1 : 0) << 4) | (sym.is_function ? 2 : 1)));
        symtab.push_back(0);
        push16(symtab, 1);  // .text section index
        push64v(symtab, sym.offset);
        push64v(symtab, sym.size);
    }

    // ── sequential layout ──
    const size_t EHDR = 64, PHDR = 56;
    const size_t NPH = 3;  // PT_LOAD RX, PT_LOAD RW, PT_DYNAMIC
    uint64_t off = 0;
    uint64_t ehdr_off = off;            off += EHDR + NPH * PHDR;
    uint64_t text_off = page_up(off);   off = text_off + text_sec.size();
    uint64_t ro_off = align_up(off, 8); off = ro_off + rodata_sec.size();
    // RX segment: [ehdr_vaddr .. rx_end_vaddr)
    uint64_t ehdr_vaddr = 0;            // bias-relative; loader slides
    uint64_t text_vaddr = text_off;     // file offset == vaddr pre-bias
    uint64_t ro_vaddr = ro_off;
    uint64_t rx_end = ro_off + rodata_sec.size();

    uint64_t rw_start = page_up(rx_end);
    uint64_t data_off = rw_start;               off = data_off + data_sec.size();
    uint64_t dsym_off = data_off + data_sec.size();  off += dynsym.size();
    uint64_t dstr_off = dsym_off + dynsym.size();    off += dynstr.size();
    uint64_t hash_off = dstr_off + dynstr.size();    off += hash.size();
    uint64_t dyn_off  = align_up(off, 8);            off += 7 * 16;  // 7 entries incl. DT_NULL
    uint64_t rw_end = off;

    // vaddrs: bias == file offset here (ET_DYN with p_vaddr == p_offset)
    uint64_t data_vaddr = data_off;
    uint64_t dsym_vaddr = dsym_off;
    uint64_t dstr_vaddr = dstr_off;
    uint64_t hash_vaddr = hash_off;
    uint64_t dyn_vaddr = dyn_off;

    // Data-symbol st_value correction: the raw offset is a position in the
    // output stream (past .text/.rodata); the RW segment maps the data
    // section at data_vaddr, so the VA = data_vaddr + (offset - data_off).
    // Text symbols need no correction (RX maps .text 1:1).
    for (const auto& dp : data_sym_patches) {
        if (dp.raw_offset >= data_off) {
            uint64_t va = data_vaddr + (dp.raw_offset - data_off);
            for (int i = 0; i < 8; i++) {
                dynsym[dp.st_value_off + i] =
                    static_cast<uint8_t>((va >> (8 * i)) & 0xFF);
            }
        }
    }

    // fill .dynamic now that vaddrs exist
    auto dentry = [&](uint64_t tag, uint64_t val) {
        push64v(dyn, tag);
        push64v(dyn, val);
    };
    dentry(6, dsym_vaddr);        // DT_SYMTAB
    dentry(5, dstr_vaddr);        // DT_STRTAB
    dentry(10, dynstr.size());    // DT_STRSZ
    dentry(11, 24);               // DT_SYMENT
    dentry(4, hash_vaddr);        // DT_HASH
    dentry(0x6FFFFFF9, 0);        // DT_RELACOUNT-ish no-op (harmless)
    dentry(0, 0);                 // DT_NULL
    (void)dyn_vaddr;

    // section headers after everything
    uint64_t shoff = align_up(off, 8);
    const uint16_t SHNUM = 13;  // null,text,rodata,data,symtab,strtab,shstrtab,dynamic,dynsym,dynstr,hash,comment,note.GNU-stack
    uint64_t shstr_off = 0;     // assigned during header emission

    // ── assemble the file ──
    // Section-header table is appended after all section bodies; its offset
    // is patched into e_shoff below (post-recompute).
    std::vector<uint8_t> elf;
    auto put = [&](uint64_t o, const void* p, size_t n) {
        std::memcpy(elf.data() + o, p, n);
    };
    auto putv = [&](uint64_t o, const std::vector<uint8_t>& v) {
        if (v.empty()) return;
        std::memcpy(elf.data() + o, v.data(), v.size());
    };

    // Reserve space: everything through the end of the RW segment; the
    // section bodies and header table extend it further below.
    elf.resize(rw_end, 0);

    // ELF header
    put(0, "\x7f"
           "ELF", 4);
    elf[4] = 2;  // ELF64
    elf[5] = 1;  // little-endian
    elf[6] = 1;  // EV_CURRENT
    w16(elf, 16, 3);   // ET_DYN
    w16(elf, 18, 62);  // EM_X86_64
    w32(elf, 20, 1);
    w64(elf, 24, 0);           // e_entry: library, no entry
    w64(elf, 32, ehdr_off + EHDR);  // e_phoff: right after the ELF header
    // e_shoff patched after section bodies land (see below)
    w32(elf, 48, 0);
    w16(elf, 52, EHDR);
    w16(elf, 54, PHDR);
    w16(elf, 56, NPH);
    w16(elf, 58, 64);
    w16(elf, 60, 64);
    // e_shnum / e_shstrndx patched below once section order is final

    // Program headers
    uint64_t ph = ehdr_off + EHDR;
    auto wph = [&](uint64_t o, uint32_t type, uint32_t flags, uint64_t poff,
                   uint64_t pvaddr, uint64_t pfilesz, uint64_t pmemsz) {
        w32(elf, o + 0, type);
        w32(elf, o + 4, flags);
        w64(elf, o + 8, poff);
        w64(elf, o + 16, pvaddr);
        w64(elf, o + 24, pvaddr);
        w64(elf, o + 32, pfilesz);
        w64(elf, o + 40, pmemsz);
        w64(elf, o + 48, 0x1000);
        (void)o;
    };
    wph(ph,                 1, 5, text_off, text_vaddr, rx_end - text_off, rx_end - text_vaddr);  // PT_LOAD RX
    wph(ph + PHDR,          1, 6, data_off, data_vaddr, rw_end - data_off, rw_end - data_vaddr);  // PT_LOAD RW
    wph(ph + 2 * PHDR,      2, 6, dyn_off,  dyn_vaddr,  dyn.size(),        dyn.size());           // PT_DYNAMIC

    // Section content
    putv(text_off, text_sec);
    putv(ro_off, rodata_sec);
    putv(data_off, data_sec);
    putv(dsym_off, dynsym);
    putv(dstr_off, dynstr);
    putv(hash_off, hash);
    putv(dyn_off, dyn);

    uint64_t symtab_off = rw_end;                 off = symtab_off + symtab.size();
    uint64_t strtab_off = off;                    off += strtab.size();
    shstr_off = off;                              off += shstr.size();
    uint64_t comment_off = off;                   off += comment.size();
    uint64_t nstack_off = off;                    // zero-size NOTE section
    elf.resize(nstack_off, 0);                    // room for all section bodies

    putv(symtab_off, symtab);
    putv(strtab_off, strtab);
    putv(shstr_off, shstr);
    putv(comment_off, comment);

    // Section headers go after every section body — recompute shoff against
    // the final size, then extend the file to hold the table.
    shoff = align_up(off, 8);
    elf.resize(shoff + SHNUM * 64, 0);
    uint64_t sh = shoff;
    auto wsh = [&](uint32_t name, uint32_t type, uint64_t flags, uint64_t addr,
                   uint64_t offset, uint64_t size, uint32_t link, uint32_t info,
                   uint64_t align, uint64_t entsize) {
        push32v(elf, name);
        push32v(elf, type);
        push64v(elf, flags);
        push64v(elf, addr);
        push64v(elf, offset);
        push64v(elf, size);
        push32v(elf, link);
        push32v(elf, info);
        push64v(elf, align);
        push64v(elf, entsize);
        (void)sh;
    };
    // advances the cursor via size; lambda writes at the current position
    uint64_t cur = sh;
    auto wsh_at = [&](uint32_t name, uint32_t type, uint64_t flags, uint64_t addr,
                      uint64_t offset, uint64_t size, uint32_t link, uint32_t info,
                      uint64_t align, uint64_t entsize) {
        std::vector<uint8_t> row;
        push32v(row, name);
        push32v(row, type);
        push64v(row, flags);
        push64v(row, addr);
        push64v(row, offset);
        push64v(row, size);
        push32v(row, link);
        push32v(row, info);
        push64v(row, align);
        push64v(row, entsize);
        putv(cur, row);
        cur += 64;
    };
    wsh_at(0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    wsh_at(nm_text,   1, 0x6, text_vaddr, text_off, text_sec.size(), 0, 0, 16, 0);
    wsh_at(nm_rodata, 1, 0x2, ro_vaddr,   ro_off,   rodata_sec.size(), 0, 0, 8, 0);
    wsh_at(nm_data,   1, 0x3, data_vaddr, data_off, data_sec.size(), 0, 0, 8, 0);
    wsh_at(nm_symtab, 2, 0, 0, symtab_off, symtab.size(), 5, 1, 8, 24);  // link=.strtab
    wsh_at(nm_strtab, 3, 0, 0, strtab_off, strtab.size(), 0, 0, 1, 0);
    wsh_at(nm_shstr,  3, 0, 0, shstr_off, shstr.size(), 0, 0, 1, 0);
    // Section indices: 0=null, 1=.text, 2=.rodata, 3=.data, 4=.symtab,
    // 5=.strtab, 6=.shstrtab, 7=.dynamic, 8=.dynsym, 9=.dynstr, 10=.hash
    wsh_at(nm_dyn,    6, 0x3, dyn_vaddr, dyn_off, dyn.size(), 9, 0, 8, 16);  // .dynamic, link=.dynstr
    wsh_at(nm_dynsym, 11, 0x2, dsym_vaddr, dsym_off, dynsym.size(), 9, 1, 8, 24);
    wsh_at(nm_dynstr, 3, 0x2, dstr_vaddr, dstr_off, dynstr.size(), 0, 0, 1, 0);
    wsh_at(nm_hash,   5, 0x2, hash_vaddr, hash_off, hash.size(), 8, 0, 8, 4);
    wsh_at(nm_com,    1, 0x30, 0, comment_off, comment.size(), 0, 0, 1, 0);
    wsh_at(nm_nstack, 7, 0, 0, nstack_off, 0, 0, 0, 1, 0);
    (void)wsh;
    (void)nm_com;
    (void)nm_nstack;

    // e_shnum = SHNUM (13), e_shstrndx = 6 (shstrtab position in the table:
    // null,text,rodata,data,symtab,strtab,shstrtab,dynamic,dynsym,dynstr,hash,comment,note)
    w64(elf, 40, shoff);       // e_shoff (computed after section bodies)
    w16(elf, 60, SHNUM);
    w16(elf, 62, 6);
    return elf;
}

std::vector<uint8_t> make_elf64_executable(
    const std::vector<uint8_t>& relocatable,
    const IRProgram& program,
    std::vector<std::string>& errors,
    const std::vector<LineEntry>* line_entries,
    const std::string& source_file,
    bool shared)
{
    const auto& rel = relocatable;  // alias for existing code

    if (rel.size() < 64) { errors.push_back("ELF too small"); return {}; }
    if (std::memcmp(rel.data(), "\x7f""ELF", 4) != 0) { errors.push_back("not ELF"); return {}; }
    if (rel[4] != 2) { errors.push_back("not ELF64"); return {}; }

    // Shared-object output takes the dedicated sequential ET_DYN builder —
    // dlopen-able layout with correct DT_* vaddrs.
    if (shared) {
        // Extract the .text/.data/.rodata sections from the relocatable .o
        uint64_t shoff = r64(rel, 40);
        uint16_t shnum = r16(rel, 60);
        uint16_t shstrndx = r16(rel, 62);
        uint64_t shstr_off = r64(rel, shoff + shstrndx * 64 + 24);
        uint64_t text_o = 0, text_s = 0, data_o = 0, data_s = 0, ro_o = 0, ro_s = 0;
        for (uint16_t i = 0; i < shnum; i++) {
            uint64_t base = shoff + i * 64;
            uint32_t nm = r32(rel, base);
            uint32_t type = r32(rel, base + 4);
            uint64_t s_off = r64(rel, base + 24);
            uint64_t s_sz = r64(rel, base + 32);
            if (type != 1) continue;  // SHT_PROGBITS only
            std::string name;
            for (size_t j = shstr_off + nm; j < rel.size() && rel[j]; j++)
                name += static_cast<char>(rel[j]);
            if (name == ".text") { text_o = s_off; text_s = s_sz; }
            else if (name == ".data") { data_o = s_off; data_s = s_sz; }
            else if (name == ".rodata") { ro_o = s_off; ro_s = s_sz; }
        }
        auto slice = [&](uint64_t o, uint64_t s) {
            if (o == 0 || s == 0 || o + s > rel.size()) return std::vector<uint8_t>{};
            return std::vector<uint8_t>(rel.begin() + o, rel.begin() + o + s);
        };
        return make_elf64_shared(program, slice(text_o, text_s), slice(data_o, data_s),
                                 slice(ro_o, ro_s));
    }

    uint64_t entry_off = 0;
    for (auto& sym : program.symbols)
        if (sym.name == "_start" && sym.defined && sym.section == IRSectionKind::Text)
            { entry_off = sym.offset; break; }

    // Parse ELF64 section headers (64 bytes each)
    uint64_t shoff = r64(rel, 40);
    uint16_t shnum = r16(rel, 60);
    uint16_t shstrndx = r16(rel, 62);
    uint64_t strtab_off = r64(rel, shoff + shstrndx * 64 + 24);

    uint32_t text_idx = 0, data_idx = 0, rodata_idx = 0, bss_idx = 0;
    uint64_t text_off = 0, text_sz = 0, data_off = 0, data_sz = 0;
    uint64_t rodata_off = 0, rodata_sz = 0, bss_sz = 0;
    uint64_t symtab_off = 0, symtab_sz = 0, strtab_ofs = 0, strtab_sz = 0;
    uint64_t rela_text_off = 0, rela_text_sz = 0;
    uint64_t rela_data_off = 0, rela_data_sz = 0;
    uint64_t rela_rodata_off = 0, rela_rodata_sz = 0;

    for (uint16_t i = 0; i < shnum; i++) {
        uint64_t base = shoff + i * 64;
        uint32_t name_off = r32(rel, base);
        uint32_t sh_type = r32(rel, base + 4);
        uint64_t sh_sz = r64(rel, base + 32);
        uint64_t sh_off = r64(rel, base + 24);

        std::string name;
        for (size_t j = strtab_off + name_off; j < rel.size() && rel[j]; j++)
            name += (char)rel[j];

        if (name == ".text") { text_idx = i; text_off = sh_off; text_sz = sh_sz; }
        else if (name == ".data") { data_idx = i; data_off = sh_off; data_sz = sh_sz; }
        else if (name == ".rodata") { rodata_idx = i; rodata_off = sh_off; rodata_sz = sh_sz; }
        else if (name == ".bss") { bss_idx = i; bss_sz = sh_sz; }
        else if (name == ".symtab") { symtab_off = sh_off; symtab_sz = sh_sz; }
        else if (name == ".strtab") { strtab_ofs = sh_off; strtab_sz = sh_sz; }
        else if (name == ".rela.text") { rela_text_off = sh_off; rela_text_sz = sh_sz; }
        else if (name == ".rela.data") { rela_data_off = sh_off; rela_data_sz = sh_sz; }
        else if (name == ".rela.rodata") { rela_rodata_off = sh_off; rela_rodata_sz = sh_sz; }
    }

    auto get_sec = [&](uint64_t off, uint64_t sz) {
        if (off == 0 || sz == 0) return std::vector<uint8_t>();
        if (off + sz > rel.size()) return std::vector<uint8_t>();
        return std::vector<uint8_t>(rel.begin() + off, rel.begin() + off + sz);
    };
    auto text_sec = get_sec(text_off, text_sz);
    auto data_sec = get_sec(data_off, data_sz);
    auto rodata_sec = get_sec(rodata_off, rodata_sz);
    auto symtab = get_sec(symtab_off, symtab_sz);
    auto strtab = get_sec(strtab_ofs, strtab_sz);
    auto rela_text = get_sec(rela_text_off, rela_text_sz);
    auto rela_data = get_sec(rela_data_off, rela_data_sz);
    auto rela_rodata = get_sec(rela_rodata_off, rela_rodata_sz);

    // Pad removal
    while (!text_sec.empty() && text_sec.back() == 0xCC) text_sec.pop_back();

    // Shared objects are position-independent from the loader's view: the
    // base vaddr is 0 and the dynamic linker relocates at map time. ET_EXEC
    // images keep the historical fixed base.
    const uint64_t PAGE = 0x1000;
    const uint64_t BASE = shared ? 0x0 : 0x400000;  // .so: load at 0, dlopen slides it
    uint64_t text_vaddr = BASE;
    uint64_t data_vaddr = BASE + PAGE;
    uint64_t rodata_vaddr = text_vaddr + align_up(text_sec.size(), 8);
    uint64_t entry = text_vaddr + entry_off;

    // Symbol vaddr map
    std::unordered_map<std::string, uint64_t> sym_vaddrs;
    for (auto& sym : program.symbols) {
        if (!sym.defined) continue;
        uint64_t base = 0;
        switch (sym.section) {
            case IRSectionKind::Text: base = text_vaddr; break;
            case IRSectionKind::Data: base = data_vaddr; break;
            case IRSectionKind::Rodata: base = rodata_vaddr; break;
            default: continue;
        }
        sym_vaddrs[sym.name] = base + sym.offset;
    }

    // Resolve RELA relocations (24 bytes each). .rela.text patches the code;
    // .rela.data / .rela.rodata patch symbol-valued data words (`.dd label`,
    // `.dq label` pointer tables) which would otherwise stay zero in the
    // linked executable.
    auto apply_rela = [&](std::vector<uint8_t>& section, uint64_t sec_vaddr,
                          const std::vector<uint8_t>& rela) {
        for (uint64_t r = 0; r + 24 <= rela.size(); r += 24) {
            uint64_t r_offset = r64(rela, r);
            uint64_t r_info = r64(rela, r + 8);
            int64_t r_addend = static_cast<int64_t>(r64(rela, r + 16));
            uint32_t sym_idx = static_cast<uint32_t>(r_info >> 32);
            uint32_t rel_type = static_cast<uint32_t>(r_info & 0xFFFFFFFF);
            if (r_offset >= section.size()) continue;

            uint64_t S = 0;
            if (sym_idx > 0 && (sym_idx + 1) * 24 <= symtab.size()) {
                uint32_t s_name = r32(symtab, sym_idx * 24);
                std::string sname;
                for (size_t j = s_name; j < strtab.size() && strtab[j]; j++)
                    sname += (char)strtab[j];
                auto it = sym_vaddrs.find(sname);
                S = (it != sym_vaddrs.end()) ? it->second : r64(symtab, sym_idx * 24 + 8);
            }

            if (rel_type == 1) { // R_X86_64_64
                int64_t val = static_cast<int64_t>(S) + r_addend;
                w64(section, r_offset, static_cast<uint64_t>(val));
            } else if (rel_type == 2) { // R_X86_64_PC32
                uint64_t P = sec_vaddr + r_offset;
                int64_t val = static_cast<int64_t>(S) + r_addend - static_cast<int64_t>(P);
                w32(section, r_offset, static_cast<uint32_t>(val));
            } else if (rel_type == 10 || rel_type == 11) { // R_X86_64_32 / R_X86_64_32S
                int64_t val = static_cast<int64_t>(S) + r_addend;
                w32(section, r_offset, static_cast<uint32_t>(val));
            }
        }
    };

    apply_rela(text_sec, text_vaddr, rela_text);
    apply_rela(data_sec, data_vaddr, rela_data);
    apply_rela(rodata_sec, rodata_vaddr, rela_rodata);

    // Section names
    std::vector<uint8_t> shstrtab; shstrtab.push_back(0);
    auto add_name = [&](const std::string& n) -> uint32_t {
        uint32_t pos = static_cast<uint32_t>(shstrtab.size());
        shstrtab.insert(shstrtab.end(), n.begin(), n.end());
        shstrtab.push_back(0);
        return pos;
    };
    std::vector<uint32_t> name_offs;
    name_offs.push_back(add_name(""));
    name_offs.push_back(add_name(".text"));
    name_offs.push_back(add_name(".rodata"));
    name_offs.push_back(add_name(".data"));
    name_offs.push_back(add_name(".bss"));
    name_offs.push_back(add_name(".comment"));
    name_offs.push_back(add_name(".note.GNU-stack"));
    uint32_t debug_line_idx = 0, debug_info_idx = 0, debug_abbrev_idx = 0, debug_str_idx = 0;
    if (line_entries && !line_entries->empty()) {
        debug_line_idx = static_cast<uint32_t>(name_offs.size());
        name_offs.push_back(add_name(".debug_line"));
        debug_info_idx = static_cast<uint32_t>(name_offs.size());
        name_offs.push_back(add_name(".debug_info"));
        debug_abbrev_idx = static_cast<uint32_t>(name_offs.size());
        name_offs.push_back(add_name(".debug_abbrev"));
        debug_str_idx = static_cast<uint32_t>(name_offs.size());
        name_offs.push_back(add_name(".debug_str"));
    }
    name_offs.push_back(add_name(".symtab"));
    name_offs.push_back(add_name(".strtab"));
    name_offs.push_back(add_name(".shstrtab"));
    uint32_t dynamic_idx = 0;
    uint32_t hash_idx = 0;
    if (shared) {
        dynamic_idx = static_cast<uint32_t>(name_offs.size());
        name_offs.push_back(add_name(".dynamic"));
        name_offs.push_back(add_name(".dynsym"));
        name_offs.push_back(add_name(".dynstr"));
        hash_idx = static_cast<uint32_t>(name_offs.size());
        name_offs.push_back(add_name(".hash"));
    }

    // Symbol table (24-byte entries)
    std::vector<uint8_t> new_strtab; new_strtab.push_back(0);
    std::vector<uint8_t> new_symtab; 
    
    // Dynamic symbol table and string table (for .so)
    std::vector<uint8_t> dynstr; dynstr.push_back(0);
    std::vector<uint8_t> dynsym;
    // NULL entry: 24 zero bytes
    dynsym.insert(dynsym.end(), 24, 0);
    
    // NULL entry: 24 zero bytes
    new_symtab.insert(new_symtab.end(), 24, 0);

    auto push64 = [](std::vector<uint8_t>& v, uint64_t val) {
        for (int i = 0; i < 8; i++) v.push_back((val >> (i * 8)) & 0xFF);
    };
    auto push32 = [](std::vector<uint8_t>& v, uint32_t val) {
        for (int i = 0; i < 4; i++) v.push_back((val >> (i * 8)) & 0xFF);
    };
    auto push16 = [](std::vector<uint8_t>& v, uint16_t val) {
        v.push_back(val & 0xFF); v.push_back((val >> 8) & 0xFF);
    };

    for (auto& sym : program.symbols) {
        if (!sym.defined) continue;
        uint64_t base = 0; uint16_t shn = 0;
        switch (sym.section) {
            case IRSectionKind::Text: base = text_vaddr; shn = 1; break;
            case IRSectionKind::Data: base = data_vaddr; shn = 3; break;
            case IRSectionKind::Rodata: base = text_vaddr; shn = 2; break;
            case IRSectionKind::Bss: shn = 4; break;
            default: break;
        }
        uint8_t bind = (sym.binding == IRSymbolBinding::Global) ? 1 : 0;
        uint8_t type = sym.is_function ? 2 : 1;
        uint32_t nm_off = static_cast<uint32_t>(new_strtab.size());
        new_strtab.insert(new_strtab.end(), sym.name.begin(), sym.name.end());
        new_strtab.push_back(0);
        push32(new_symtab, nm_off);           // st_name
        new_symtab.push_back(static_cast<uint8_t>((bind << 4) | type)); // st_info
        new_symtab.push_back(0);              // st_other
        push16(new_symtab, shn);              // st_shndx
        push64(new_symtab, base + sym.offset); // st_value
        push64(new_symtab, sym.size);          // st_size
        
        // Also add to dynamic symbol table for shared libraries
        if (shared && bind == 1) {  // global symbol
            uint32_t dyn_nm_off = static_cast<uint32_t>(dynstr.size());
            dynstr.insert(dynstr.end(), sym.name.begin(), sym.name.end());
            dynstr.push_back(0);
            push32(dynsym, dyn_nm_off);  // st_name (use dynstr)
            dynsym.push_back(static_cast<uint8_t>((bind << 4) | type));
            dynsym.push_back(0);
            push16(dynsym, shn);
            push64(dynsym, base + sym.offset);
            push64(dynsym, sym.size);
        }
    }

    std::string cstr = "DASM x86-64 assembler (DemiEngine v1.0)";
    std::vector<uint8_t> cdata(cstr.begin(), cstr.end()); cdata.push_back(0);

    uint64_t bss_size = 0;
    for (auto& rec : program.data_records)
        if (rec.section == IRSectionKind::Bss && rec.directive == ".resb" && !rec.values.empty())
            bss_size += static_cast<uint64_t>(std::max<int64_t>(0, std::get<IRImmediateOperand>(rec.values[0].value).value));

    const size_t EHDR = 64, PHDR = 56;
    uint16_t phnum = 1;

    uint32_t page_pad = PAGE - (EHDR + phnum * PHDR) % PAGE;
    if (page_pad == PAGE) page_pad = 0;
    uint64_t exe_foff = EHDR + phnum * PHDR + page_pad;

    // Section sizes and file offsets
    struct FSec { std::vector<uint8_t> data; uint64_t off, sz, vaddr; };
    FSec ftx{text_sec, 0, text_sec.size(), text_vaddr};
    FSec fdt{data_sec, 0, data_sec.size(), data_vaddr};
    FSec fro{rodata_sec, 0, rodata_sec.size(), rodata_vaddr};
    FSec fcm{cdata, 0, cdata.size(), 0};
    FSec fsm{new_symtab, 0, new_symtab.size(), 0};
    FSec fst{new_strtab, 0, new_strtab.size(), 0};
    FSec fsh{shstrtab, 0, shstrtab.size(), 0};
    FSec fdynsym{dynsym, 0, dynsym.size(), 0};
    FSec fdynstr{dynstr, 0, dynstr.size(), 0};
    FSec fdl, fdi, fda, fds;  // DWARF sections

    uint64_t foff = exe_foff;
    ftx.off = foff; foff += ftx.sz;
    fro.off = align_up(foff, 8); foff = fro.off + fro.sz;  // rodata aligned after text
    fdt.off = foff; foff += fdt.sz;
    fcm.off = foff; foff += fcm.sz;
    if (line_entries && !line_entries->empty()) {
        DWARFSections dwarf = generate_dwarf(source_file, text_vaddr, *line_entries, ".");
        fdl = {dwarf.debug_line, 0, dwarf.debug_line.size(), 0};
        fdi = {dwarf.debug_info, 0, dwarf.debug_info.size(), 0};
        fda = {dwarf.debug_abbrev, 0, dwarf.debug_abbrev.size(), 0};
        fds = {dwarf.debug_str, 0, dwarf.debug_str.size(), 0};
        fdl.off = foff; foff += fdl.sz;
        fdi.off = foff; foff += fdi.sz;
        fda.off = foff; foff += fda.sz;
        fds.off = foff; foff += fds.sz;
    }
    fsm.off = foff; foff += fsm.sz;
    fst.off = foff; foff += fst.sz;
    fsh.off = foff; foff += fsh.sz;
    fdynsym.off = foff; foff += fdynsym.sz;
    fdynstr.off = foff; foff += fdynstr.sz;

    std::vector<uint8_t> elf;
    if (shared) { elf.resize(EHDR + 3 * PHDR, 0); phnum = 3; }  // 3 PHDRs for .so
    elf.resize(exe_foff, 0);

    // ELF64 header
    std::memcpy(elf.data(), "\x7f""ELF", 4);
    elf[4] = 2; elf[5] = 1; elf[6] = 1;  // 64-bit, LE, v1
    w16(elf, 16, shared ? 3 : 2); // ET_DYN (3) or ET_EXEC (2)
    w16(elf, 18, 62); // EM_X86_64
    w32(elf, 20, 1); // version
    w64(elf, 24, entry);
    w64(elf, 32, EHDR); // phoff
    w64(elf, 40, 0); // shoff placeholder
    w32(elf, 48, 0);
    w16(elf, 52, EHDR); w16(elf, 54, PHDR); w16(elf, 56, phnum);
    w16(elf, 58, 64); w16(elf, 60, 10); w16(elf, 62, 9); // shstrndx=9

    // Program header: LOAD .text + .rodata (R|X)
    uint64_t load0_fsize = (fro.off + fro.sz) - ftx.off;  // text + alignment + rodata
    uint64_t load0_msize = align_up(load0_fsize, PAGE);
    w32(elf, EHDR, 1); w32(elf, EHDR+4, 5);
    w64(elf, EHDR+8, exe_foff); w64(elf, EHDR+16, text_vaddr);
    w64(elf, EHDR+24, text_vaddr); w64(elf, EHDR+32, load0_fsize);
    w64(elf, EHDR+40, load0_msize); w64(elf, EHDR+48, PAGE);

    // LOAD .data + .bss (R|W) — separate page-aligned segment
    uint64_t data_off_file = align_up(exe_foff + load0_fsize, PAGE);
    while (elf.size() < data_off_file) elf.push_back(0);
    // Recalculate data offsets
    foff = data_off_file;
    fdt.off = foff; foff += fdt.sz;
    fcm.off = foff; foff += fcm.sz;
    fsm.off = foff; foff += fsm.sz;
    fst.off = foff; foff += fst.sz;
    fsh.off = foff; foff += fsh.sz;
    fdynsym.off = foff; foff += fdynsym.sz;
    fdynstr.off = foff; foff += fdynstr.sz;

    uint64_t load1_fsize = fdt.sz + fcm.sz + fsm.sz + fst.sz + fsh.sz;
    if (shared) {
        uint32_t nsym_count = static_cast<uint32_t>(dynsym.size() / 24);
        uint32_t hash_sz = 8 + 4 * nsym_count;  // nbucket + nchain + bucket[0] + chain[nchain]
        load1_fsize += fdynsym.sz + fdynstr.sz + hash_sz + 96;  // .hash + .dynsym + .dynstr + .dynamic
    }
    uint64_t load1_msize = align_up(load1_fsize + bss_size, PAGE);
    if (!shared) {
        phnum = 2;
    }
    w16(elf, 56, phnum);

    w32(elf, EHDR + PHDR, 1); w32(elf, EHDR + PHDR + 4, 6);
    w64(elf, EHDR + PHDR + 8, data_off_file);
    w64(elf, EHDR + PHDR + 16, data_vaddr);
    w64(elf, EHDR + PHDR + 24, data_vaddr);
    w64(elf, EHDR + PHDR + 32, load1_fsize);
    w64(elf, EHDR + PHDR + 40, load1_msize);
    w64(elf, EHDR + PHDR + 48, PAGE);

    // Write section data at offsets
    auto write_at = [&](std::vector<uint8_t>& dst, uint64_t off, const std::vector<uint8_t>& src) {
        if (dst.size() < off + src.size()) dst.resize(off + src.size(), 0);
        std::memcpy(dst.data() + off, src.data(), src.size());
    };
    write_at(elf, ftx.off, ftx.data);
    write_at(elf, fdt.off, fdt.data);
    write_at(elf, fro.off, fro.data);   // .rodata was missing!
    write_at(elf, fcm.off, fcm.data);
    if (line_entries && !line_entries->empty()) {
        write_at(elf, fdl.off, fdl.data);
        write_at(elf, fdi.off, fdi.data);
        write_at(elf, fda.off, fda.data);
        write_at(elf, fds.off, fds.data);
    }
    uint64_t symtab_exe_off = fsm.off;
    write_at(elf, fsm.off, fsm.data);
    uint64_t strtab_exe_off = fst.off;
    write_at(elf, fst.off, fst.data);
    uint64_t shstr_exe_off = fsh.off;
    write_at(elf, fsh.off, fsh.data);

    if (shared) {
        write_at(elf, fdynsym.off, fdynsym.data);
        write_at(elf, fdynstr.off, fdynstr.data);
    }

    // Dynamic section (.dynamic) for shared libraries
    uint64_t dyn_off = 0;
    uint64_t dynsym_vaddr = 0, dynstr_vaddr = 0, hash_vaddr = 0;
    if (shared) {
        dynsym_vaddr = data_vaddr + (fdynsym.off - data_off_file);
        dynstr_vaddr = data_vaddr + (fdynstr.off - data_off_file);

        // SysV ELF hash table. nbucket=1 with a linear chain is legal: the
        // loader walks bucket[0] → chain[sym] → … until chain[i] == 0.
        // bucket[0] must name the first symbol AFTER the null symbol; with
        // only a null symbol the bucket chains to 0 (empty table).
        uint32_t nsym = static_cast<uint32_t>(dynsym.size() / 24);
        std::vector<uint8_t> hashtab;
        auto hp32 = [&](uint32_t v){ for(int i=0;i<4;i++) hashtab.push_back((v>>(i*8))&0xFF); };
        hp32(1); hp32(nsym);                     // nbucket=1, nchain=nsym
        hp32(nsym > 1 ? 1 : 0);                  // bucket[0]: first real symbol
        for (uint32_t i = 0; i < nsym; i++)
            hp32(i + 1 < nsym ? i + 1 : 0);      // chain[i] = next or terminator
        while (elf.size() % 8 != 0) elf.push_back(0);  // align .hash to 8
        uint64_t hash_off = elf.size();
        elf.insert(elf.end(), hashtab.begin(), hashtab.end());
        hash_vaddr = data_vaddr + (hash_off - data_off_file);

        // Build .dynamic
        std::vector<uint8_t> dyn_data;
        auto dpush = [&](int64_t tag, uint64_t val) {
            for(int i=0;i<8;i++) dyn_data.push_back((tag>>(i*8))&0xFF);
            for(int i=0;i<8;i++) dyn_data.push_back((val>>(i*8))&0xFF);
        };
        dpush(6, 0);   // DT_SYMTAB (placeholder, fixed below)
        dpush(5, 0);   // DT_STRTAB (placeholder, fixed below)
        dpush(10, dynstr.size()); // DT_STRSZ
        dpush(11, 24); // DT_SYMENT (sizeof(Elf64_Sym) = 24)
        dpush(4, 0);   // DT_HASH (placeholder)
        dpush(0, 0);   // DT_NULL

        dyn_off = elf.size();
        elf.insert(elf.end(), dyn_data.begin(), dyn_data.end());

        // Fix DT_SYMTAB, DT_STRTAB, and DT_HASH with virtual addresses
        w64(elf, dyn_off + 8, dynsym_vaddr);
        w64(elf, dyn_off + 24, dynstr_vaddr);
        w64(elf, dyn_off + 72, hash_vaddr);   // DT_HASH value

        // Add PT_DYNAMIC program header
        w32(elf, EHDR + 2*PHDR, 2);           // PT_DYNAMIC
        w32(elf, EHDR + 2*PHDR + 4, 6);       // PF_R | PF_W
        w64(elf, EHDR + 2*PHDR + 8, dyn_off); // offset
        w64(elf, EHDR + 2*PHDR + 16, data_vaddr + (dyn_off - data_off_file));    // vaddr
        w64(elf, EHDR + 2*PHDR + 24, 0);      // paddr
        w64(elf, EHDR + 2*PHDR + 32, 96);     // filesz (6 entries)
        w64(elf, EHDR + 2*PHDR + 40, 96);     // memsz
        w64(elf, EHDR + 2*PHDR + 48, 8);      // align
    }

    // Section headers
    uint64_t shdr_start = elf.size();
    w64(elf, 40, shdr_start);

    auto push_shdr64 = [&](uint32_t name_off, uint32_t type, uint64_t flags,
                            uint64_t addr, uint64_t off, uint64_t size,
                            uint32_t link, uint32_t info, uint64_t align, uint64_t entsize) {
        push32(elf, name_off); push32(elf, type); push64(elf, flags);
        push64(elf, addr); push64(elf, off); push64(elf, size);
        push32(elf, link); push32(elf, info); push64(elf, align); push64(elf, entsize);
    };

    push_shdr64(0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    push_shdr64(name_offs[1], 1, 6, text_vaddr, ftx.off, ftx.sz, 0, 0, 16, 0);
    push_shdr64(name_offs[2], 1, 2, fro.vaddr, fro.off, fro.sz, 0, 0, 4, 0);
    push_shdr64(name_offs[3], 1, 3, data_vaddr, fdt.off, fdt.sz, 0, 0, 4, 0);
    push_shdr64(name_offs[4], 8, 3, data_vaddr + fdt.sz, 0, bss_size, 0, 0, 4, 0);
    push_shdr64(name_offs[5], 1, 0, 0, fcm.off, fcm.sz, 0, 0, 1, 0);
    push_shdr64(name_offs[6], 7, 0, 0, 0, 0, 0, 0, 1, 0);
    uint32_t next_idx = 7;
    if (line_entries && !line_entries->empty()) {
        push_shdr64(name_offs[debug_line_idx], 1, 0, 0, fdl.off, fdl.sz, 0, 0, 1, 0);
        push_shdr64(name_offs[debug_info_idx], 1, 0, 0, fdi.off, fdi.sz, 0, 0, 1, 0);
        push_shdr64(name_offs[debug_abbrev_idx], 1, 0, 0, fda.off, fda.sz, 0, 0, 1, 0);
        push_shdr64(name_offs[debug_str_idx], 1, 0, 0, fds.off, fds.sz, 0, 0, 1, 0);
        next_idx += 4;
    }
    push_shdr64(name_offs[next_idx], 2, 0, 0, symtab_exe_off, new_symtab.size(), 8, 1, 8, 24);
    push_shdr64(name_offs[next_idx+1], 3, 0, 0, strtab_exe_off, new_strtab.size(), 0, 0, 1, 0);
    push_shdr64(name_offs[next_idx+2], 3, 0, 0, shstr_exe_off, shstrtab.size(), 0, 0, 1, 0);
    next_idx += 3;

    // .dynamic/.dynsym/.dynstr/.hash sections for shared libraries.
    // sh_link points at .dynstr (next_idx+2 after the trio below), and
    // .dynsym's sh_info is the index of the first non-local symbol (1:
    // only the null symbol is local).
    if (shared && dynamic_idx > 0) {
        uint32_t dynstr_num = next_idx + 2;  // .dynstr section number
        uint64_t dynstr_end = fdynstr.off + fdynstr.sz;
        uint64_t hash_off = align_up(dynstr_end, 8);
        uint64_t hash_vaddr_final = data_vaddr + (hash_off - data_off_file);
        uint64_t dyn_vaddr = data_vaddr + (dyn_off - data_off_file);
        push_shdr64(name_offs[dynamic_idx], 6, 2, dyn_vaddr, dyn_off, 96, dynstr_num, 0, 8, 16); // .dynamic, link=.dynstr
        push_shdr64(name_offs[dynamic_idx+1], 11, 2, dynsym_vaddr, fdynsym.off, fdynsym.sz, dynstr_num, 1, 8, 24); // .dynsym, link=.dynstr
        push_shdr64(name_offs[dynamic_idx+2], 3, 2, dynstr_vaddr, fdynstr.off, fdynstr.sz, 0, 0, 1, 0); // .dynstr
        push_shdr64(name_offs[hash_idx], 5, 2, hash_vaddr_final, hash_off,
                    8 + 4 * (dynsym.size() / 24), 0, 0, 4, 4); // .hash
        next_idx += 4;
    }

    // Fix shnum in ELF header
    w16(elf, 60, next_idx);
    // shstrndx: .shstrtab is the last section before the shared-library
    // quartet was appended.
    w16(elf, 62, shared ? static_cast<uint16_t>(next_idx - 4) : static_cast<uint16_t>(next_idx - 1));

    return elf;
}

} // namespace Assembler
