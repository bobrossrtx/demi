#pragma once

#include "ir.hpp"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace Assembler {
namespace detail {

// Byte-level helpers and section payload serialization shared by the
// relocatable-object writers. The ELF64 and COFF64 writers must produce
// byte-identical section payloads for the same IR — splitting this logic
// per writer would let the two formats drift apart.

inline void write16(std::vector<uint8_t>& out, uint16_t value) {
    out.push_back(static_cast<uint8_t>(value & 0xFF));
    out.push_back(static_cast<uint8_t>((value >> 8) & 0xFF));
}

inline void write32(std::vector<uint8_t>& out, uint32_t value) {
    out.push_back(static_cast<uint8_t>(value & 0xFF));
    out.push_back(static_cast<uint8_t>((value >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>((value >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((value >> 24) & 0xFF));
}

inline void write64(std::vector<uint8_t>& out, uint64_t value) {
    for (int i = 0; i < 8; ++i) {
        out.push_back(static_cast<uint8_t>((value >> (i * 8)) & 0xFF));
    }
}

inline size_t append_string(std::vector<uint8_t>& table, const std::string& value) {
    const size_t offset = table.size();
    table.insert(table.end(), value.begin(), value.end());
    table.push_back('\0');
    return offset;
}

inline size_t align_to(size_t value, size_t alignment) {
    if (alignment <= 1) {
        return value;
    }
    const size_t mask = alignment - 1;
    return (value + mask) & ~mask;
}

// Serialize a section's data records. Symbol operands emit zero
// placeholders; the writers' relocation pass fills the words at link time.
inline std::vector<uint8_t> emit_section_payload(const IRProgram& program, IRSectionKind section) {
    std::vector<uint8_t> out;

    for (const auto& record : program.data_records) {
        if (record.section != section) {
            continue;
        }

        if (record.directive == "DB") {
            for (const auto& value : record.values) {
                if (value.kind == IROperandKind::Immediate) {
                    out.push_back(static_cast<uint8_t>(std::get<IRImmediateOperand>(value.value).value & 0xFF));
                } else if (value.kind == IROperandKind::Symbol) {
                    const auto& text = std::get<IRSymbolOperand>(value.value).name;
                    out.insert(out.end(), text.begin(), text.end());
                }
            }
            continue;
        }

        if (record.directive == ".string") {
            for (const auto& value : record.values) {
                if (value.kind == IROperandKind::Symbol) {
                    const auto& text = std::get<IRSymbolOperand>(value.value).name;
                    out.insert(out.end(), text.begin(), text.end());
                    out.push_back('\0');
                }
            }
            continue;
        }

        if (record.directive == ".dw") {
            for (const auto& value : record.values) {
                if (value.kind == IROperandKind::Immediate) {
                    write16(out, static_cast<uint16_t>(std::get<IRImmediateOperand>(value.value).value));
                } else {
                    write16(out, 0);
                }
            }
            continue;
        }

        if (record.directive == ".dd") {
            for (const auto& value : record.values) {
                if (value.kind == IROperandKind::Immediate) {
                    write32(out, static_cast<uint32_t>(std::get<IRImmediateOperand>(value.value).value));
                } else {
                    write32(out, 0);
                }
            }
            continue;
        }

        if (record.directive == ".dq") {
            for (const auto& value : record.values) {
                if (value.kind == IROperandKind::Immediate) {
                    write64(out, static_cast<uint64_t>(std::get<IRImmediateOperand>(value.value).value));
                } else {
                    // Symbol operand: the relocation (recorded in lowering)
                    // fills the word at link time; emit a zero placeholder.
                    write64(out, 0);
                }
            }
            continue;
        }

        if (record.directive == ".asciz") {
            for (const auto& value : record.values) {
                if (value.kind == IROperandKind::Symbol) {
                    const auto& text = std::get<IRSymbolOperand>(value.value).name;
                    out.insert(out.end(), text.begin(), text.end());
                    out.push_back('\0');
                }
            }
            continue;
        }

        if (record.directive == "RESB" || record.directive == ".resb" ||
            record.directive == ".bss") {
            if (!record.values.empty() && record.values.front().kind == IROperandKind::Immediate) {
                const auto count = static_cast<size_t>(std::max<int64_t>(0, std::get<IRImmediateOperand>(record.values.front().value).value));
                out.resize(out.size() + count, 0);
            }
            continue;
        }

        if (record.directive == ".zero") {
            if (!record.values.empty() && record.values.front().kind == IROperandKind::Immediate) {
                const auto count = static_cast<size_t>(std::max<int64_t>(0, std::get<IRImmediateOperand>(record.values.front().value).value));
                out.resize(out.size() + count, 0);
            }
            continue;
        }
    }

    return out;
}

inline size_t compute_bss_size(const IRProgram& program) {
    size_t total = 0;
    for (const auto& record : program.data_records) {
        if (record.section != IRSectionKind::Bss) {
            continue;
        }
        if (!record.values.empty() && record.values.front().kind == IROperandKind::Immediate) {
            total += static_cast<size_t>(std::max<int64_t>(0, std::get<IRImmediateOperand>(record.values.front().value).value));
        }
    }
    return total;
}

} // namespace detail
} // namespace Assembler
