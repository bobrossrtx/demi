#include "coff64_writer.hpp"

#include "section_payload.hpp"

#include <algorithm>
#include <cstring>
#include <unordered_map>

namespace Assembler {

namespace {

constexpr uint16_t COFF_MACHINE_AMD64 = 0x8664;
constexpr size_t COFF_HEADER_SIZE = 20;
constexpr size_t COFF_SECTION_HEADER_SIZE = 40;
constexpr size_t COFF_SYMBOL_SIZE = 18;
constexpr size_t COFF_RELOC_SIZE = 10;
constexpr size_t COFF_SHORT_NAME_SIZE = 8;

// PE section characteristics (winnt.h IMAGE_SCN_*).
constexpr uint32_t IMAGE_SCN_CNT_CODE = 0x00000020;
constexpr uint32_t IMAGE_SCN_CNT_INITIALIZED_DATA = 0x00000040;
constexpr uint32_t IMAGE_SCN_CNT_UNINITIALIZED_DATA = 0x00000080;
constexpr uint32_t IMAGE_SCN_ALIGN_1BYTES = 0x00100000;
constexpr uint32_t IMAGE_SCN_ALIGN_8BYTES = 0x00400000;
constexpr uint32_t IMAGE_SCN_ALIGN_16BYTES = 0x00500000;
constexpr uint32_t IMAGE_SCN_MEM_EXECUTE = 0x20000000;
constexpr uint32_t IMAGE_SCN_MEM_READ = 0x40000000;
constexpr uint32_t IMAGE_SCN_MEM_WRITE = 0x80000000;

// Symbol record field values (PE spec / winnt.h).
constexpr uint16_t IMAGE_SYM_UNDEFINED = 0;
constexpr uint16_t IMAGE_SYM_ABSOLUTE = 0xFFFF;
constexpr uint8_t IMAGE_SYM_CLASS_EXTERNAL = 2;
constexpr uint8_t IMAGE_SYM_CLASS_STATIC = 3;
constexpr uint16_t IMAGE_SYM_DTYPE_FUNCTION = 2;  // stored shifted << 8 into Type

// AMD64 relocation types (winnt.h IMAGE_REL_AMD64_*).
constexpr uint16_t IMAGE_REL_AMD64_ADDR64 = 0x0001;
constexpr uint16_t IMAGE_REL_AMD64_ADDR32 = 0x0002;
constexpr uint16_t IMAGE_REL_AMD64_REL32 = 0x0004;
constexpr uint16_t IMAGE_REL_AMD64_SECREL = 0x000B;

struct CoffSection {
    std::string name;
    uint32_t characteristics = 0;
    uint32_t size = 0;                 // SizeOfRawData (bss: bytes to allocate)
    bool has_raw_data = true;
    std::vector<uint8_t> data;
    std::vector<uint8_t> relocations;  // 10-byte records, COFF_RELOC_SIZE each
    uint32_t raw_offset = 0;
    uint32_t reloc_offset = 0;
};

struct CoffSymbolRecord {
    std::string name;
    uint32_t value = 0;
    uint32_t file_index = 0;  // position in the serialized table (aux-inclusive)
    int32_t section_number = 0;  // 1-based; 0 = UNDEFINED; -1 = ABSOLUTE
    uint16_t type = 0;
    uint8_t storage_class = 0;
    bool is_section_symbol = false;
};

} // namespace

std::vector<uint8_t> COFF64ObjectWriter::write_object(
    const IRProgram& program,
    std::vector<std::string>& errors,
    const std::vector<uint8_t>* text_bytes,
    const std::vector<IRRelocation>* text_relocations) {
    if (program.target != IRTarget::X86Elf64) {
        errors.push_back("COFF64 object writer requires x86-64 IR target");
        return {};
    }

    if (!program.instructions.empty() && text_bytes == nullptr) {
        errors.push_back("COFF64 object writer currently requires backend-supplied text bytes");
        return {};
    }

    std::vector<CoffSection> sections;
    sections.push_back({".text", IMAGE_SCN_CNT_CODE | IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ | IMAGE_SCN_ALIGN_16BYTES,
        0, true,
        text_bytes ? *text_bytes : detail::emit_section_payload(program, IRSectionKind::Text), {}});
    sections.back().size = static_cast<uint32_t>(sections.back().data.size());
    sections.push_back({".data", IMAGE_SCN_CNT_INITIALIZED_DATA | IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE | IMAGE_SCN_ALIGN_8BYTES,
        0, true, detail::emit_section_payload(program, IRSectionKind::Data), {}});
    sections.back().size = static_cast<uint32_t>(sections.back().data.size());
    sections.push_back({".rdata", IMAGE_SCN_CNT_INITIALIZED_DATA | IMAGE_SCN_MEM_READ | IMAGE_SCN_ALIGN_1BYTES,
        0, true, detail::emit_section_payload(program, IRSectionKind::Rodata), {}});
    sections.back().size = static_cast<uint32_t>(sections.back().data.size());
    sections.push_back({".bss", IMAGE_SCN_CNT_UNINITIALIZED_DATA | IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE | IMAGE_SCN_ALIGN_8BYTES,
        static_cast<uint32_t>(detail::compute_bss_size(program)), false, {}, {}});

    // Relocation assignment mirrors the ELF64 writer: instruction relocations
    // come from the backend's text_relocations when present; Data/Rodata from
    // the program; Bss/Custom are silently skipped (no such relocs are
    // lowered today).
    std::vector<std::vector<IRRelocation>> pending(sections.size());
    if (text_relocations != nullptr) {
        pending[0].insert(pending[0].end(), text_relocations->begin(), text_relocations->end());
    }
    for (const auto& relocation : program.relocations) {
        switch (relocation.section) {
            case IRSectionKind::Text:
                if (text_relocations == nullptr) {
                    pending[0].push_back(relocation);
                }
                break;
            case IRSectionKind::Data:
                pending[1].push_back(relocation);
                break;
            case IRSectionKind::Rodata:
                pending[2].push_back(relocation);
                break;
            default:
                break;
        }
    }

    // Symbol table: section symbols (each with a format-5 aux record) first,
    // then local symbols, then globals/externals — same ordering the ELF64
    // writer uses, so relocation indices stay deterministic. file_index
    // tracks the serialized position: every section symbol is followed by
    // its aux record, which consumes an index of its own.
    std::vector<CoffSymbolRecord> symbols;
    std::unordered_map<std::string, uint32_t> symbol_indices;
    uint32_t next_file_index = 0;
    for (size_t i = 0; i < sections.size(); ++i) {
        CoffSymbolRecord record;
        record.name = sections[i].name;
        record.file_index = next_file_index;
        record.section_number = static_cast<int32_t>(i + 1);
        record.storage_class = IMAGE_SYM_CLASS_STATIC;
        record.is_section_symbol = true;
        symbols.push_back(record);
        next_file_index += 2;  // symbol + aux record
    }
    auto section_number_for = [](const IRSymbol& symbol) -> int32_t {
        if (!symbol.defined) {
            return IMAGE_SYM_UNDEFINED;
        }
        switch (symbol.section) {
            case IRSectionKind::Text: return 1;
            case IRSectionKind::Data: return 2;
            case IRSectionKind::Rodata: return 3;
            case IRSectionKind::Bss: return 4;
            case IRSectionKind::Custom: return -1;  // IMAGE_SYM_ABSOLUTE
        }
        return IMAGE_SYM_UNDEFINED;
    };
    for (const auto& symbol : program.symbols) {
        if (symbol.binding != IRSymbolBinding::Local) {
            continue;
        }
        CoffSymbolRecord record;
        record.name = symbol.name;
        record.file_index = next_file_index++;
        record.value = symbol.defined ? static_cast<uint32_t>(symbol.offset) : 0;
        record.section_number = section_number_for(symbol);
        record.type = symbol.is_function ? static_cast<uint16_t>(IMAGE_SYM_DTYPE_FUNCTION << 8) : 0;
        record.storage_class = IMAGE_SYM_CLASS_STATIC;
        symbols.push_back(record);
        symbol_indices[symbol.name] = record.file_index;
    }
    for (const auto& symbol : program.symbols) {
        if (symbol.binding == IRSymbolBinding::Local) {
            continue;
        }
        CoffSymbolRecord record;
        record.name = symbol.name;
        record.file_index = next_file_index++;
        // A nonzero value on an undefined EXTERNAL record means COMMON size,
        // not an offset — undefined symbols must carry value 0.
        record.value = symbol.defined ? static_cast<uint32_t>(symbol.offset) : 0;
        record.section_number = section_number_for(symbol);
        record.type = symbol.is_function ? static_cast<uint16_t>(IMAGE_SYM_DTYPE_FUNCTION << 8) : 0;
        record.storage_class = IMAGE_SYM_CLASS_EXTERNAL;
        symbols.push_back(record);
        symbol_indices[symbol.name] = record.file_index;
    }

    // Relocations: resolve the symbol, stamp the addend into the section
    // bytes (COFF has no RELA side table — the field at the relocation site
    // IS the addend), and emit the 10-byte record.
    for (size_t i = 0; i < sections.size(); ++i) {
        for (const auto& relocation : pending[i]) {
            auto it = symbol_indices.find(relocation.symbol);
            if (it == symbol_indices.end()) {
                errors.push_back("Missing symbol for COFF relocation: " + relocation.symbol);
                continue;
            }

            uint16_t type = 0;
            size_t field_size = 0;
            int64_t field_value = 0;
            switch (relocation.kind) {
                case IRRelocationKind::PcRelative32:
                    type = IMAGE_REL_AMD64_REL32;
                    field_size = 4;
                    // GNU ld computes REL32 as target - (site + 4) + field:
                    // the -4 is implicit in the relocation type, so the field
                    // must pre-add what the ELF RELA addend carries
                    // explicitly. (Verified against GAS output and a linked
                    // image: GAS emits field 0 for a call whose intended
                    // addend is -4.)
                    field_value = relocation.addend + 4;
                    break;
                case IRRelocationKind::Absolute64:
                    type = IMAGE_REL_AMD64_ADDR64;
                    field_size = 8;
                    field_value = relocation.addend;
                    break;
                case IRRelocationKind::Absolute32:
                case IRRelocationKind::Absolute32S:
                    // Absolute32S is unreachable from the x64 lowering —
                    // adopt_memory_operand always takes the PcRelative32 arm
                    // in 64-bit mode. COFF has no sign-extended 32-bit form,
                    // so both absolute kinds map to ADDR32.
                    type = IMAGE_REL_AMD64_ADDR32;
                    field_size = 4;
                    field_value = relocation.addend;
                    break;
                case IRRelocationKind::SectionRelative:
                    type = IMAGE_REL_AMD64_SECREL;
                    field_size = 4;
                    field_value = relocation.addend;
                    break;
                default:
                    // PcRelative8/64 have no COFF x64 equivalent (the REL32_N
                    // variants only adjust addends). Internal LOOP targets
                    // are resolved by the backend before a relocation exists.
                    errors.push_back("Unsupported COFF x64 relocation kind for symbol: " + relocation.symbol);
                    continue;
            }

            if (relocation.offset + field_size > sections[i].data.size()) {
                errors.push_back("COFF relocation site out of range in section " + sections[i].name);
                continue;
            }
            for (size_t b = 0; b < field_size; ++b) {
                sections[i].data[relocation.offset + b] =
                    static_cast<uint8_t>((static_cast<uint64_t>(field_value) >> (b * 8)) & 0xFF);
            }
            detail::write32(sections[i].relocations, static_cast<uint32_t>(relocation.offset));
            detail::write32(sections[i].relocations, it->second);
            detail::write16(sections[i].relocations, type);
        }
    }

    // String table: 4-byte total-size prefix, then long names (>8 bytes).
    // Symbol names longer than the inline field are stored as 4 zero bytes
    // plus a binary uint32 string-table offset.
    std::vector<uint8_t> string_table;
    detail::write32(string_table, 4);  // placeholder; patched after appends
    auto symbol_name_field = [&](const std::string& name) {
        std::vector<uint8_t> field(COFF_SHORT_NAME_SIZE, 0);
        if (name.size() <= COFF_SHORT_NAME_SIZE) {
            std::memcpy(field.data(), name.data(), name.size());
        } else {
            const uint32_t offset = static_cast<uint32_t>(string_table.size());
            string_table.insert(string_table.end(), name.begin(), name.end());
            string_table.push_back('\0');
            // Binary uint32 offset in the LAST 4 bytes (the field is already
            // 8 zero bytes; writing in place keeps the record 18 bytes).
            for (int b = 0; b < 4; ++b) {
                field[4 + b] = static_cast<uint8_t>((offset >> (b * 8)) & 0xFF);
            }
        }
        return field;
    };

    const uint32_t number_of_symbols = static_cast<uint32_t>(symbols.size() + sections.size());

    size_t file_offset = COFF_HEADER_SIZE + sections.size() * COFF_SECTION_HEADER_SIZE;
    for (auto& section : sections) {
        if (!section.has_raw_data || section.data.empty()) {
            section.raw_offset = 0;
            continue;
        }
        section.raw_offset = static_cast<uint32_t>(file_offset);
        file_offset += section.data.size();
    }
    for (auto& section : sections) {
        if (section.relocations.empty()) {
            section.reloc_offset = 0;
            continue;
        }
        section.reloc_offset = static_cast<uint32_t>(file_offset);
        file_offset += section.relocations.size();
    }
    const uint32_t symbol_table_offset = static_cast<uint32_t>(file_offset);
    file_offset += static_cast<size_t>(number_of_symbols) * COFF_SYMBOL_SIZE;
    file_offset += string_table.size();

    std::vector<uint8_t> section_table_bytes;
    section_table_bytes.reserve(sections.size() * COFF_SECTION_HEADER_SIZE);
    for (const auto& section : sections) {
        auto name_field = symbol_name_field(section.name);  // all names ≤ 8 bytes
        section_table_bytes.insert(section_table_bytes.end(), name_field.begin(), name_field.end());
        detail::write32(section_table_bytes, 0);  // VirtualSize (objects)
        detail::write32(section_table_bytes, 0);  // VirtualAddress (objects)
        detail::write32(section_table_bytes, section.size);
        detail::write32(section_table_bytes,
            (section.has_raw_data && !section.data.empty()) ? section.raw_offset : 0);
        detail::write32(section_table_bytes, section.reloc_offset);
        detail::write32(section_table_bytes, 0);  // PointerToLinenumbers
        detail::write16(section_table_bytes, static_cast<uint16_t>(section.relocations.size() / COFF_RELOC_SIZE));
        detail::write16(section_table_bytes, 0);  // NumberOfLinenumbers
        detail::write32(section_table_bytes, section.characteristics);
    }

    std::vector<uint8_t> symbol_table_bytes;
    symbol_table_bytes.reserve(number_of_symbols * COFF_SYMBOL_SIZE);
    for (size_t i = 0; i < symbols.size(); ++i) {
        const auto& record = symbols[i];
        auto name_field = symbol_name_field(record.name);
        symbol_table_bytes.insert(symbol_table_bytes.end(), name_field.begin(), name_field.end());
        detail::write32(symbol_table_bytes, record.value);
        detail::write16(symbol_table_bytes, static_cast<uint16_t>(record.section_number));
        detail::write16(symbol_table_bytes, record.type);
        symbol_table_bytes.push_back(record.storage_class);
        symbol_table_bytes.push_back(record.is_section_symbol ? 1 : 0);
        if (record.is_section_symbol) {
            // Format-5 aux record (section definition): content length,
            // relocation count, section number. Checksum/selection are
            // object-only fields we leave zero.
            detail::write32(symbol_table_bytes, sections[i].size);
            detail::write16(symbol_table_bytes,
                static_cast<uint16_t>(sections[i].relocations.size() / COFF_RELOC_SIZE));
            detail::write16(symbol_table_bytes, 0);
            detail::write32(symbol_table_bytes, 0);
            detail::write16(symbol_table_bytes, static_cast<uint16_t>(i + 1));
            symbol_table_bytes.push_back(0);
            for (int pad = 0; pad < 3; ++pad) {
                symbol_table_bytes.push_back(0);
            }
        }
    }

    std::vector<uint8_t> out;
    out.reserve(file_offset);
    // Patch the string-table size prefix now that all long names are in
    // (the total includes the 4-byte size field itself).
    const uint32_t string_table_size = static_cast<uint32_t>(string_table.size());
    for (int b = 0; b < 4; ++b) {
        string_table[b] = static_cast<uint8_t>((string_table_size >> (b * 8)) & 0xFF);
    }
    detail::write16(out, COFF_MACHINE_AMD64);
    detail::write16(out, static_cast<uint16_t>(sections.size()));
    detail::write32(out, 0);  // TimeDateStamp
    detail::write32(out, symbol_table_offset);
    detail::write32(out, number_of_symbols);
    detail::write16(out, 0);  // SizeOfOptionalHeader (relocatable objects)
    detail::write16(out, 0);  // Characteristics
    out.insert(out.end(), section_table_bytes.begin(), section_table_bytes.end());
    for (const auto& section : sections) {
        if (section.has_raw_data && !section.data.empty()) {
            out.insert(out.end(), section.data.begin(), section.data.end());
        }
    }
    for (const auto& section : sections) {
        out.insert(out.end(), section.relocations.begin(), section.relocations.end());
    }
    out.insert(out.end(), symbol_table_bytes.begin(), symbol_table_bytes.end());
    out.insert(out.end(), string_table.begin(), string_table.end());
    return out;
}

} // namespace Assembler
