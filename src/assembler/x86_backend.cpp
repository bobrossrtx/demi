#include "x86_backend.hpp"

#include "coff64_writer.hpp"
#include "elf32_executable.hpp"
#include "elf64_executable.hpp"
#include "elf32_writer.hpp"
#include "elf64_writer.hpp"
#include "../config.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>

namespace Assembler {

namespace {

std::string upper_copy(const std::string& value) {
    std::string result = value;
    std::transform(result.begin(), result.end(), result.begin(),
        [](unsigned char ch) { return static_cast<char>(std::toupper(ch)); });
    return result;
}

void append_u32(std::vector<uint8_t>& out, uint32_t value) {
    out.push_back(static_cast<uint8_t>(value & 0xFF));
    out.push_back(static_cast<uint8_t>((value >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>((value >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((value >> 24) & 0xFF));
}

void append_i32(std::vector<uint8_t>& out, int32_t value) {
    append_u32(out, static_cast<uint32_t>(value));
}

void append_u64(std::vector<uint8_t>& out, uint64_t value) {
    for (int i = 0; i < 8; i++) out.push_back(static_cast<uint8_t>((value >> (i * 8)) & 0xFF));
}

bool fits_i8(int64_t value) {
    return value >= -128 && value <= 127;
}

std::optional<uint8_t> jcc_opcode(const std::string& mnemonic) {
    if (mnemonic == "JZ" || mnemonic == "JE") return 0x84;
    if (mnemonic == "JNZ" || mnemonic == "JNE") return 0x85;
    if (mnemonic == "JG") return 0x8F;
    if (mnemonic == "JGE") return 0x8D;
    if (mnemonic == "JL") return 0x8C;
    if (mnemonic == "JLE") return 0x8E;
    if (mnemonic == "JC" || mnemonic == "JB" || mnemonic == "JNAE") return 0x82;
    if (mnemonic == "JNC" || mnemonic == "JAE" || mnemonic == "JNB") return 0x83;
    if (mnemonic == "JO") return 0x80;
    if (mnemonic == "JNO") return 0x81;
    if (mnemonic == "JS") return 0x88;
    if (mnemonic == "JNS") return 0x89;
    if (mnemonic == "JBE" || mnemonic == "JNA") return 0x86;
    if (mnemonic == "JA" || mnemonic == "JNBE") return 0x87;
    return std::nullopt;
}

struct EncodedMemoryOperand {
    std::vector<uint8_t> bytes;
    size_t displacement_offset = 0;
    size_t displacement_size = 0;
    bool has_symbol_relocation = false;
    int64_t relocation_addend = 0;
    std::string relocation_symbol;
    bool is_pc_relative = false;
};

// Convert the shared memory-encoder result into the caller's instruction
// result: copy the encoded bytes and, when the operand referenced a bare
// symbol ([sym] / [sym+disp]), record the displacement-site relocation.
// Every memory-form instruction must route its operand through this helper —
// encoding a [sym] operand without a relocation silently emits displacement
// 0, which the executable writer then leaves pointing at absolute zero.
void adopt_memory_operand(
    EncodedInstructionResult& result,
    const EncodedMemoryOperand& encoded_mem,
    uint64_t instruction_offset,
    bool is64,
    size_t trailing_bytes = 0) {
    result.bytes = encoded_mem.bytes;
    if (!encoded_mem.has_symbol_relocation) return;
    IRRelocation relocation;
    relocation.section = IRSectionKind::Text;
    relocation.offset = instruction_offset + encoded_mem.displacement_offset;
    relocation.symbol = encoded_mem.relocation_symbol;
    relocation.kind = (is64 || encoded_mem.is_pc_relative) ? IRRelocationKind::PcRelative32
        : (is64 ? IRRelocationKind::Absolute32S : IRRelocationKind::Absolute32);
    relocation.addend = encoded_mem.relocation_addend - (is64 && !encoded_mem.is_pc_relative ? 4 : 0)
        // RIP-relative encodings with fields after the displacement (the
        // C7/C6 MOV-imm forms: opcode, modrm, disp32, imm) compute the
        // effective address from the END of the instruction, not the end
        // of the displacement. The PC32 formula assumes P = site + 4, so
        // the addend must absorb the trailing immediate's length.
        - (encoded_mem.is_pc_relative ? trailing_bytes : 0);
    result.relocations.push_back(std::move(relocation));
}

// Segment-register identification for MOV Sreg / PUSH Sreg forms.
// Encoding ids: ES=0 CS=1 SS=2 DS=3 FS=4 GS=5.
static bool is_segment_register(const std::string& name) {
    const std::string upper = upper_copy(name);
    return upper == "ES" || upper == "CS" || upper == "SS" ||
           upper == "DS" || upper == "FS" || upper == "GS";
}

static int segment_register_id(const std::string& name) {
    const std::string upper = upper_copy(name);
    if (upper == "ES") return 0;
    if (upper == "CS") return 1;
    if (upper == "SS") return 2;
    if (upper == "DS") return 3;
    if (upper == "FS") return 4;
    if (upper == "GS") return 5;
    return -1;
}

std::optional<uint8_t> parse_reg_id(const std::string& upper) {
    if (upper == "EAX" || upper == "RAX" || upper == "AX" || upper == "AL") return 0;
    if (upper == "ECX" || upper == "RCX" || upper == "CX" || upper == "CL") return 1;
    if (upper == "EDX" || upper == "RDX" || upper == "DX" || upper == "DL") return 2;
    if (upper == "EBX" || upper == "RBX" || upper == "BX" || upper == "BL") return 3;
    if (upper == "ESP" || upper == "RSP" || upper == "SP") return 4;
    if (upper == "EBP" || upper == "RBP" || upper == "BP") return 5;
    if (upper == "ESI" || upper == "RSI" || upper == "SI") return 6;
    if (upper == "EDI" || upper == "RDI" || upper == "DI") return 7;
    // R8–R15: parse R8/R8D/R8W/R8B pattern
    if (upper.size() >= 2 && upper[0] == 'R') {
        try { int n = std::stoi(upper.substr(1)); if (n >= 8 && n <= 15) return n; }
        catch (...) {}
    }
    if (upper.size() >= 3 && upper[0] == 'R' && upper.back() == 'D') {
        try { int n = std::stoi(upper.substr(1, upper.size()-2)); if (n >= 8 && n <= 15) return n; }
        catch (...) {}
    }
    if (upper.size() >= 3 && upper[0] == 'R' && upper.back() == 'W') {
        try { int n = std::stoi(upper.substr(1, upper.size()-2)); if (n >= 8 && n <= 15) return n; }
        catch (...) {}
    }
    if (upper.size() >= 3 && upper[0] == 'R' && upper.back() == 'B') {
        try { int n = std::stoi(upper.substr(1, upper.size()-2)); if (n >= 8 && n <= 15) return n; }
        catch (...) {}
    }
    return std::nullopt;
}

// Determine operand size in bits from register name
static int operand_size_from_reg(const std::string& name) {
    std::string upper = upper_copy(name);
    if (upper.empty()) return 32;
    if (upper.back() == 'L' || upper.back() == 'H') return 8;
    if (upper.back() == 'X' && upper.size() == 2) return 16;   // AX, BX, ...
    if (upper.back() == 'L' && upper.size() > 2) return 8;      // R8B, etc already caught
    if (upper.back() == 'W' && upper.size() > 2) return 16;     // R8W
    if (upper.back() == 'D' && upper.size() > 2) return 32;     // R8D
    if (upper[0] == 'R' && upper.size() >= 2) {
        if (upper[1] >= '0' && upper[1] <= '9') return 64;     // R8, R9, ...
    }
    if (upper[0] == 'E') return 32;  // EAX, EBX, ...
    if (upper[0] == 'R' && upper.size() >= 2 && upper[1] != '8' && upper[1] != '9' && upper[1] != '1') return 64; // RAX, etc.
    return 32;
}

// Compute REX prefix byte for x86-64.
// reg_id: the register field (ModR/M reg or opcode reg), can be nullopt
// rm_id: the ModR/M rm field or base, can be nullopt
// index_id: the SIB index field, can be nullopt
// is64: true for 64-bit operand size (sets REX.W)
static uint8_t compute_rex(bool is64, std::optional<uint8_t> reg_id,
                           std::optional<uint8_t> rm_id = std::nullopt,
                           std::optional<uint8_t> index_id = std::nullopt) {
    uint8_t rex = 0x40;
    if (is64) rex |= 0x08;
    if (reg_id && *reg_id >= 8) rex |= 0x04;
    if (index_id && *index_id >= 8) rex |= 0x02;
    if (rm_id && *rm_id >= 8) rex |= 0x01;
    return rex;
}

EncodedMemoryOperand encode_memory_operand32(
    const IRMemoryOperand& memory,
    uint8_t reg_field,
    uint8_t opcode,
    bool is64,
    std::vector<std::string>& errors) {
    EncodedMemoryOperand encoded;

    if (memory.base && memory.symbol) {
        errors.push_back("x86 backend does not yet support base register plus symbolic displacement");
        return encoded;
    }

    if (is64) {
        std::optional<uint8_t> base_id, idx_id;
        if (memory.base) base_id = parse_reg_id(upper_copy(*memory.base));
        if (memory.index) idx_id = parse_reg_id(upper_copy(*memory.index));
        encoded.bytes.push_back(compute_rex(true, reg_field, base_id, idx_id));
    } else {
        // 8-bit ops in 64-bit mode still need REX for R8-R15, but without REX.W
        std::optional<uint8_t> base_id, idx_id;
        if (memory.base) base_id = parse_reg_id(upper_copy(*memory.base));
        if (memory.index) idx_id = parse_reg_id(upper_copy(*memory.index));
        bool needs_rex = (base_id && *base_id >= 8) || (idx_id && *idx_id >= 8) || reg_field >= 8;
        if (needs_rex)
            encoded.bytes.push_back(compute_rex(false, reg_field, base_id, idx_id));
    }
    encoded.bytes.push_back(opcode);

    auto emit_disp8 = [&](uint8_t modrm, int8_t disp) {
        encoded.bytes.push_back(modrm);
        encoded.displacement_offset = encoded.bytes.size();
        encoded.displacement_size = 1;
        encoded.bytes.push_back(static_cast<uint8_t>(disp));
    };

    auto emit_disp32 = [&](uint8_t modrm, int32_t disp) {
        encoded.bytes.push_back(modrm);
        encoded.displacement_offset = encoded.bytes.size();
        encoded.displacement_size = 4;
        append_i32(encoded.bytes, disp);
    };

    auto sib_byte = [](uint8_t scale, uint8_t idx, uint8_t base) -> uint8_t {
        uint8_t s = 0;
        if (scale == 2) s = 1;
        else if (scale == 4) s = 2;
        else if (scale == 8) s = 3;
        return (s << 6) | ((idx & 0x7) << 3) | (base & 0x7);
    };

    // Symbol-only memory (no base, no index)
    if (memory.symbol && !memory.base && !memory.index) {
        encoded.bytes.push_back(static_cast<uint8_t>((0b00 << 6) | ((reg_field & 0x7) << 3) | 0b101));
        encoded.displacement_offset = encoded.bytes.size();
        encoded.displacement_size = 4;
        append_i32(encoded.bytes, static_cast<int32_t>(memory.displacement));
        encoded.has_symbol_relocation = true;
        encoded.relocation_symbol = *memory.symbol;
        encoded.relocation_addend = memory.displacement - (is64 ? 4 : 0);
        encoded.is_pc_relative = is64;
        return encoded;
    }

    // Symbol + index (no base): [symbol + index*scale + displacement]
    if (memory.symbol && !memory.base && memory.index) {
        auto idx_id = parse_reg_id(upper_copy(*memory.index));
        if (!idx_id) { errors.push_back("unknown index register"); return encoded; }
        uint8_t scale_val = memory.scale ? static_cast<uint8_t>(memory.scale) : 1;
        uint8_t sib = sib_byte(scale_val, *idx_id, 5); // base=5 (no base with disp32)
        encoded.bytes.push_back(static_cast<uint8_t>((0b00 << 6) | ((reg_field & 0x7) << 3) | 0b100));
        encoded.bytes.push_back(sib);
        encoded.displacement_offset = encoded.bytes.size();
        encoded.displacement_size = 4;
        append_i32(encoded.bytes, static_cast<int32_t>(memory.displacement));
        encoded.has_symbol_relocation = true;
        encoded.relocation_symbol = *memory.symbol;
        encoded.relocation_addend = memory.displacement - (is64 ? 4 : 0);
        encoded.is_pc_relative = is64;
        return encoded;
    }

    // Indexed addressing: [base + index*scale + disp] or [index*scale + disp]
    if (memory.index) {
        const auto idx = parse_reg_id(upper_copy(*memory.index));
        if (!idx) { errors.push_back("unsupported index register"); return encoded; }

        const bool has_base = memory.base.has_value();
        uint8_t base_id = 5; // default: no base
        if (has_base) {
            const auto b = parse_reg_id(upper_copy(*memory.base));
            if (!b) { errors.push_back("unsupported base register"); return encoded; }
            base_id = *b & 0x7;
        }

        const uint8_t sib = sib_byte(memory.scale, *idx, base_id);
        const uint8_t modrm_base = static_cast<uint8_t>((0b00 << 6) | ((reg_field & 0x7) << 3) | 0b100);
        const int64_t disp = memory.displacement;

        // No base register: must use mod=00 with disp32
        if (!has_base) {
            encoded.bytes.push_back(modrm_base);
            encoded.bytes.push_back(sib);
            encoded.displacement_offset = encoded.bytes.size();
            encoded.displacement_size = 4;
            append_i32(encoded.bytes, static_cast<int32_t>(disp));
            return encoded;
        }

        // Special: EBP as base in SIB requires disp even for disp=0
        const bool base_is_ebp = has_base && base_id == 5;

        if (disp == 0 && !base_is_ebp) {
            encoded.bytes.push_back(modrm_base);
            encoded.bytes.push_back(sib);
        } else if (fits_i8(disp)) {
            encoded.bytes.push_back(static_cast<uint8_t>((0b01 << 6) | ((reg_field & 0x7) << 3) | 0b100));
            encoded.bytes.push_back(sib);
            encoded.displacement_offset = encoded.bytes.size();
            encoded.displacement_size = 1;
            encoded.bytes.push_back(static_cast<uint8_t>(static_cast<int8_t>(disp)));
        } else {
            encoded.bytes.push_back(static_cast<uint8_t>((0b10 << 6) | ((reg_field & 0x7) << 3) | 0b100));
            encoded.bytes.push_back(sib);
            encoded.displacement_offset = encoded.bytes.size();
            encoded.displacement_size = 4;
            append_i32(encoded.bytes, static_cast<int32_t>(disp));
        }
        return encoded;
    }

    // Base-only addressing (no index)
    if (!memory.base) {
        errors.push_back("x86 backend requires a base register, index, or symbol for memory operand");
        return encoded;
    }

    const auto base = parse_reg_id(upper_copy(*memory.base));
    if (!base) {
        errors.push_back("x86 backend does not support that base register in memory operand");
        return encoded;
    }

    const int64_t disp = memory.displacement;
    // rm is 3 bits: R8-R15 alias onto 0-7 with REX.B. Special cases forced
    // by the encoding: R12/RSP (rm=4) always needs a SIB byte; R13/RBP
    // (rm=5) and R14/R15-style bases landing on rm=6 need an explicit
    // displacement in mod=00 — use mod=01 with disp8=0.
    const bool needs_sib = (*base & 0x7) == 4;
    const uint8_t rm_field = *base & 0x7;
    // mod=00,rm=101 is disp32 (RIP-relative) — RBP/R13 (rm=5) needs mod=01
    // with disp8=0. R12/RSP (rm=4) uses a SIB byte whose base may be any
    // register, so mod=00 without displacement is fine.
    const bool force_disp0 = (disp == 0) && (*base != 5) && rm_field == 6;

    if ((disp == 0 && !force_disp0 && *base != 5) || force_disp0) {
        if (needs_sib) {
            // SIB: base in bits 0-2, index=100 (none)
            encoded.bytes.push_back(static_cast<uint8_t>((0b00 << 6) | ((reg_field & 0x7) << 3) | 0b100));
            encoded.bytes.push_back(static_cast<uint8_t>(0x20 | rm_field));
            return encoded;
        }
        uint8_t mod = force_disp0 ? 0b01 : 0b00;
        encoded.bytes.push_back(static_cast<uint8_t>((mod << 6) | ((reg_field & 0x7) << 3) | rm_field));
        if (force_disp0) encoded.bytes.push_back(0);
        return encoded;
    }

    if (fits_i8(disp)) {
        emit_disp8(static_cast<uint8_t>((0b01 << 6) | ((reg_field & 0x7) << 3) | rm_field), static_cast<int8_t>(disp));
        if (needs_sib) encoded.bytes.insert(encoded.bytes.end() - 1, 0x24);
        return encoded;
    }

    emit_disp32(static_cast<uint8_t>((0b10 << 6) | ((reg_field & 0x7) << 3) | rm_field), static_cast<int32_t>(disp));
    if (needs_sib) encoded.bytes.insert(encoded.bytes.end() - 4, 0x24);
    return encoded;
}

} // namespace

X86Backend::X86Backend(X86BackendMode mode, X86ObjectFormat object_format)
    : mode_(mode), object_format_(object_format) {}

IRTarget X86Backend::target() const {
    return mode_ == X86BackendMode::X86_32 ? IRTarget::X86Elf32 : IRTarget::X86Elf64;
}

BackendArtifact X86Backend::emit(const IRProgram& program_in) {
    BackendArtifact artifact;
    std::vector<uint8_t> text_bytes;
    std::unordered_map<uint64_t, uint64_t> text_offset_map;

    // Resolve .equ constants into immediate operands once, up front: both
    // the sizing pass and the encode pass then see real immediates, and
    // forms like `MOV WORD [mem], KBD_MASK` size and encode correctly.
    IRProgram resolved_program = program_in;
    {
        const auto& eq = program_in.equ_constants;
        for (auto& inst : resolved_program.instructions) {
            for (auto& op : inst.operands) {
                if (op.kind == IROperandKind::Symbol) {
                    auto it = eq.find(std::get<IRSymbolOperand>(op.value).name);
                    if (it != eq.end()) {
                        // Assign the alternative directly: the current
                        // alternative always differs here (Symbol -> Immediate),
                        // so variant::operator=(T&&) destroys and reconstructs
                        // instead of move-assigning through the optional-bearing
                        // alternatives (which trips a GCC 13 LTO
                        // -Wmaybe-uninitialized false positive in libstdc++) .
                        op.value = IRImmediateOperand{it->second};
                        op.kind = IROperandKind::Immediate;
                    }
                }
            }
        }
    }
    const IRProgram& program = resolved_program;

    // Collect function entry instruction indices
    std::unordered_map<uint64_t, std::string> function_entries; // instruction_index -> name
    for (const auto& symbol : program.symbols) {
        if (symbol.abi_function && symbol.defined && symbol.section == IRSectionKind::Text) {
            // The entry point (e.g. _start) is invoked by the kernel, not via CALL,
            // so it must not receive a frame-pointer prologue or LEAVE epilogue —
            // there is no return address to unwind to.
            if (symbol.name == program.entry_symbol) continue;
            // Find the instruction index at this symbol's logical offset
            for (size_t idx = 0; idx < program.instructions.size(); ++idx) {
                if (program.instructions[idx].section == IRSectionKind::Text) {
                    // Logical offset is instruction count before this one in text
                    size_t logical_offset = 0;
                    for (size_t j = 0; j < idx; ++j)
                        if (program.instructions[j].section == IRSectionKind::Text) ++logical_offset;
                    if (logical_offset == symbol.offset) {
                        function_entries[idx] = symbol.name;
                        break;
                    }
                }
            }
        }
    }

    // Track function state for epilogue insertion
    // Precompute which function (if any) each instruction belongs to.
    // This replaces the old leaky `in_function` bool that never reset,
    // causing LEAVE to be emitted for RETs in non-function code.
    std::unordered_map<uint64_t, std::string> instruction_function;
    {
        // A function whose body already establishes its own frame
        // (PUSH EBP followed by MOV EBP,ESP as the first two
        // instructions) must not also receive the injected prologue and
        // LEAVE: the doubled PUSH/POP leaves the return address one slot
        // off, so RET jumps into the saved EBP value. Hand-written
        // CALL targets use explicit frames; compiler-generated code
        // relies on the injection instead.
        auto has_explicit_frame = [&](uint64_t entry_idx) {
            const auto& first = program.instructions[entry_idx];
            const auto& second_ok = entry_idx + 1 < program.instructions.size()
                ? std::optional<const IRInstruction*>(std::addressof(program.instructions[entry_idx + 1]))
                : std::nullopt;
            if (first.section != IRSectionKind::Text || first.mnemonic != "PUSH") return false;
            if (!first.operands.empty() && first.operands[0].kind == IROperandKind::Register) {
                const auto& r = std::get<IRRegisterOperand>(first.operands[0].value).name;
                if (r != "EBP" && r != "RBP") return false;
            } else {
                return false;
            }
            if (!second_ok) return false;
            const auto& mov = **second_ok;
            if (mov.section != IRSectionKind::Text || mov.mnemonic != "MOV" ||
                mov.operands.size() != 2 ||
                mov.operands[0].kind != IROperandKind::Register ||
                mov.operands[1].kind != IROperandKind::Register) return false;
            const auto& d = std::get<IRRegisterOperand>(mov.operands[0].value).name;
            const auto& s = std::get<IRRegisterOperand>(mov.operands[1].value).name;
            return (d == "EBP" || d == "RBP") && (s == "ESP" || s == "RSP");
        };
        std::unordered_map<uint64_t, std::string> explicit_frame_entries;
        for (const auto& [entry_idx, fname] : function_entries) {
            if (has_explicit_frame(entry_idx)) explicit_frame_entries[entry_idx] = fname;
        }
        for (const auto& [entry_idx, fname] : explicit_frame_entries) {
            function_entries.erase(entry_idx);
        }

        // A function's extent ends at its own FIRST RET. Multi-ret
        // functions leave later rets without the LEAVE — the VM's extern
        // shim re-establishes the frame per call, so the imbalance is
        // harmless there — whereas extending the extent to "the next
        // entry, or end of text" made ONE framed function shift every
        // label after it (each ret gained an epilogue the sizing of the
        // following labels never saw).
        for (const auto& [entry_idx, fname] : function_entries) {
            for (size_t i = entry_idx; i < program.instructions.size(); ++i) {
                if (program.instructions[i].section != IRSectionKind::Text) continue;
                instruction_function[i] = fname;
                if (program.instructions[i].mnemonic == "RET") break;
            }
        }
    }
    auto in_any_function = [&](uint64_t idx) { return instruction_function.count(idx) > 0; };

    const size_t prologue_size = is_64bit_mode() ? 4 : 3;  // PUSH EBP + MOV EBP,ESP (or RBP variant)
    const size_t epilogue_size = is_64bit_mode() ? 2 : 1;  // LEAVE (REX.W + 0xC9 in 64-bit)

    // Sizing pass: measure each instruction's EXACT encoded size by encoding
    // it (encode_instruction is pure). Estimates that under/over-count shift
    // every later label — the source of subtle code corruption — so the
    // reservation must use real lengths, never guesses. Forward symbol
    // references resolve to a placeholder (same length) during sizing.
    std::unordered_map<std::string, uint64_t> text_symbol_offsets_dummy;
    std::unordered_map<std::string, int64_t> empty_equ;
    for (size_t instruction_index = 0; instruction_index < program.instructions.size(); ++instruction_index) {
        size_t base_size = 0;
        if (function_entries.count(instruction_index)) {
            base_size += prologue_size;
        }
        text_offset_map[static_cast<uint64_t>(instruction_index)] = text_bytes.size() + base_size;
        auto probe = encode_instruction(program.instructions[instruction_index],
                                        text_bytes.size() + base_size,
                                        text_symbol_offsets_dummy,
                                        empty_equ, artifact.errors, artifact.warnings);
        if (!artifact.ok()) return artifact;
        size_t real_size = probe.bytes.size();
        if (in_any_function(instruction_index) && program.instructions[instruction_index].mnemonic == "RET") {
            real_size += epilogue_size;
        }
        text_bytes.resize(text_bytes.size() + real_size + base_size);
    }

    text_bytes.clear();

    // Save original IR symbol offsets before adjust_program replaces them
    std::unordered_map<std::string, uint64_t> orig_symbol_offsets;
    for (auto& sym : program.symbols)
        orig_symbol_offsets[sym.name] = sym.offset;

    if (getenv("DASM_SIZE_DEBUG")) {
        for (const auto& [idx, off] : text_offset_map)
            fprintf(stderr, "[map] idx=%zu off=%llu\n", idx, (unsigned long long)off);
        for (const auto& sym : program.symbols)
            if (sym.section == IRSectionKind::Text && sym.defined)
                fprintf(stderr, "[labels] %s logical=%zu\n", sym.name.c_str(), sym.offset);
    }
    auto adjusted_program = adjust_program_for_encoded_text(program, text_offset_map);

    // Function symbol offsets from the sizing map: values already include
    // the injected prologue (map value = prologue start for framed entries),
    // so no second subtraction — that pointed 3 bytes before the prologue.
    for (auto& symbol : adjusted_program.symbols) {
        if (symbol.abi_function && symbol.defined && symbol.section == IRSectionKind::Text) {
            auto orig = orig_symbol_offsets.find(symbol.name);
            if (orig != orig_symbol_offsets.end()) {
                auto it = text_offset_map.find(orig->second);  // use original IR index
                if (it != text_offset_map.end())
                    symbol.offset = it->second;
            }
        }
    }

    std::unordered_map<std::string, uint64_t> text_symbol_offsets;
    for (const auto& symbol : adjusted_program.symbols) {
        if (symbol.defined && symbol.section == IRSectionKind::Text) {
            uint64_t offset = symbol.offset;
            text_symbol_offsets[symbol.name] = offset;
        }
    }

    // Logical text instruction index -> symbol names defined there. During
    // emission each name records the byte offset where its instruction
    // actually lands, so intra-text control flow resolves against the real
    // layout rather than the sizing estimate.
    std::unordered_map<uint64_t, std::vector<std::string>> labels_at_instruction;
    for (const auto& symbol : program.symbols) {
        if (!symbol.defined || symbol.section != IRSectionKind::Text) continue;
        labels_at_instruction[symbol.offset].push_back(symbol.name);
    }

    // Encoded displacement sites that reference a text symbol
    // (CALL/JMP/Jcc to a label defined in this program). Each entry patches
    // 4 bytes at (instruction_start + displacement_offset) with
    // symbol_offset - (instruction_start + size), both measured in EMITTED
    // bytes — the emission layout is the single source of truth.
    struct TextBranchFixup {
        std::string symbol;
        size_t disp_site = 0;     // byte offset of the rel32 within text_bytes
        size_t next_site = 0;     // byte offset just past the rel32
    };
    std::vector<TextBranchFixup> text_branch_fixups;

    std::vector<IRRelocation> text_relocations;

    for (size_t instruction_index = 0; instruction_index < program.instructions.size(); ++instruction_index) {
        const auto& instruction = program.instructions[instruction_index];
        if (instruction.section != IRSectionKind::Text) {
            artifact.errors.push_back("x86 backend only supports .text instructions right now");
            return artifact;
        }

        // Record every text label defined at this instruction: the byte
        // offset here IS its final address in the emitted image.
        auto label_it = labels_at_instruction.find(static_cast<uint64_t>(instruction_index));
        if (label_it != labels_at_instruction.end()) {
            for (const auto& name : label_it->second) {
                if (getenv("DASM_LABEL_DEBUG"))
                    fprintf(stderr, "[label] %s at instr=%llu byte=%llu\n", name.c_str(),
                            (unsigned long long)instruction_index, (unsigned long long)text_bytes.size());
                text_symbol_offsets[name] = text_bytes.size();
                artifact.symbol_offsets[name] = text_bytes.size();
            }
        }

        // Emit prologue at function entry
        if (function_entries.count(instruction_index)) {
            if (is_64bit_mode()) {
                // PUSH RBP (55) + MOV RBP, RSP (48 89 E5)
                text_bytes.push_back(0x55);
                text_bytes.push_back(0x48);
                text_bytes.push_back(0x89);
                text_bytes.push_back(0xE5);
            } else {
                // PUSH EBP (55) + MOV EBP, ESP (89 E5)
                text_bytes.push_back(0x55);
                text_bytes.push_back(0x89);
                text_bytes.push_back(0xE5);
            }
            auto& name = function_entries[static_cast<uint64_t>(instruction_index)];
            artifact.symbol_offsets[name] = text_bytes.size() - prologue_size;
        }

        // Emit epilogue (LEAVE) before RET — only for RETs inside functions
        if (in_any_function(instruction_index) && instruction.mnemonic == "RET") {
            if (is_64bit_mode()) text_bytes.push_back(0x48); // REX.W for 64-bit LEAVE
            text_bytes.push_back(0xC9); // LEAVE
        }

        // The instruction encodes at its true byte position; intra-text
        // branch displacements resolved during encoding may still be stale
        // (a forward label), so record the emitted site for post-patching.
        const auto instruction_offset = text_bytes.size();
        if (getenv("DASM_EMIT_DEBUG") && instruction_offset >= 10400 && instruction_offset <= 10560)
            fprintf(stderr, "[emit] instr=%zu off=%zu %s\n", instruction_index, (size_t)instruction_offset, instruction.mnemonic.c_str());

        auto encoded = encode_instruction(instruction, instruction_offset, text_symbol_offsets, adjusted_program.equ_constants, artifact.errors, artifact.warnings);
        if (!artifact.ok()) {
            return artifact;
        }

        // Intra-text branch: whether encoding resolved it now or left a
        // placeholder relocation, patch it after emission with real offsets.
        const std::string mnemonic_upper = upper_copy(instruction.mnemonic);
        const bool is_branch = mnemonic_upper == "CALL" || mnemonic_upper == "JMP" || jcc_opcode(mnemonic_upper).has_value();
        if (is_branch && instruction.operands.size() == 1 &&
            instruction.operands[0].kind == IROperandKind::Symbol &&
            text_symbol_offsets.count(std::get<IRSymbolOperand>(instruction.operands[0].value).name)) {
            const size_t prefix = mnemonic_upper == "CALL" || mnemonic_upper == "JMP" ? 1 : 2;
            if (encoded.bytes.size() == prefix + 4) {
                text_branch_fixups.push_back({std::get<IRSymbolOperand>(instruction.operands[0].value).name,
                                              instruction_offset + prefix,
                                              instruction_offset + prefix + 4});
            }
        }

        text_relocations.insert(text_relocations.end(), encoded.relocations.begin(), encoded.relocations.end());
        text_bytes.insert(text_bytes.end(), encoded.bytes.begin(), encoded.bytes.end());
    }

    // Patch intra-text branch displacements against the final layout. No
    // .rel.text entry is needed: the target is local to this object.
    for (const auto& fixup : text_branch_fixups) {
        auto target = text_symbol_offsets.find(fixup.symbol);
        if (getenv("DASM_FIXUP_DEBUG"))
            fprintf(stderr, "[fixup] %s disp_site=%zu next_site=%zu target=%llu\n",
                    fixup.symbol.c_str(), fixup.disp_site, fixup.next_site,
                    target == text_symbol_offsets.end() ? 0llu : (unsigned long long)target->second);
        if (target == text_symbol_offsets.end()) continue;
        const int64_t rel = static_cast<int64_t>(target->second) - static_cast<int64_t>(fixup.next_site);
        const uint32_t raw = static_cast<uint32_t>(rel);
        for (size_t b = 0; b < 4; ++b)
            text_bytes[fixup.disp_site + b] = static_cast<uint8_t>((raw >> (b * 8)) & 0xFF);
    }

    // Data records filed under .text (DB/.dd/... between instructions) are
    // not emitted by this backend — say so instead of dropping them silently.
    for (const auto& record : program.data_records) {
        if (record.section == IRSectionKind::Text) {
            artifact.warnings.push_back("warning: data record '" + record.directive +
                                        "' at line " + std::to_string(record.line) +
                                        " ignored in .text — the x86 backend emits instructions only; "
                                        "move it to .data/.rodata");
        }
    }

    if (mode_ == X86BackendMode::X86_32) {
        // The emitted .text layout is the ground truth: every text
        // symbol's offset must be its EMISSION byte offset before the
        // object writer bakes it into the symtab. The estimate-based
        // offsets desync once any instruction's emitted size differs
        // from the sizing pass (e.g. auto frame prologues), and every
        // later PC32 relocation then lands off by the drift.
        for (auto& sym : adjusted_program.symbols) {
            if (!sym.defined || sym.section != IRSectionKind::Text) continue;
            auto it = artifact.symbol_offsets.find(sym.name);
            if (it != artifact.symbol_offsets.end())
                sym.offset = it->second;
        }
        ELF32ObjectWriter writer;
        if (object_format_ == X86ObjectFormat::COFF) {
            artifact.errors.push_back("COFF output requires the x86-64 backend mode");
            return artifact;
        }
        artifact.bytes = writer.write_object(adjusted_program, artifact.errors, &text_bytes, &text_relocations);
        return artifact;
    }

    // The emitted .text layout is the ground truth here too (same
    // reasoning as the X86_32 path): the sizing-estimate offsets desync
    // once any instruction's emitted size differs from the estimate, and
    // both the symtab entries and the deferred PC32 relocations would
    // then bake in drifted addresses.
    for (auto& sym : adjusted_program.symbols) {
        if (!sym.defined || sym.section != IRSectionKind::Text) continue;
        auto it = artifact.symbol_offsets.find(sym.name);
        if (it != artifact.symbol_offsets.end())
            sym.offset = it->second;
    }
    if (object_format_ == X86ObjectFormat::COFF) {
        COFF64ObjectWriter writer;
        artifact.bytes = writer.write_object(adjusted_program, artifact.errors, &text_bytes, &text_relocations);
        return artifact;
    }
    ELF64ObjectWriter writer;
    artifact.bytes = writer.write_object(adjusted_program, artifact.errors, &text_bytes, &text_relocations);
    return artifact;
}

BackendArtifact X86Backend::emit_executable(const IRProgram& program) {
    if (object_format_ == X86ObjectFormat::COFF) {
        // The executable emitters produce ELF images only; COFF image output
        // is slice 3 (native PE). The --shared path consumes the relocatable
        // .obj via the platform linker instead.
        BackendArtifact artifact;
        artifact.errors.push_back("COFF executable output is not supported (relocatable .obj only; link with the platform linker)");
        return artifact;
    }

    auto reloc = emit(program);
    if (!reloc.ok()) return reloc;

    // Build line entries from program instructions for DWARF
    std::vector<Assembler::LineEntry> line_entries;
    if (Config::debug_info) {
        size_t offset = 0;
        for (const auto& instr : program.instructions) {
            if (instr.section == IRSectionKind::Text && instr.line > 0) {
                line_entries.push_back({offset, static_cast<uint32_t>(instr.line)});
            }
            offset += 4;  // approximate
        }
    }

    std::vector<std::string> errs;
    std::vector<uint8_t> exe;

    // Create corrected program with actual byte offsets from emit(). Every
    // defined text symbol must carry its EMITTED byte offset — the entry
    // point (not an abi_function) is read by the executable writers, and a
    // stale logical offset makes execution start mid-instruction.
    IRProgram corrected = program;
    for (auto& sym : corrected.symbols) {
        if (!sym.defined || sym.section != IRSectionKind::Text) continue;
        auto it = reloc.symbol_offsets.find(sym.name);
        if (it != reloc.symbol_offsets.end())
            sym.offset = it->second;
    }
    // The ELF entry must be the emission-time address of _start.
    {
        auto it = reloc.symbol_offsets.find("_start");
        if (it != reloc.symbol_offsets.end())
            for (auto& sym : corrected.symbols)
                if (sym.name == "_start" && sym.defined) { sym.offset = it->second; break; }
    }

    if (is_64bit_mode()) {
        exe = make_elf64_executable(reloc.bytes, corrected, errs, &line_entries, "", Config::shared_library);
    } else {
        exe = make_elf32_executable(&reloc.symbol_offsets, reloc.bytes, corrected, errs);
    }
    if (!errs.empty()) {
        reloc.errors.insert(reloc.errors.end(), errs.begin(), errs.end());
        return reloc;
    }
    reloc.bytes = exe;
    return reloc;
}

std::optional<uint8_t> X86Backend::encode_register_id(const std::string& name) const {
    return parse_reg_id(upper_copy(name));
}

size_t compute_memory_operand_size(const IRMemoryOperand& mem, std::vector<std::string>& errors) {
    if (mem.symbol && !mem.base && !mem.index) {
        return 6; // opcode + modrm + disp32
    }
    if (mem.index) {
        // Indexed: opcode + modrm + sib + disp
        size_t size = 3; // opcode + modrm + sib
        if (!mem.base) {
            return size + 4; // no base → always disp32
        }
        const auto b = parse_reg_id(upper_copy(*mem.base));
        if (!b) { errors.push_back("bad base register"); return 0; }
        if (mem.displacement == 0 && *b != 5) return size;
        return size + (fits_i8(mem.displacement) ? 1 : 4);
    }
    if (!mem.base) {
        errors.push_back("x86 backend requires a base register for memory operand");
        return 0;
    }
    const auto base = parse_reg_id(upper_copy(*mem.base));
    if (!base) {
        errors.push_back("x86 backend does not support that base register in memory operand");
        return 0;
    }
    size_t size = 2; // opcode + modrm
    if (*base == 4) size += 1; // SIB
    if (mem.displacement == 0 && *base != 5) return size;
    return size + (fits_i8(mem.displacement) ? 1 : 4);
}

size_t X86Backend::estimate_instruction_size(const IRInstruction& instruction, std::vector<std::string>& errors) const {
    const std::string mnemonic = upper_copy(instruction.mnemonic);

    if (mnemonic == "NOP" || mnemonic == "RET") {
        return 1;
    }

    if (mnemonic == "INT") {
        return 2;
    }

    // EFLAGS/all-register stack ops, IRET, task-register and far forms
    if (mnemonic == "PUSHF" || mnemonic == "PUSHFD" || mnemonic == "POPF" ||
        mnemonic == "POPFD" || mnemonic == "PUSHA" || mnemonic == "PUSHAD" ||
        mnemonic == "POPA" || mnemonic == "POPAD" || mnemonic == "IRET" ||
        mnemonic == "IRETD") {
        return 1;
    }

    if (mnemonic == "LTR" || mnemonic == "LLDT" || mnemonic == "STR" ||
        mnemonic == "VERR" || mnemonic == "VERW") {
        return 3; // 0F 00 /x modrm
    }

    if (mnemonic == "JMPF" || mnemonic == "CALLF") {
        return 7; // opcode + imm32 + imm16 (offset may be a label)
    }

    if (mnemonic == "CALL" || mnemonic == "JMP") {
        // Register-indirect: CALL reg / JMP reg (2 bytes)
        if (instruction.operands.size() == 1 &&
            instruction.operands[0].kind == IROperandKind::Register) {
            const auto reg = encode_register_id(std::get<IRRegisterOperand>(instruction.operands[0].value).name);
            if (!reg) { errors.push_back("bad register"); return 0; }
            return 2;
        }
        // Memory-indirect: CALL [mem] / JMP [mem]
        if (instruction.operands.size() == 1 &&
            instruction.operands[0].kind == IROperandKind::Memory) {
            return (is_64bit_mode() ? 1 : 0) + compute_memory_operand_size(std::get<IRMemoryOperand>(instruction.operands[0].value), errors);
        }
        return 5;
    }

    if (jcc_opcode(mnemonic)) {
        return 6;
    }

    if (mnemonic == "MOV") {
        if (instruction.operands.size() != 2) {
            errors.push_back("x86 backend expects MOV with two operands");
            return 0;
        }

        const auto& dst = instruction.operands[0];
        const auto& src = instruction.operands[1];
        if (dst.kind == IROperandKind::Register && src.kind == IROperandKind::Immediate) {
            // 64-bit: rex + 0xC7 + modrm + 4 bytes = 7
            return is_64bit_mode() ? 7 : 5;
        }

        if (dst.kind == IROperandKind::Register && src.kind == IROperandKind::Symbol) {
            // 64-bit movabs: REX.W + B8+reg + 8 bytes; 32-bit: B8+reg + imm32
            return is_64bit_mode() ? 10 : 5;
        }

        if (dst.kind == IROperandKind::Register && src.kind == IROperandKind::Register) {
            return is_64bit_mode() ? 3 : 2;
        }

        if (dst.kind == IROperandKind::Register && src.kind == IROperandKind::Memory) {
            const auto& mem = std::get<IRMemoryOperand>(src.value);
            if (mem.symbol && !mem.base && !mem.index) {
                int opsize = operand_size_from_reg(std::get<IRRegisterOperand>(dst.value).name);
                bool has_rex = is_64bit_mode() && opsize >= 32;
                return (has_rex ? 7 : 6);
            }
            return (is_64bit_mode() ? 1 : 0) + compute_memory_operand_size(mem, errors);
        }

        if (dst.kind == IROperandKind::Memory && src.kind == IROperandKind::Register) {
            const auto& mem = std::get<IRMemoryOperand>(dst.value);
            if (mem.symbol && !mem.base && !mem.index) {
                int opsize = operand_size_from_reg(std::get<IRRegisterOperand>(src.value).name);
                bool has_rex = is_64bit_mode() && opsize >= 32;
                return (has_rex ? 7 : 6);
            }
            return (is_64bit_mode() ? 1 : 0) + compute_memory_operand_size(mem, errors);
        }

        if (dst.kind == IROperandKind::Memory && src.kind == IROperandKind::Symbol) {
            // MOV [mem], <symbol>: the symbol becomes an immediate at
            // encode time; size by the declared width (32 when unsized).
            const auto& mem = std::get<IRMemoryOperand>(dst.value);
            size_t size = (is_64bit_mode() ? 1 : 0);
            if (mem.base || mem.index) {
                size += compute_memory_operand_size(mem, errors);
            } else {
                size += 5; // opcode + mod=00 rm=101 + disp32
            }
            const uint8_t width = mem.width_bits ? static_cast<uint8_t>(*mem.width_bits) : 0;
            if (width == 16) return size + 1 /* 0x66 */ + 2;
            if (width == 8) return size + 1;
            return size + 4;
        }
        if (dst.kind == IROperandKind::Memory && src.kind == IROperandKind::Immediate) {
            const auto& mem = std::get<IRMemoryOperand>(dst.value);
            // Symbol-only operands encode as opcode + mod=00,rm=101 + disp32.
            if (mem.symbol && !mem.base && !mem.index) {
                size_t size = 6; // opcode + modrm + disp32 (mod=00 rm=101)
                const uint8_t width = mem.width_bits ? static_cast<uint8_t>(*mem.width_bits) : 0;
                if (width == 16) return size + 1 /* 0x66 */ + 2;
                if (width == 8) return size + 1;
                if (width == 32) return size + 4;
                const int64_t imm = std::get<IRImmediateOperand>(src.value).value;
                return size + (fits_i8(imm) ? 1 : 4);
            }
            if (mem.index) {
                errors.push_back("x86 backend does not yet support MOV [mem], imm with index");
                return 0;
            }
            if (!mem.base) {
                errors.push_back("x86 backend requires a base register for MOV [mem], imm");
                return 0;
            }
            const auto base = encode_register_id(*mem.base);
            if (!base) { errors.push_back("bad base register"); return 0; }
            size_t size = 2;
            if (*base == 4) size += 1;
            if (mem.displacement == 0 && *base != 5) { /* no extra */ }
            else size += fits_i8(mem.displacement) ? 1 : 4;
            // Immediate width mirrors the encoder: an explicit WORD adds a
            // 0x66 prefix and a 16-bit immediate; DWORD/forced-C7 forms use
            // imm32; BYTE and unsized-small use imm8.
            const uint8_t width = mem.width_bits ? static_cast<uint8_t>(*mem.width_bits) : 0;
            if (width == 16) return size + 1 /* 0x66 */ + 2;
            if (width == 8) return size + 1;
            if (width == 32) return size + 4;
            const int64_t imm = std::get<IRImmediateOperand>(src.value).value;
            return size + (fits_i8(imm) ? 1 : 4);
        }
    }

    if (mnemonic == "PUSH" || mnemonic == "POP") {
        if (instruction.operands.size() != 1) {
            errors.push_back("x86 backend expects " + instruction.mnemonic + " with one operand");
            return 0;
        }
        if (instruction.operands[0].kind == IROperandKind::Register) {
            const std::string name = std::get<IRRegisterOperand>(instruction.operands[0].value).name;
            if (is_segment_register(name)) {
                const int id = segment_register_id(name);
                // PUSH FS/GS are two-byte (0F A0/0F A9); the rest are one byte.
                // POP CS is rejected by the encoder; size 2 keeps the map stable.
                return (id == 4 || id == 5 || (mnemonic == "POP" && id == 1)) ? 2 : 1;
            }
            return 1;
        }
        if (instruction.operands[0].kind == IROperandKind::Immediate) {
            const auto imm = std::get<IRImmediateOperand>(instruction.operands[0].value).value;
            return fits_i8(imm) ? 2 : 5;
        }
        if (instruction.operands[0].kind == IROperandKind::Memory)
            return (is_64bit_mode() ? 1 : 0) + compute_memory_operand_size(std::get<IRMemoryOperand>(instruction.operands[0].value), errors);
        errors.push_back("x86 backend expects " + instruction.mnemonic + " reg, imm, or [mem]");
        return 0;
    }

    if (mnemonic == "INC" || mnemonic == "DEC") {
        if (instruction.operands.size() != 1) {
            errors.push_back("x86 backend expects " + instruction.mnemonic + " with one operand");
            return 0;
        }
        if (instruction.operands[0].kind == IROperandKind::Register) {
            return is_64bit_mode() ? 3 : 1;
        }
        if (instruction.operands[0].kind == IROperandKind::Memory) {
            return (is_64bit_mode() ? 1 : 0) + compute_memory_operand_size(std::get<IRMemoryOperand>(instruction.operands[0].value), errors);
        }
    }

    if (mnemonic == "ADD") {
        if (instruction.operands.size() != 2) {
            errors.push_back("x86 backend expects ADD with two operands");
            return 0;
        }
        const auto& dst = instruction.operands[0];
        const auto& src = instruction.operands[1];
        if (dst.kind == IROperandKind::Register && src.kind == IROperandKind::Register) {
            return is_64bit_mode() ? 3 : 2;
        }
        if (dst.kind == IROperandKind::Register && src.kind == IROperandKind::Immediate) {
            const int64_t imm = std::get<IRImmediateOperand>(src.value).value;
            return (fits_i8(imm) ? 3 : 6) + (is_64bit_mode() ? 1 : 0);
        }
        if (dst.kind == IROperandKind::Memory && src.kind == IROperandKind::Register) {
            return (is_64bit_mode() ? 1 : 0) + compute_memory_operand_size(std::get<IRMemoryOperand>(dst.value), errors);
        }
        if (dst.kind == IROperandKind::Memory && src.kind == IROperandKind::Immediate) {
            const int64_t imm = std::get<IRImmediateOperand>(src.value).value;
            const size_t mem_size = compute_memory_operand_size(std::get<IRMemoryOperand>(dst.value), errors);
            if (mem_size == 0) return 0;
            return (is_64bit_mode() ? 1 : 0) + mem_size + (fits_i8(imm) ? 1 : 4);
        }
        if (dst.kind == IROperandKind::Register && src.kind == IROperandKind::Memory) {
            return (is_64bit_mode() ? 1 : 0) + compute_memory_operand_size(std::get<IRMemoryOperand>(src.value), errors);
        }
    }

    if (mnemonic == "SUB" || mnemonic == "CMP") {
        if (instruction.operands.size() != 2) {
            errors.push_back("x86 backend expects " + instruction.mnemonic + " with two operands");
            return 0;
        }
        const auto& dst = instruction.operands[0];
        const auto& src = instruction.operands[1];
        if (dst.kind == IROperandKind::Register && src.kind == IROperandKind::Register) {
            return is_64bit_mode() ? 3 : 2;
        }
        if (dst.kind == IROperandKind::Register && src.kind == IROperandKind::Immediate) {
            const int64_t imm = std::get<IRImmediateOperand>(src.value).value;
            return (fits_i8(imm) ? 3 : 6) + (is_64bit_mode() ? 1 : 0);
        }
        if (dst.kind == IROperandKind::Memory && src.kind == IROperandKind::Register) {
            return (is_64bit_mode() ? 1 : 0) + compute_memory_operand_size(std::get<IRMemoryOperand>(dst.value), errors);
        }
        if (dst.kind == IROperandKind::Memory && src.kind == IROperandKind::Immediate) {
            const int64_t imm = std::get<IRImmediateOperand>(src.value).value;
            const size_t mem_size = compute_memory_operand_size(std::get<IRMemoryOperand>(dst.value), errors);
            if (mem_size == 0) return 0;
            return (is_64bit_mode() ? 1 : 0) + mem_size + (fits_i8(imm) ? 1 : 4);
        }
        if (dst.kind == IROperandKind::Register && src.kind == IROperandKind::Memory) {
            return (is_64bit_mode() ? 1 : 0) + compute_memory_operand_size(std::get<IRMemoryOperand>(src.value), errors);
        }
    }

    if (mnemonic == "XOR" || mnemonic == "AND" || mnemonic == "OR") {
        if (instruction.operands.size() != 2) {
            errors.push_back("x86 backend expects " + instruction.mnemonic + " with two operands");
            return 0;
        }
        const auto& dst = instruction.operands[0];
        const auto& src = instruction.operands[1];
        if (dst.kind == IROperandKind::Register && src.kind == IROperandKind::Register) {
            return is_64bit_mode() ? 3 : 2;
        }
        if (dst.kind == IROperandKind::Register && src.kind == IROperandKind::Immediate) {
            const int64_t imm = std::get<IRImmediateOperand>(src.value).value;
            return (fits_i8(imm) ? 3 : 6) + (is_64bit_mode() ? 1 : 0);
        }
        if (dst.kind == IROperandKind::Memory && src.kind == IROperandKind::Register) {
            return (is_64bit_mode() ? 1 : 0) + compute_memory_operand_size(std::get<IRMemoryOperand>(dst.value), errors);
        }
        if (dst.kind == IROperandKind::Memory && src.kind == IROperandKind::Immediate) {
            const int64_t imm = std::get<IRImmediateOperand>(src.value).value;
            const size_t mem_size = compute_memory_operand_size(std::get<IRMemoryOperand>(dst.value), errors);
            if (mem_size == 0) return 0;
            return (is_64bit_mode() ? 1 : 0) + mem_size + (fits_i8(imm) ? 1 : 4);
        }
        if (dst.kind == IROperandKind::Register && src.kind == IROperandKind::Memory) {
            return (is_64bit_mode() ? 1 : 0) + compute_memory_operand_size(std::get<IRMemoryOperand>(src.value), errors);
        }
    }

    if (mnemonic == "NOT") {
        if (instruction.operands.size() != 1 ||
            instruction.operands[0].kind != IROperandKind::Register) {
            errors.push_back("x86 backend expects NOT reg");
            return 0;
        }
        return 2;
    }

    if (mnemonic == "NEG") {
        if (instruction.operands.size() != 1 ||
            instruction.operands[0].kind != IROperandKind::Register) {
            errors.push_back("x86 backend expects NEG with one operand");
            return 0;
        }
        return 2;
    }

    if (mnemonic == "TEST") {
        if (instruction.operands.size() != 2 ||
            instruction.operands[0].kind != IROperandKind::Register ||
            instruction.operands[1].kind != IROperandKind::Register) {
            errors.push_back("x86 backend expects TEST reg, reg");
            return 0;
        }
        return 2;
    }

    if (mnemonic == "SHL" || mnemonic == "SHR") {
        if (instruction.operands.size() != 2 ||
            instruction.operands[0].kind != IROperandKind::Register) {
            errors.push_back("x86 backend expects " + instruction.mnemonic + " reg, imm8 or reg, CL");
            return 0;
        }
        if (instruction.operands[1].kind == IROperandKind::Immediate) {
            return (is_64bit_mode() ? 1 : 0) + 3; // C1 /r ib
        }
        if (instruction.operands[1].kind == IROperandKind::Register) {
            return (is_64bit_mode() ? 1 : 0) + 2; // D3 /r
        }
        if (instruction.operands[1].kind == IROperandKind::Symbol) {
            return (is_64bit_mode() ? 1 : 0) + 2; // D3 /r (CL as symbol)
        }
    }

    if (mnemonic == "MUL" || mnemonic == "DIV") {
        if (instruction.operands.size() != 1 ||
            instruction.operands[0].kind != IROperandKind::Register) {
            errors.push_back("x86 backend expects " + instruction.mnemonic + " reg");
            return 0;
        }
        // F7 /r plus a REX prefix whenever the register is R8-R15 (and
        // unconditionally in 64-bit MUL/DIV, which operate on RDX:RAX).
        return 2 + (is_64bit_mode() ? 1 : 0);
    }

    if (mnemonic == "ADC" || mnemonic == "SBB") {
        if (instruction.operands.size() != 2 ||
            instruction.operands[0].kind != IROperandKind::Register ||
            instruction.operands[1].kind != IROperandKind::Register) {
            errors.push_back("x86 backend expects " + instruction.mnemonic + " reg, reg");
            return 0;
        }
        return 2;
    }

    if (mnemonic == "MOVSX" || mnemonic == "MOVZX") {
        if (instruction.operands.size() != 2 ||
            instruction.operands[0].kind != IROperandKind::Register) {
            errors.push_back("x86 backend expects " + instruction.mnemonic + " reg, reg or reg, [mem]");
            return 0;
        }
        if (instruction.operands[1].kind == IROperandKind::Memory) {
            // [REX] 0F subcode modrm/sib/disp — compute_memory_operand_size
            // counts one opcode byte; MOVSX/MOVZX replace it with the pair
            // 0F subcode (2 bytes) plus an always-present REX in 64-bit.
            return compute_memory_operand_size(std::get<IRMemoryOperand>(instruction.operands[1].value), errors)
                   - 1 + 3;
        }
        return 3; // 0F opcode + modrm
    }

    if (mnemonic == "SAL" || mnemonic == "SAR") {
        if (instruction.operands.size() != 2 ||
            instruction.operands[0].kind != IROperandKind::Register) {
            errors.push_back("x86 backend expects " + instruction.mnemonic + " reg, imm8 or reg, CL");
            return 0;
        }
        if (instruction.operands[1].kind == IROperandKind::Immediate) return (is_64bit_mode() ? 1 : 0) + 3;
        if (instruction.operands[1].kind == IROperandKind::Register) return (is_64bit_mode() ? 1 : 0) + 2;
        if (instruction.operands[1].kind == IROperandKind::Symbol) return (is_64bit_mode() ? 1 : 0) + 2;
    }

    if (mnemonic == "LOOP" || mnemonic == "LOOPE" || mnemonic == "LOOPNE") {
        if (instruction.operands.size() != 1 ||
            instruction.operands[0].kind != IROperandKind::Symbol) {
            errors.push_back("x86 backend expects " + instruction.mnemonic + " label");
            return 0;
        }
        return 2; // opcode + rel8
    }

    // Zero-operand instructions
    if (mnemonic == "CLC" || mnemonic == "STC" || mnemonic == "CMC" ||
        mnemonic == "CLD" || mnemonic == "STD" ||
        mnemonic == "CBW" || mnemonic == "CWDE" || mnemonic == "CWD" || mnemonic == "CDQ" ||
        mnemonic == "LAHF" || mnemonic == "SAHF" ||
        mnemonic == "CPUID" || mnemonic == "RDTSC" ||
        mnemonic == "SYSCALL" || mnemonic == "SYSENTER") {
        return mnemonic == "CPUID" || mnemonic == "RDTSC" ||
               mnemonic == "SYSCALL" || mnemonic == "SYSENTER" ? 2 : 1;
    }

    // REP prefix
    if (mnemonic == "REP") return 1;

    // Rotates: ROL/ROR/RCL/RCR reg, imm8 or reg, CL
    if (mnemonic == "ROL" || mnemonic == "ROR" || mnemonic == "RCL" || mnemonic == "RCR") {
        if (instruction.operands.size() != 2 ||
            instruction.operands[0].kind != IROperandKind::Register) {
            errors.push_back("x86 backend expects " + instruction.mnemonic + " reg, imm8 or reg, CL");
            return 0;
        }
        if (instruction.operands[1].kind == IROperandKind::Immediate) return (is_64bit_mode() ? 1 : 0) + 3;
        if (instruction.operands[1].kind == IROperandKind::Register) return (is_64bit_mode() ? 1 : 0) + 2;
        if (instruction.operands[1].kind == IROperandKind::Symbol) return 2;
    }

    // IDIV: same pattern as DIV
    if (mnemonic == "IDIV") {
        if (instruction.operands.size() != 1 ||
            instruction.operands[0].kind != IROperandKind::Register) {
            errors.push_back("x86 backend expects IDIV reg");
            return 0;
        }
        return 2;
    }

    // BSWAP reg
    if (mnemonic == "BSWAP") {
        if (instruction.operands.size() != 1 ||
            instruction.operands[0].kind != IROperandKind::Register) {
            errors.push_back("x86 backend expects BSWAP reg");
            return 0;
        }
        return 2; // 0F C8+reg
    }

    // XCHG reg,reg
    if (mnemonic == "XCHG") {
        if (instruction.operands.size() != 2 ||
            instruction.operands[0].kind != IROperandKind::Register ||
            instruction.operands[1].kind != IROperandKind::Register) {
            errors.push_back("x86 backend expects XCHG reg, reg");
            return 0;
        }
        return 2;
    }

    // ENTER imm16, imm8
    if (mnemonic == "ENTER") {
        if (instruction.operands.size() != 2 ||
            instruction.operands[0].kind != IROperandKind::Immediate ||
            instruction.operands[1].kind != IROperandKind::Immediate) {
            errors.push_back("x86 backend expects ENTER imm16, imm8");
            return 0;
        }
        return 4; // C8 + imm16 + imm8
    }

    // BT/BTS/BTR/BTC reg,reg
    if (mnemonic == "BT" || mnemonic == "BTS" || mnemonic == "BTR" || mnemonic == "BTC") {
        if (instruction.operands.size() != 2 ||
            instruction.operands[0].kind != IROperandKind::Register ||
            instruction.operands[1].kind != IROperandKind::Register) {
            errors.push_back("x86 backend expects " + instruction.mnemonic + " reg, reg");
            return 0;
        }
        return 3; // 0F xx /r
    }

    // CMPXCHG reg,reg — implicit AL/AX/EAX/RAX
    if (mnemonic == "CMPXCHG" || mnemonic == "XADD") {
        if (instruction.operands.size() != 2 ||
            instruction.operands[0].kind != IROperandKind::Register ||
            instruction.operands[1].kind != IROperandKind::Register) {
            errors.push_back("x86 backend expects " + instruction.mnemonic + " reg, reg");
            return 0;
        }
        return 3; // 0F xx /r
    }

    // CMOVcc reg,reg
    if (mnemonic.rfind("CMOV", 0) == 0) {
        if (instruction.operands.size() != 2 ||
            instruction.operands[0].kind != IROperandKind::Register ||
            instruction.operands[1].kind != IROperandKind::Register) {
            errors.push_back("x86 backend expects " + instruction.mnemonic + " reg, reg");
            return 0;
        }
        return 3; // 0F 4x /r
    }

    // String ops
    if (mnemonic == "MOVSB" || mnemonic == "MOVSW" || mnemonic == "MOVSD" ||
        mnemonic == "STOSB" || mnemonic == "STOSW" || mnemonic == "STOSD" ||
        mnemonic == "LODSB" || mnemonic == "LODSW" || mnemonic == "LODSD") {
        return 1; // single byte opcode (word variants get 66 prefix)
    }

    if (mnemonic.rfind("SET", 0) == 0) { // SETcc
        if (instruction.operands.size() != 1 ||
            instruction.operands[0].kind != IROperandKind::Register) {
            errors.push_back("x86 backend expects " + instruction.mnemonic + " reg8");
            return 0;
        }
        return 3; // 0F 9x C0+reg
    }

    if (mnemonic == "IMUL") {
        if (instruction.operands.size() == 1) {
            if (instruction.operands[0].kind != IROperandKind::Register) {
                errors.push_back("x86 backend expects IMUL reg, IMUL reg,reg, or IMUL reg,reg,imm");
                return 0;
            }
            return (is_64bit_mode() ? 1 : 0) + 2; // F7 /5
        }
        if (instruction.operands.size() == 2) {
            if (instruction.operands[0].kind != IROperandKind::Register ||
                instruction.operands[1].kind != IROperandKind::Register) {
                errors.push_back("x86 backend expects IMUL reg, reg");
                return 0;
            }
            return (is_64bit_mode() ? 1 : 0) + 3; // 0F AF /r
        }
        if (instruction.operands.size() == 3) {
            if (instruction.operands[0].kind != IROperandKind::Register ||
                instruction.operands[1].kind != IROperandKind::Register ||
                instruction.operands[2].kind != IROperandKind::Immediate) {
                errors.push_back("x86 backend expects IMUL reg, reg, imm");
                return 0;
            }
            const int64_t imm = std::get<IRImmediateOperand>(instruction.operands[2].value).value;
            return (is_64bit_mode() ? 1 : 0) + (fits_i8(imm) ? 3 : 6); // 6B /r ib or 69 /r id
        }
    }

    if (mnemonic == "LEA") {
        if (instruction.operands.size() != 2 ||
            instruction.operands[0].kind != IROperandKind::Register ||
            instruction.operands[1].kind != IROperandKind::Memory) {
            errors.push_back("x86 backend expects LEA reg, [mem]");
            return 0;
        }
        const auto& mem = std::get<IRMemoryOperand>(instruction.operands[1].value);
        if (mem.symbol && !mem.base && !mem.index) {
            return is_64bit_mode() ? 7 : 6;
        }
        return (is_64bit_mode() ? 1 : 0) + compute_memory_operand_size(mem, errors);
    }

    errors.push_back("x86 backend does not yet support instruction: " + instruction.mnemonic);
    return 0;
}

EncodedInstructionResult X86Backend::encode_instruction(
    const IRInstruction& instruction,
    uint64_t instruction_offset,
    const std::unordered_map<std::string, uint64_t>& text_symbol_offsets,
    const std::unordered_map<std::string, int64_t>& equ_constants,
    std::vector<std::string>& errors,
    std::vector<std::string>& warnings) const {
    EncodedInstructionResult result;
    const std::string mnemonic = upper_copy(instruction.mnemonic);

    // Substitute .equ constants: replace Symbol operands with Immediate
    auto resolve_equ = [&](const IROperand& op) -> IROperand {
        if (op.kind == IROperandKind::Symbol) {
            auto it = equ_constants.find(std::get<IRSymbolOperand>(op.value).name);
            if (it != equ_constants.end())
                return {IROperandKind::Immediate, IRImmediateOperand{it->second}};
        }
        return op;
    };

    // Create a local copy with resolved operands
    IRInstruction resolved = instruction;
    for (auto& op : resolved.operands)
        op = resolve_equ(op);

    // Use resolved throughout
    const auto& inst = resolved;

    auto warn_unsized_memory = [&](const IRMemoryOperand& mem, const std::string& context) {
        if (!mem.width_bits && !mem.symbol) {
            warnings.push_back("warning: memory operand has no size qualifier in " + context +
                           " — use dword/word/byte before [mem]");
        }
    };

    if (mnemonic == "NOP") {
        result.bytes = {0x90};
        return result;
    }

    if (mnemonic == "RET") {
        result.bytes = {0xC3};
        return result;
    }

    if (mnemonic == "INT") {
        if (inst.operands.size() != 1 || inst.operands[0].kind != IROperandKind::Immediate) {
            errors.push_back("x86 backend expects INT imm8");
            return result;
        }
        const auto value = std::get<IRImmediateOperand>(inst.operands[0].value).value;
        if (value < 0 || value > 255) {
            errors.push_back("x86 backend only supports INT imm8 values");
            return result;
        }
        result.bytes = {0xCD, static_cast<uint8_t>(value)};
        return result;
    }

    if (mnemonic == "CALL" || mnemonic == "JMP" || jcc_opcode(mnemonic)) {
        // Register-indirect: CALL reg / JMP reg
        if ((mnemonic == "CALL" || mnemonic == "JMP") &&
            inst.operands.size() == 1 &&
            inst.operands[0].kind == IROperandKind::Register) {
            const auto reg = encode_register_id(std::get<IRRegisterOperand>(inst.operands[0].value).name);
            if (!reg) {
                errors.push_back("unsupported register in " + inst.mnemonic);
                return result;
            }
            // FF /2 (CALL) / FF /4 (JMP) with mod=11: the register number
            // goes in the rm field; R8-R15 need REX.B since rm is 3 bits.
            if (*reg >= 8) result.bytes.push_back(0x41);  // REX.B
            result.bytes.push_back(0xFF);
            result.bytes.push_back(static_cast<uint8_t>((mnemonic == "CALL" ? 0xD0 : 0xE0) | (*reg & 0x7)));
            return result;
        }

        // Memory-indirect: CALL [mem] / JMP [mem]
        if ((mnemonic == "CALL" || mnemonic == "JMP") &&
            inst.operands.size() == 1 &&
            inst.operands[0].kind == IROperandKind::Memory) {
            const uint8_t subcode = mnemonic == "CALL" ? 2 : 4;
            const auto encoded_mem = encode_memory_operand32(
                std::get<IRMemoryOperand>(inst.operands[0].value), subcode, 0xFF, false, errors);
            if (!errors.empty()) return result;
            adopt_memory_operand(result, encoded_mem, instruction_offset, is_64bit_mode());
            return result;
        }

        if (inst.operands.size() != 1 || inst.operands[0].kind != IROperandKind::Symbol) {
            errors.push_back("x86 backend currently supports symbolic control-flow operands only");
            return result;
        }

        const auto& symbol = std::get<IRSymbolOperand>(inst.operands[0].value).name;
        const size_t size = estimate_instruction_size(instruction, errors);
        if (!errors.empty()) {
            return result;
        }

        size_t displacement_offset = 0;
        if (mnemonic == "CALL") {
            result.bytes.push_back(0xE8);
            displacement_offset = 1;
        } else if (mnemonic == "JMP") {
            result.bytes.push_back(0xE9);
            displacement_offset = 1;
        } else {
            result.bytes.push_back(0x0F);
            result.bytes.push_back(*jcc_opcode(mnemonic));
            displacement_offset = 2;
        }

        auto it = text_symbol_offsets.find(symbol);
        if (it != text_symbol_offsets.end()) {
            const int64_t rel = static_cast<int64_t>(it->second) - static_cast<int64_t>(instruction_offset + size);
            append_i32(result.bytes, static_cast<int32_t>(rel));
            return result;
        }

        append_i32(result.bytes, -4);
        IRRelocation relocation;
        relocation.section = IRSectionKind::Text;
        relocation.offset = instruction_offset + displacement_offset;
        relocation.symbol = symbol;
        relocation.kind = IRRelocationKind::PcRelative32;
        relocation.addend = -4;
        result.relocations.push_back(std::move(relocation));
        return result;
    }

    if (mnemonic == "MOV") {
        if (inst.operands.size() != 2) {
            errors.push_back("x86 backend expects MOV with two operands");
            return result;
        }

        const auto& dst = inst.operands[0];
        const auto& src = inst.operands[1];

        // Segment-register moves: MOV r/m16, Sreg = 8C /r ; MOV Sreg, r/m16 = 8E /r
        if (dst.kind == IROperandKind::Register && src.kind == IROperandKind::Register &&
            (is_segment_register(std::get<IRRegisterOperand>(dst.value).name) ||
             is_segment_register(std::get<IRRegisterOperand>(src.value).name))) {
            const auto seg = is_segment_register(std::get<IRRegisterOperand>(src.value).name)
                                 ? std::get<IRRegisterOperand>(src.value).name
                                 : std::get<IRRegisterOperand>(dst.value).name;
            const int seg_id = segment_register_id(seg);
            if (seg_id < 0) {
                errors.push_back("x86 backend does not support segment register " + seg);
                return result;
            }
            if (is_64bit_mode()) {
                errors.push_back("x86 backend supports segment-register MOV in 32-bit mode only");
                return result;
            }
            const bool to_seg = is_segment_register(std::get<IRRegisterOperand>(dst.value).name);
            result.bytes.push_back(to_seg ? 0x8E : 0x8C);
            const auto& other = to_seg ? src : dst;
            const std::string other_name = std::get<IRRegisterOperand>(other.value).name;
            static const char* r16[] = {"AX", "CX", "DX", "BX", "SP", "BP", "SI", "DI"};
            int r16_id = -1;
            for (int i = 0; i < 8; ++i) {
                if (other_name == r16[i] || other_name == std::string("E") + r16[i]) {
                    r16_id = i;
                    break;
                }
            }
            if (r16_id < 0) {
                errors.push_back("x86 backend expects a 16-bit register with segment MOV (e.g. MOV AX, DS)");
                return result;
            }
            result.bytes.push_back(static_cast<uint8_t>(0xC0 | (seg_id << 3) | r16_id));
            return result;
        }

        if (dst.kind == IROperandKind::Register && src.kind == IROperandKind::Immediate) {
            const auto reg = encode_register_id(std::get<IRRegisterOperand>(dst.value).name);
            if (!reg) {
                errors.push_back("x86 backend does not support that register in MOV reg, imm");
                return result;
            }
            if (is_64bit_mode()) {
                uint8_t rex = compute_rex(true, std::nullopt, reg);
                result.bytes = {rex, 0xC7, static_cast<uint8_t>(0xC0 | (*reg & 0x7))};
                append_u32(result.bytes, static_cast<uint32_t>(std::get<IRImmediateOperand>(src.value).value));
            } else {
                result.bytes = {static_cast<uint8_t>(0xB8 + *reg)};
                append_u32(result.bytes, static_cast<uint32_t>(std::get<IRImmediateOperand>(src.value).value));
            }
            return result;
        }

        if (dst.kind == IROperandKind::Register && src.kind == IROperandKind::Symbol) {
            const auto reg = encode_register_id(std::get<IRRegisterOperand>(dst.value).name);
            if (!reg) {
                errors.push_back("x86 backend does not support that register in MOV reg, symbol");
                return result;
            }
            const auto& symbol_name = std::get<IRSymbolOperand>(src.value).name;
            if (is_64bit_mode()) {
                uint8_t rex = compute_rex(true, std::nullopt, reg);
                result.bytes = {rex, static_cast<uint8_t>(0xB8 | (*reg & 0x7))};
                append_u64(result.bytes, 0);  // 8-byte slot for R_X86_64_64 relocation
            } else {
                result.bytes = {static_cast<uint8_t>(0xB8 + *reg)};
                append_u32(result.bytes, 0);
            }
            IRRelocation relocation;
            relocation.section = IRSectionKind::Text;
            relocation.offset = instruction_offset + (is_64bit_mode() ? 2 : 1); // REX+opcode=2 bytes
            relocation.symbol = symbol_name;
            relocation.kind = is_64bit_mode() ? IRRelocationKind::Absolute64 : IRRelocationKind::Absolute32;
            relocation.addend = src.reloc_addend;
            result.relocations.push_back(std::move(relocation));
            return result;
        }

        if (dst.kind == IROperandKind::Register && src.kind == IROperandKind::Register) {
            const auto dst_reg = encode_register_id(std::get<IRRegisterOperand>(dst.value).name);
            const auto src_reg = encode_register_id(std::get<IRRegisterOperand>(src.value).name);
            if (!dst_reg || !src_reg) {
                errors.push_back("x86 backend does not support that register in MOV reg, reg");
                return result;
            }
            if (is_64bit_mode()) {
                uint8_t rex = compute_rex(true, src_reg, dst_reg);
                result.bytes = {rex, 0x89, static_cast<uint8_t>(0xC0 | ((*src_reg & 0x7) << 3) | (*dst_reg & 0x7))};
            } else {
                result.bytes = {0x89, static_cast<uint8_t>(0xC0 | ((*src_reg & 0x7) << 3) | (*dst_reg & 0x7))};
            }
            return result;
        }

        if (dst.kind == IROperandKind::Register && src.kind == IROperandKind::Memory) {
            const auto dst_reg = encode_register_id(std::get<IRRegisterOperand>(dst.value).name);
            if (!dst_reg) {
                errors.push_back("x86 backend does not support that register in MOV reg, [mem]");
                return result;
            }

            int opsize = operand_size_from_reg(std::get<IRRegisterOperand>(dst.value).name);
            // An explicit size qualifier on the memory operand (dword/word/
            // byte/qword) wins over the register width — MOV dword [X], ESI
            // is a 32-bit store even though ESI names a 32-bit register in
            // 64-bit mode. Unsized operands keep the register-width rule.
            if (const auto& mem = std::get<IRMemoryOperand>(src.value);
                mem.width_bits && *mem.width_bits != 0) {
                opsize = *mem.width_bits;
            }
            uint8_t opcode = (opsize == 8) ? 0x8A : 0x8B;
            // REX.W only for true 64-bit operand size; a 32-bit op must not
            // set it (REX.W 0x8B loads 8 bytes, truncating nothing but
            // overwriting the upper register half and storing 8 bytes).
            bool use_64 = (opsize == 64);
            const auto encoded_mem = encode_memory_operand32(std::get<IRMemoryOperand>(src.value), *dst_reg, opcode, use_64, errors);
            if (opsize == 16) result.bytes.push_back(0x66); // operand size override
            if (!errors.empty()) {
                return result;
            }
            adopt_memory_operand(result, encoded_mem, instruction_offset, is_64bit_mode());
            return result;
        }

        if (dst.kind == IROperandKind::Memory && src.kind == IROperandKind::Register) {
            const auto src_reg = encode_register_id(std::get<IRRegisterOperand>(src.value).name);
            if (!src_reg) {
                errors.push_back("x86 backend does not support that register in MOV [mem], reg");
                return result;
            }


            int opsize = operand_size_from_reg(std::get<IRRegisterOperand>(src.value).name);
            // Explicit qualifier wins; see the MOV reg, [mem] branch above.
            if (const auto& mem = std::get<IRMemoryOperand>(dst.value);
                mem.width_bits && *mem.width_bits != 0) {
                opsize = *mem.width_bits;
            }
            uint8_t opcode = (opsize == 8) ? 0x88 : 0x89;
            // REX.W only for true 64-bit operand size; see the mirror branch.
            bool use_64 = (opsize == 64);
            const auto encoded_mem = encode_memory_operand32(std::get<IRMemoryOperand>(dst.value), *src_reg, opcode, use_64, errors);
            if (opsize == 16) result.bytes.push_back(0x66);
            if (!errors.empty()) {
                return result;
            }
            adopt_memory_operand(result, encoded_mem, instruction_offset, is_64bit_mode());
            return result;
        }

        if (dst.kind == IROperandKind::Memory && src.kind == IROperandKind::Symbol) {
            // MOV [mem], <symbol>: .equ names resolve to immediates here;
            // the equ map is applied to every operand before dispatch, so a
            // surviving symbol is a section label — unsupported here.
            const auto& sym = std::get<IRSymbolOperand>(src.value).name;
            int64_t value = 0;
            bool known = false;
            {
                auto it = equ_constants.find(sym);
                if (it != equ_constants.end()) { value = it->second; known = true; }
            }
            if (!known) {
                if (text_symbol_offsets.empty() && equ_constants.empty()) {
                    // Size-probe pass: emit the imm32 placeholder form so
                    // sizing matches (the encode pass resolves .equ names).
                    result.bytes.push_back(0xC7);
                    result.bytes.push_back(0x40);
                    result.bytes.push_back(0);
                    append_u32(result.bytes, 0);
                    return result;
                }
                errors.push_back("x86 backend cannot resolve symbol in MOV [mem], " + sym
                                 + " — use a numeric literal or load it into a register first");
                return result;
            }
            IRInstruction as_imm = inst;
            as_imm.operands[1] = IROperand{IROperandKind::Immediate, IRImmediateOperand{value}};
            return encode_instruction(as_imm, instruction_offset, text_symbol_offsets, equ_constants, errors, warnings);
        }
        if (dst.kind == IROperandKind::Memory && src.kind == IROperandKind::Immediate) {
            const int64_t imm = std::get<IRImmediateOperand>(src.value).value;
            const auto& mem = std::get<IRMemoryOperand>(dst.value);
            warn_unsized_memory(mem, "MOV [mem], imm");
            const uint8_t width = mem.width_bits ? static_cast<uint8_t>(*mem.width_bits) : 0;
            // C6/C7 select the immediate width: C6 stores imm8, C7 stores a
            // full-size immediate. A DWORD/WORD qualifier forces C7 (a
            // small value zero-extends), BYTE forces C6, and an unsized
            // operand keeps the legacy fits-i8 heuristic.
            if (width == 64 && !is_64bit_mode()) {
                errors.push_back("MOV QWORD [mem], imm requires 64-bit mode");
                return result;
            }
            bool imm8_form;
            if (width == 8) {
                imm8_form = true;
            } else if (width == 16 || width == 32 || (width == 64 && is_64bit_mode())) {
                imm8_form = false;
            } else {
                imm8_form = fits_i8(imm);
            }
            if (width == 16) result.bytes.push_back(0x66); // operand size override
            const auto encoded_mem = encode_memory_operand32(mem, 0, static_cast<uint8_t>(imm8_form ? 0xC6 : 0xC7), is_64bit_mode(), errors);
            if (!errors.empty()) return result;
            // The immediate rides after the disp32 — RIP-relative adds
            // must skip it (see adopt_memory_operand's trailing_bytes).
            const size_t imm_len = imm8_form ? 1 : (width == 16 ? 2 : 4);
            adopt_memory_operand(result, encoded_mem, instruction_offset, is_64bit_mode(), imm_len);
            if (imm8_form) {
                result.bytes.push_back(static_cast<uint8_t>(static_cast<int8_t>(imm)));
            } else if (width == 16) {
                result.bytes.push_back(static_cast<uint8_t>(imm & 0xFF));
                result.bytes.push_back(static_cast<uint8_t>((imm >> 8) & 0xFF));
            } else {
                append_u32(result.bytes, static_cast<uint32_t>(imm));
            }
            return result;
        }
    }

    if (mnemonic == "PUSH") {
        if (inst.operands.size() != 1) {
            errors.push_back("x86 backend expects PUSH with one operand");
            return result;
        }

        if (inst.operands[0].kind == IROperandKind::Register) {
            const std::string name = std::get<IRRegisterOperand>(inst.operands[0].value).name;
            if (is_segment_register(name)) {
                // PUSH Sreg: 06 ES, 0E CS, 16 SS, 1E DS, 0F A0 FS, 0F A9 GS
                switch (segment_register_id(name)) {
                    case 0: result.bytes = {0x06}; return result;
                    case 1: result.bytes = {0x0E}; return result;
                    case 2: result.bytes = {0x16}; return result;
                    case 3: result.bytes = {0x1E}; return result;
                    case 4: result.bytes = {0x0F, 0xA0}; return result;
                    case 5: result.bytes = {0x0F, 0xA9}; return result;
                }
            }
            const auto reg = encode_register_id(name);
            if (!reg) { errors.push_back("x86 backend does not support that register in PUSH"); return result; }
            if (is_64bit_mode() && *reg >= 8)
                result.bytes.push_back(0x41);
            result.bytes.push_back(static_cast<uint8_t>(0x50 + (*reg & 0x7)));
            return result;
        }

        if (inst.operands[0].kind == IROperandKind::Immediate) {
            const int64_t imm = std::get<IRImmediateOperand>(inst.operands[0].value).value;
            if (fits_i8(imm)) {
                result.bytes.push_back(0x6A);
                result.bytes.push_back(static_cast<uint8_t>(imm));
            } else {
                result.bytes.push_back(0x68);
                append_u32(result.bytes, static_cast<uint32_t>(imm));
            }
            return result;
        }

        if (inst.operands[0].kind == IROperandKind::Memory) {
            const auto& mem = std::get<IRMemoryOperand>(inst.operands[0].value);
            const auto encoded_mem = encode_memory_operand32(mem, 6, 0xFF, is_64bit_mode(), errors);
            if (!errors.empty()) return result;
            adopt_memory_operand(result, encoded_mem, instruction_offset, is_64bit_mode());
            return result;
        }

        errors.push_back("x86 backend expects PUSH reg, imm, or [mem]");
        return result;
    }

    if (mnemonic == "POP") {
        if (inst.operands.size() != 1) {
            errors.push_back("x86 backend expects POP with one operand");
            return result;
        }

        if (inst.operands[0].kind == IROperandKind::Register) {
            const std::string name = std::get<IRRegisterOperand>(inst.operands[0].value).name;
            if (is_segment_register(name)) {
                // POP Sreg: 07 ES, 17 SS, 1F DS, 0F A1 FS, 0F A9 GS (no POP CS)
                switch (segment_register_id(name)) {
                    case 0: result.bytes = {0x07}; return result;
                    case 2: result.bytes = {0x17}; return result;
                    case 3: result.bytes = {0x1F}; return result;
                    case 4: result.bytes = {0x0F, 0xA1}; return result;
                    case 5: result.bytes = {0x0F, 0xA9}; return result;
                    default:
                        errors.push_back("x86 backend does not support POP CS");
                        return result;
                }
            }
            const auto reg = encode_register_id(name);
            if (!reg) { errors.push_back("x86 backend does not support that register in POP"); return result; }
            if (is_64bit_mode() && *reg >= 8)
                result.bytes.push_back(0x41);
            result.bytes.push_back(static_cast<uint8_t>(0x58 + (*reg & 0x7)));
            return result;
        }

        if (inst.operands[0].kind == IROperandKind::Memory) {
            const auto& mem = std::get<IRMemoryOperand>(inst.operands[0].value);
            const auto encoded_mem = encode_memory_operand32(mem, 0, 0x8F, is_64bit_mode(), errors);
            if (!errors.empty()) return result;
            adopt_memory_operand(result, encoded_mem, instruction_offset, is_64bit_mode());
            return result;
        }

        errors.push_back("x86 backend expects POP reg or [mem]");
        return result;
    }

    if (mnemonic == "INC") {
        if (inst.operands.size() != 1) {
            errors.push_back("x86 backend expects INC with one operand");
            return result;
        }
        if (inst.operands[0].kind == IROperandKind::Register) {
            const auto reg = encode_register_id(std::get<IRRegisterOperand>(inst.operands[0].value).name);
            if (!reg) {
                errors.push_back("x86 backend does not support that register in INC");
                return result;
            }
            if (is_64bit_mode()) {
                uint8_t rex = compute_rex(true, std::nullopt, reg);
                result.bytes = {rex, 0xFF, static_cast<uint8_t>(0xC0 | (*reg & 0x7))};
            } else {
                result.bytes = {static_cast<uint8_t>(0x40 + *reg)};
            }
            return result;
        }
        if (inst.operands[0].kind == IROperandKind::Memory) {
            const auto& mem = std::get<IRMemoryOperand>(inst.operands[0].value);
            warn_unsized_memory(mem, "INC [mem]");
            const auto encoded_mem = encode_memory_operand32(mem, 0, 0xFF, is_64bit_mode(), errors);
            if (!errors.empty()) return result;
            adopt_memory_operand(result, encoded_mem, instruction_offset, is_64bit_mode());
            return result;
        }
    }

    if (mnemonic == "DEC") {
        if (inst.operands.size() != 1) {
            errors.push_back("x86 backend expects DEC with one operand");
            return result;
        }
        if (inst.operands[0].kind == IROperandKind::Register) {
            const auto reg = encode_register_id(std::get<IRRegisterOperand>(inst.operands[0].value).name);
            if (!reg) {
                errors.push_back("x86 backend does not support that register in DEC");
                return result;
            }
            if (is_64bit_mode()) {
                uint8_t rex = compute_rex(true, std::nullopt, reg);
                result.bytes = {rex, 0xFF, static_cast<uint8_t>(0xC8 | (*reg & 0x7))};
            } else {
                result.bytes = {static_cast<uint8_t>(0x48 + *reg)};
            }
            return result;
        }
        if (inst.operands[0].kind == IROperandKind::Memory) {
            const auto& mem = std::get<IRMemoryOperand>(inst.operands[0].value);
            warn_unsized_memory(mem, "DEC [mem]");
            const auto encoded_mem = encode_memory_operand32(mem, 1, 0xFF, is_64bit_mode(), errors);
            if (!errors.empty()) return result;
            adopt_memory_operand(result, encoded_mem, instruction_offset, is_64bit_mode());
            return result;
        }
    }

    if (mnemonic == "ADD") {
        if (inst.operands.size() != 2) {
            errors.push_back("x86 backend expects ADD with two operands");
            return result;
        }
        const auto& dst = inst.operands[0];
        const auto& src = inst.operands[1];

        if (dst.kind == IROperandKind::Register && src.kind == IROperandKind::Register) {
            const auto dst_reg = encode_register_id(std::get<IRRegisterOperand>(dst.value).name);
            const auto src_reg = encode_register_id(std::get<IRRegisterOperand>(src.value).name);
            if (!dst_reg || !src_reg) {
                errors.push_back("x86 backend does not support that register in ADD reg, reg");
                return result;
            }
            if (is_64bit_mode()) result.bytes.push_back(compute_rex(true, src_reg, dst_reg));
            result.bytes.push_back(0x01);
            result.bytes.push_back(static_cast<uint8_t>(0xC0 | ((*src_reg & 0x7) << 3) | (*dst_reg & 0x7)));
            return result;
        }

        if (dst.kind == IROperandKind::Register && src.kind == IROperandKind::Immediate) {
            const auto dst_reg = encode_register_id(std::get<IRRegisterOperand>(dst.value).name);
            if (!dst_reg) {
                errors.push_back("x86 backend does not support that register in ADD reg, imm");
                return result;
            }
            const int64_t imm = std::get<IRImmediateOperand>(src.value).value;
            if (is_64bit_mode()) result.bytes.push_back(compute_rex(true, std::nullopt, dst_reg));
            if (fits_i8(imm)) {
                result.bytes.push_back(0x83);
                result.bytes.push_back(static_cast<uint8_t>(0xC0 | (*dst_reg & 0x7)));
                result.bytes.push_back(static_cast<uint8_t>(static_cast<int8_t>(imm)));
            } else {
                result.bytes.push_back(0x81);
                result.bytes.push_back(static_cast<uint8_t>(0xC0 | (*dst_reg & 0x7)));
                append_u32(result.bytes, static_cast<uint32_t>(imm));
            }
            return result;
        }

        if (dst.kind == IROperandKind::Memory && src.kind == IROperandKind::Register) {
            const auto src_reg = encode_register_id(std::get<IRRegisterOperand>(src.value).name);
            if (!src_reg) {
                errors.push_back("x86 backend does not support that register in ADD [mem], reg");
                return result;
            }
            const auto encoded_mem = encode_memory_operand32(std::get<IRMemoryOperand>(dst.value), *src_reg, 0x01, is_64bit_mode(), errors);
            if (!errors.empty()) return result;
            adopt_memory_operand(result, encoded_mem, instruction_offset, is_64bit_mode());
            return result;
        }

        if (dst.kind == IROperandKind::Memory && src.kind == IROperandKind::Immediate) {
            const int64_t imm = std::get<IRImmediateOperand>(src.value).value;
            if (fits_i8(imm)) {
                const auto encoded_mem = encode_memory_operand32(std::get<IRMemoryOperand>(dst.value), 0, 0x83, is_64bit_mode(), errors);
                if (!errors.empty()) return result;
                adopt_memory_operand(result, encoded_mem, instruction_offset, is_64bit_mode());
                result.bytes.push_back(static_cast<uint8_t>(static_cast<int8_t>(imm)));
            } else {
                const auto encoded_mem = encode_memory_operand32(std::get<IRMemoryOperand>(dst.value), 0, 0x81, is_64bit_mode(), errors);
                if (!errors.empty()) return result;
                adopt_memory_operand(result, encoded_mem, instruction_offset, is_64bit_mode());
                append_u32(result.bytes, static_cast<uint32_t>(imm));
            }
            return result;
        }

        if (dst.kind == IROperandKind::Register && src.kind == IROperandKind::Memory) {
            const auto dst_reg = encode_register_id(std::get<IRRegisterOperand>(dst.value).name);
            if (!dst_reg) {
                errors.push_back("x86 backend does not support that register in ADD reg, [mem]");
                return result;
            }
            const auto encoded_mem = encode_memory_operand32(std::get<IRMemoryOperand>(src.value), *dst_reg, 0x03, is_64bit_mode(), errors);
            if (!errors.empty()) return result;
            adopt_memory_operand(result, encoded_mem, instruction_offset, is_64bit_mode());
            return result;
        }
    }

    if (mnemonic == "SUB") {
        if (inst.operands.size() != 2) {
            errors.push_back("x86 backend expects SUB with two operands");
            return result;
        }
        const auto& dst = inst.operands[0];
        const auto& src = inst.operands[1];

        auto encode_sub_reg = [&](uint8_t dst_reg) -> bool {
            if (src.kind == IROperandKind::Register) {
                const auto src_reg = encode_register_id(std::get<IRRegisterOperand>(src.value).name);
                if (!src_reg) { errors.push_back("bad src register in SUB"); return false; }
                if (is_64bit_mode()) result.bytes.push_back(compute_rex(true, src_reg, dst_reg));
                result.bytes.push_back(0x29);
                result.bytes.push_back(static_cast<uint8_t>(0xC0 | ((*src_reg & 0x7) << 3) | (dst_reg & 0x7)));
                return true;
            }
            if (src.kind == IROperandKind::Immediate) {
                const int64_t imm = std::get<IRImmediateOperand>(src.value).value;
                if (is_64bit_mode()) result.bytes.push_back(compute_rex(true, std::nullopt, dst_reg));
                if (fits_i8(imm)) {
                    result.bytes.push_back(0x83);
                    result.bytes.push_back(static_cast<uint8_t>(0xE8 | dst_reg));
                    result.bytes.push_back(static_cast<uint8_t>(static_cast<int8_t>(imm)));
                } else {
                    result.bytes.push_back(0x81);
                    result.bytes.push_back(static_cast<uint8_t>(0xE8 | dst_reg));
                    append_u32(result.bytes, static_cast<uint32_t>(imm));
                }
                return true;
            }
            errors.push_back("x86 backend: unsupported CMP operand combination");
            return false;
        };

        if (dst.kind == IROperandKind::Memory && src.kind == IROperandKind::Register) {
            const auto src_reg = encode_register_id(std::get<IRRegisterOperand>(src.value).name);
            if (!src_reg) { errors.push_back("bad src register in SUB [mem], reg"); return result; }
            const auto encoded_mem = encode_memory_operand32(std::get<IRMemoryOperand>(dst.value), *src_reg, 0x29, is_64bit_mode(), errors);
            if (!errors.empty()) return result;
            adopt_memory_operand(result, encoded_mem, instruction_offset, is_64bit_mode());
            return result;
        }

        if (dst.kind == IROperandKind::Memory && src.kind == IROperandKind::Immediate) {
            const int64_t imm = std::get<IRImmediateOperand>(src.value).value;
            if (fits_i8(imm)) {
                const auto encoded_mem = encode_memory_operand32(std::get<IRMemoryOperand>(dst.value), 5, 0x83, is_64bit_mode(), errors);
                if (!errors.empty()) return result;
                adopt_memory_operand(result, encoded_mem, instruction_offset, is_64bit_mode());
                result.bytes.push_back(static_cast<uint8_t>(static_cast<int8_t>(imm)));
            } else {
                const auto encoded_mem = encode_memory_operand32(std::get<IRMemoryOperand>(dst.value), 5, 0x81, is_64bit_mode(), errors);
                if (!errors.empty()) return result;
                adopt_memory_operand(result, encoded_mem, instruction_offset, is_64bit_mode());
                append_u32(result.bytes, static_cast<uint32_t>(imm));
            }
            return result;
        }

        if (dst.kind == IROperandKind::Register && src.kind == IROperandKind::Memory) {
            const auto dst_reg = encode_register_id(std::get<IRRegisterOperand>(dst.value).name);
            if (!dst_reg) {
                errors.push_back("x86 backend does not support that register in SUB reg, [mem]");
                return result;
            }
            const auto encoded_mem = encode_memory_operand32(std::get<IRMemoryOperand>(src.value), *dst_reg, 0x2B, is_64bit_mode(), errors);
            if (!errors.empty()) return result;
            adopt_memory_operand(result, encoded_mem, instruction_offset, is_64bit_mode());
            return result;
        }

        // reg-dst catch-all last: reg,reg / reg,imm forms. Kept after the
        // [mem]-source paths so SUB reg,[mem] is reachable.
        if (dst.kind == IROperandKind::Register) {
            const auto dst_reg = encode_register_id(std::get<IRRegisterOperand>(dst.value).name);
            if (!dst_reg) { errors.push_back("bad dst register in SUB"); return result; }
            if (!encode_sub_reg(*dst_reg)) return result;
            return result;
        }
    }

    if (mnemonic == "CMP") {
        if (inst.operands.size() != 2) {
            errors.push_back("x86 backend expects CMP with two operands");
            return result;
        }
        const auto& dst = inst.operands[0];
        const auto& src = inst.operands[1];

        auto encode_cmp_reg = [&](uint8_t dst_reg) -> bool {
            if (src.kind == IROperandKind::Register) {
                const auto src_reg = encode_register_id(std::get<IRRegisterOperand>(src.value).name);
                if (!src_reg) { errors.push_back("bad src register in CMP"); return false; }
                // 8-bit forms compare one byte: 0x38 /r (CMP r/m8, r8).
                // With stale upper halves the 32-bit compare misjudges ZF.
                const bool is_8bit = operand_size_from_reg(
                    std::get<IRRegisterOperand>(dst.value).name) == 8 &&
                    operand_size_from_reg(std::get<IRRegisterOperand>(src.value).name) == 8;
                // Extended registers (R8-R15) need REX.R (src) and REX.B
                // (dst) — a hardcoded 0x48 silently drops both.
                if (is_64bit_mode() || src_reg >= 8 || dst_reg >= 8)
                    result.bytes.push_back(compute_rex(is_64bit_mode() && !is_8bit, src_reg, dst_reg));
                result.bytes.push_back(is_8bit ? 0x38 : 0x39);
                result.bytes.push_back(static_cast<uint8_t>(0xC0 | ((*src_reg & 0x7) << 3) | (dst_reg & 0x7)));
                return true;
            }
            if (src.kind == IROperandKind::Immediate) {
                const int64_t imm = std::get<IRImmediateOperand>(src.value).value;
                // 8-bit registers (AL, R8B, …) use the 0x80 /7 form with no
                // REX.W — the 0x83 form reads 8 bytes and would test stale
                // upper bits.
                const bool is_8bit = operand_size_from_reg(
                    std::get<IRRegisterOperand>(dst.value).name) == 8;
                if (is_8bit) {
                    // CMP r/m8, imm8: opcode 0x80 /7, no REX.W (REX.B for
                    // extended byte registers). Bare 0x40 would be INC EAX
                    // on i386, so only prefix when a REX bit is required.
                    if (is_64bit_mode() || dst_reg >= 8)
                        result.bytes.push_back(compute_rex(false, std::nullopt, dst_reg));
                    result.bytes.push_back(0x80);
                    result.bytes.push_back(static_cast<uint8_t>(0xF8 | (dst_reg & 0x7)));
                    result.bytes.push_back(static_cast<uint8_t>(static_cast<int8_t>(imm)));
                    return true;
                }
                // /7 form: dst_reg is the rm — extended regs need REX.B.
                // In 32-bit mode with a legacy register compute_rex would
                // return bare 0x40 = INC EAX, so only prefix when needed.
                if (is_64bit_mode() || dst_reg >= 8)
                    result.bytes.push_back(compute_rex(is_64bit_mode(), std::nullopt, dst_reg));
                if (fits_i8(imm)) {
                    result.bytes.push_back(0x83);
                    result.bytes.push_back(static_cast<uint8_t>(0xF8 | (dst_reg & 0x7)));
                    result.bytes.push_back(static_cast<uint8_t>(static_cast<int8_t>(imm)));
                } else {
                    result.bytes.push_back(0x81);
                    result.bytes.push_back(static_cast<uint8_t>(0xF8 | (dst_reg & 0x7)));
                    append_u32(result.bytes, static_cast<uint32_t>(imm));
                }
                return true;
            }
            if (src.kind == IROperandKind::Memory) {
                const auto encoded_mem = encode_memory_operand32(std::get<IRMemoryOperand>(src.value), dst_reg, 0x3B, is_64bit_mode(), errors);
                if (!errors.empty()) return false;
                adopt_memory_operand(result, encoded_mem, instruction_offset, is_64bit_mode());
                return true;
            }
            return false;
        };

        if (dst.kind == IROperandKind::Register) {
            const auto dst_reg = encode_register_id(std::get<IRRegisterOperand>(dst.value).name);
            if (!dst_reg) { errors.push_back("bad dst register in CMP"); return result; }
            if (!encode_cmp_reg(*dst_reg)) return result;
            return result;
        }

        if (dst.kind == IROperandKind::Memory && src.kind == IROperandKind::Register) {
            const auto src_reg = encode_register_id(std::get<IRRegisterOperand>(src.value).name);
            if (!src_reg) { errors.push_back("bad src register in CMP [mem], reg"); return result; }
            const auto encoded_mem = encode_memory_operand32(std::get<IRMemoryOperand>(dst.value), *src_reg, 0x39, is_64bit_mode(), errors);
            if (!errors.empty()) return result;
            adopt_memory_operand(result, encoded_mem, instruction_offset, is_64bit_mode());
            return result;
        }

        if (dst.kind == IROperandKind::Memory && src.kind == IROperandKind::Immediate) {
            const int64_t imm = std::get<IRImmediateOperand>(src.value).value;
            const auto& mem = std::get<IRMemoryOperand>(dst.value);
            // Honor the size hint: byte compares must not read 8 bytes.
            // Default (unhinted) keeps the historical qword behavior.
            const uint8_t hint = mem.width_bits.value_or(0);
            const bool byte_cmp = (hint == 8);
            const bool word_cmp = (hint == 16);
            const bool use_64 = is_64bit_mode() && !byte_cmp && !word_cmp;
            const bool fits8 = byte_cmp ? (imm >= -128 && imm <= 127) : fits_i8(imm);
            const uint8_t opcode = fits8 ? 0x83 : 0x81;
            if (byte_cmp) {
                const auto encoded_mem = encode_memory_operand32(mem, 7,
                    static_cast<uint8_t>(fits8 ? 0x80 : 0x81), false, errors);
                if (!errors.empty()) return result;
                adopt_memory_operand(result, encoded_mem, instruction_offset, is_64bit_mode());
                result.bytes.push_back(static_cast<uint8_t>(static_cast<int8_t>(imm)));
                return result;
            }
            const auto encoded_mem = encode_memory_operand32(mem, 7, opcode, use_64, errors);
            if (!errors.empty()) return result;
            adopt_memory_operand(result, encoded_mem, instruction_offset, is_64bit_mode());
            if (word_cmp) result.bytes.insert(result.bytes.begin() + 1, 0x66);
            if (fits8) {
                result.bytes.push_back(static_cast<uint8_t>(static_cast<int8_t>(imm)));
            } else {
                append_u32(result.bytes, static_cast<uint32_t>(imm));
            }
            return result;
        }
    }

    if (mnemonic == "XOR" || mnemonic == "AND" || mnemonic == "OR") {
        if (inst.operands.size() != 2) {
            errors.push_back("x86 backend expects " + inst.mnemonic + " with two operands");
            return result;
        }
        const auto& dst = inst.operands[0];
        const auto& src = inst.operands[1];

        uint8_t reg_opcode = 0x31;
        uint8_t imm_opcode = 0xF0;
        if (mnemonic == "AND") { reg_opcode = 0x21; imm_opcode = 0xE0; }
        if (mnemonic == "OR")  { reg_opcode = 0x09; imm_opcode = 0xC8; }

        if (dst.kind == IROperandKind::Register && src.kind == IROperandKind::Register) {
            const auto dst_reg = encode_register_id(std::get<IRRegisterOperand>(dst.value).name);
            const auto src_reg = encode_register_id(std::get<IRRegisterOperand>(src.value).name);
            if (!dst_reg || !src_reg) {
                errors.push_back("bad register in " + inst.mnemonic + " reg, reg");
                return result;
            }
            if (is_64bit_mode()) result.bytes.push_back(compute_rex(true, src_reg, dst_reg));
            result.bytes.push_back(reg_opcode);
            result.bytes.push_back(static_cast<uint8_t>(0xC0 | ((*src_reg & 0x7) << 3) | (*dst_reg & 0x7)));
            return result;
        }

        if (dst.kind == IROperandKind::Register && src.kind == IROperandKind::Immediate) {
            const auto dst_reg = encode_register_id(std::get<IRRegisterOperand>(dst.value).name);
            if (!dst_reg) { errors.push_back("bad register in " + inst.mnemonic + " reg, imm"); return result; }
            const int64_t imm = std::get<IRImmediateOperand>(src.value).value;
            if (is_64bit_mode()) result.bytes.push_back(compute_rex(true, std::nullopt, dst_reg));
            if (fits_i8(imm)) {
                result.bytes.push_back(0x83);
                result.bytes.push_back(static_cast<uint8_t>(imm_opcode | (*dst_reg & 0x7)));
                result.bytes.push_back(static_cast<uint8_t>(static_cast<int8_t>(imm)));
            } else {
                result.bytes.push_back(0x81);
                result.bytes.push_back(static_cast<uint8_t>(imm_opcode | (*dst_reg & 0x7)));
                append_u32(result.bytes, static_cast<uint32_t>(imm));
            }
            return result;
        }

        if (dst.kind == IROperandKind::Memory && src.kind == IROperandKind::Register) {
            const auto src_reg = encode_register_id(std::get<IRRegisterOperand>(src.value).name);
            if (!src_reg) { errors.push_back("bad src register in " + inst.mnemonic + " [mem], reg"); return result; }
            const auto encoded_mem = encode_memory_operand32(std::get<IRMemoryOperand>(dst.value), *src_reg, reg_opcode, is_64bit_mode(), errors);
            if (!errors.empty()) return result;
            adopt_memory_operand(result, encoded_mem, instruction_offset, is_64bit_mode());
            return result;
        }

        if (dst.kind == IROperandKind::Register && src.kind == IROperandKind::Memory) {
            const auto dst_reg = encode_register_id(std::get<IRRegisterOperand>(dst.value).name);
            if (!dst_reg) {
                errors.push_back("x86 backend does not support that register in " + inst.mnemonic + " reg, [mem]");
                return result;
            }
            // Opcodes for "r, r/m" form: XOR=0x33, AND=0x23, OR=0x0B
            uint8_t rm_opcode = 0x33;
            if (mnemonic == "AND") rm_opcode = 0x23;
            if (mnemonic == "OR")  rm_opcode = 0x0B;
            warn_unsized_memory(std::get<IRMemoryOperand>(src.value), inst.mnemonic + " reg, [mem]");
            const auto encoded_mem = encode_memory_operand32(std::get<IRMemoryOperand>(src.value), *dst_reg, rm_opcode, is_64bit_mode(), errors);
            if (!errors.empty()) return result;
            adopt_memory_operand(result, encoded_mem, instruction_offset, is_64bit_mode());
            return result;
        }
    }

    if (mnemonic == "NOT") {
        if (inst.operands.size() != 1 ||
            inst.operands[0].kind != IROperandKind::Register) {
            errors.push_back("x86 backend expects NOT reg");
            return result;
        }
        const auto dst_reg = encode_register_id(std::get<IRRegisterOperand>(inst.operands[0].value).name);
        if (!dst_reg) {
            errors.push_back("x86 backend does not support that register in NOT");
            return result;
        }
        if (is_64bit_mode()) result.bytes.push_back(0x48);
        result.bytes.push_back(0xF7);
        result.bytes.push_back(static_cast<uint8_t>(0xD0 | (*dst_reg & 0x7)));
        return result;
    }

    if (mnemonic == "LEA") {
        if (inst.operands.size() != 2 ||
            inst.operands[0].kind != IROperandKind::Register ||
            inst.operands[1].kind != IROperandKind::Memory) {
            errors.push_back("x86 backend expects LEA reg, [mem]");
            return result;
        }
        const auto dst_reg = encode_register_id(std::get<IRRegisterOperand>(inst.operands[0].value).name);
        if (!dst_reg) {
            errors.push_back("x86 backend does not support that register in LEA");
            return result;
        }

        const auto& mem = std::get<IRMemoryOperand>(inst.operands[1].value);

        // Symbol-only memory (e.g., LEA reg, [msg])
        if (!mem.base && mem.symbol) {
            const auto encoded_mem = encode_memory_operand32(mem, *dst_reg, 0x8D, is_64bit_mode(), errors);
            if (!errors.empty()) return result;
            adopt_memory_operand(result, encoded_mem, instruction_offset, is_64bit_mode());
            return result;
        }

        // Base-only, indexed, or base+index: use shared memory encoder
        const auto encoded_mem = encode_memory_operand32(mem, *dst_reg, 0x8D, is_64bit_mode(), errors);
        if (!errors.empty()) return result;
        adopt_memory_operand(result, encoded_mem, instruction_offset, is_64bit_mode());
        return result;
    }

    if (mnemonic == "NEG") {
        if (inst.operands.size() != 1) {
            errors.push_back("x86 backend expects NEG with one operand");
            return result;
        }
        if (inst.operands[0].kind == IROperandKind::Register) {
            const auto reg = encode_register_id(std::get<IRRegisterOperand>(inst.operands[0].value).name);
            if (!reg) { errors.push_back("bad register in NEG"); return result; }
            if (is_64bit_mode()) result.bytes.push_back(compute_rex(true, std::nullopt, reg));
            result.bytes.push_back(0xF7);
            result.bytes.push_back(static_cast<uint8_t>(0xD8 | (*reg & 0x7)));
            return result;
        }
        if (inst.operands[0].kind == IROperandKind::Memory) {
            const auto& mem = std::get<IRMemoryOperand>(inst.operands[0].value);
            const auto encoded_mem = encode_memory_operand32(mem, 3, 0xF7, is_64bit_mode(), errors);
            if (!errors.empty()) return result;
            adopt_memory_operand(result, encoded_mem, instruction_offset, is_64bit_mode());
            return result;
        }
        errors.push_back("x86 backend expects NEG reg or [mem]");
        return result;
    }

    if (mnemonic == "TEST") {
        if (inst.operands.size() != 2) {
            errors.push_back("x86 backend expects TEST with two operands");
            return result;
        }
        const auto& dst = inst.operands[0];
        const auto& src = inst.operands[1];

        // TEST reg, reg
        if (dst.kind == IROperandKind::Register && src.kind == IROperandKind::Register) {
            const auto dst_reg = encode_register_id(std::get<IRRegisterOperand>(dst.value).name);
            const auto src_reg = encode_register_id(std::get<IRRegisterOperand>(src.value).name);
            if (!dst_reg || !src_reg) { errors.push_back("bad register in TEST"); return result; }
            // 8-bit forms (AL/BL/…) must test one byte: with EAX holding a
            // nonzero upper half (e.g. a previous OR with an attribute),
            // 85 /r would never set ZF where TEST AL,AL would.
            const bool is_8bit = operand_size_from_reg(std::get<IRRegisterOperand>(dst.value).name) == 8
                && operand_size_from_reg(std::get<IRRegisterOperand>(src.value).name) == 8;
            if (is_8bit) {
                result.bytes.push_back(0x84);
                result.bytes.push_back(static_cast<uint8_t>(0xC0 | ((*src_reg & 0x7) << 3) | (*dst_reg & 0x7)));
                return result;
            }
            if (is_64bit_mode()) result.bytes.push_back(compute_rex(true, src_reg, dst_reg));
            result.bytes.push_back(0x85);
            result.bytes.push_back(static_cast<uint8_t>(0xC0 | ((*src_reg & 0x7) << 3) | (*dst_reg & 0x7)));
            return result;
        }
        // TEST reg, imm
        if (dst.kind == IROperandKind::Register && src.kind == IROperandKind::Immediate) {
            const auto dst_reg = encode_register_id(std::get<IRRegisterOperand>(dst.value).name);
            if (!dst_reg) { errors.push_back("bad register in TEST"); return result; }
            int64_t imm = std::get<IRImmediateOperand>(src.value).value;
            if (is_64bit_mode()) result.bytes.push_back(compute_rex(true, std::nullopt, dst_reg));
            if (fits_i8(imm)) {
                result.bytes.push_back(0xF6);
                result.bytes.push_back(static_cast<uint8_t>(0xC0 | (*dst_reg & 0x7)));
                result.bytes.push_back(static_cast<uint8_t>(imm));
            } else {
                result.bytes.push_back(0xF7);
                result.bytes.push_back(static_cast<uint8_t>(0xC0 | (*dst_reg & 0x7)));
                append_u32(result.bytes, static_cast<uint32_t>(imm));
            }
            return result;
        }
        // TEST [mem], reg
        if (dst.kind == IROperandKind::Memory && src.kind == IROperandKind::Register) {
            const auto src_reg = encode_register_id(std::get<IRRegisterOperand>(src.value).name);
            if (!src_reg) { errors.push_back("bad register in TEST"); return result; }
            const auto encoded_mem = encode_memory_operand32(std::get<IRMemoryOperand>(dst.value), *src_reg, 0x85, is_64bit_mode(), errors);
            if (!errors.empty()) return result;
            adopt_memory_operand(result, encoded_mem, instruction_offset, is_64bit_mode());
            return result;
        }
        // TEST [mem], imm
        if (dst.kind == IROperandKind::Memory && src.kind == IROperandKind::Immediate) {
            int64_t imm = std::get<IRImmediateOperand>(src.value).value;
            const auto& mem = std::get<IRMemoryOperand>(dst.value);
            // Honor the size hint: an unhinted or DWORD operand must use the
            // F7 form (F6 is the byte-only TEST).
            const bool byte_test = mem.width_bits.value_or(0) == 8;
            const auto encoded_mem = encode_memory_operand32(mem, 0, byte_test ? 0xF6 : 0xF7, is_64bit_mode(), errors);
            if (!errors.empty()) return result;
            adopt_memory_operand(result, encoded_mem, instruction_offset, is_64bit_mode());
            if (byte_test || fits_i8(imm)) result.bytes.push_back(static_cast<uint8_t>(imm));
            else append_u32(result.bytes, static_cast<uint32_t>(imm));
            return result;
        }
        errors.push_back("x86 backend: unsupported TEST operand combination");
        return result;
    }

    if (mnemonic == "SHL" || mnemonic == "SHR") {
        if (inst.operands.size() != 2 ||
            inst.operands[0].kind != IROperandKind::Register) {
            errors.push_back("x86 backend expects " + inst.mnemonic + " reg, imm8 or reg, CL");
            return result;
        }
        const auto reg = encode_register_id(std::get<IRRegisterOperand>(inst.operands[0].value).name);
        if (!reg) { errors.push_back("bad register in " + inst.mnemonic); return result; }
        const uint8_t subcode = mnemonic == "SHL" ? 0xE0 : 0xE8;

        // Operand size follows the named register: R9D is a 32-bit shift,
        // R9 a 64-bit one. The register NUMBER needs REX.B when >= 8 —
        // masking it with & 0x7 silently encoded R9D as ECX.
        const int opsize = operand_size_from_reg(
            std::get<IRRegisterOperand>(inst.operands[0].value).name);
        const bool is64 = (opsize == 64);
        if (is64 || *reg >= 8) {
            result.bytes.push_back(compute_rex(is64, std::nullopt, *reg));
        }

        if (inst.operands[1].kind == IROperandKind::Immediate) {
            result.bytes.push_back(0xC1);
            result.bytes.push_back(static_cast<uint8_t>(subcode | (*reg & 0x7)));
            result.bytes.push_back(static_cast<uint8_t>(std::get<IRImmediateOperand>(inst.operands[1].value).value & 0xFF));
            return result;
        }

        if (inst.operands[1].kind == IROperandKind::Register) {
            const auto cl = encode_register_id(std::get<IRRegisterOperand>(inst.operands[1].value).name);
            if (!cl || *cl != 1) { errors.push_back("x86 backend only supports ECX register for variable shift"); return result; }
            result.bytes.push_back(0xD3);
            result.bytes.push_back(static_cast<uint8_t>(subcode | (*reg & 0x7)));
            return result;
        }

        if (inst.operands[1].kind == IROperandKind::Symbol) {
            const auto& name = std::get<IRSymbolOperand>(inst.operands[1].value).name;
            if (upper_copy(name) != "CL") { errors.push_back("x86 backend only supports CL for variable shift"); return result; }
            result.bytes.push_back(0xD3);
            result.bytes.push_back(static_cast<uint8_t>(subcode | (*reg & 0x7)));
            return result;
        }
    }

    if (mnemonic == "MUL" || mnemonic == "DIV") {
        if (inst.operands.size() != 1 ||
            inst.operands[0].kind != IROperandKind::Register) {
            errors.push_back("x86 backend expects " + inst.mnemonic + " reg");
            return result;
        }
        const auto reg = encode_register_id(std::get<IRRegisterOperand>(inst.operands[0].value).name);
        if (!reg) { errors.push_back("bad register in " + inst.mnemonic); return result; }
        const uint8_t subcode = mnemonic == "MUL" ? 0xE0 : 0xF0;
        if (is_64bit_mode() || *reg >= 8)
            result.bytes.push_back(compute_rex(is_64bit_mode(), std::nullopt, reg));
        result.bytes.push_back(0xF7);
        result.bytes.push_back(static_cast<uint8_t>(subcode | (*reg & 0x7)));
        return result;
    }

    if (mnemonic == "IMUL") {
        if (inst.operands.size() == 1 &&
            inst.operands[0].kind == IROperandKind::Register) {
            const auto reg = encode_register_id(std::get<IRRegisterOperand>(inst.operands[0].value).name);
            if (!reg) { errors.push_back("bad register in IMUL"); return result; }
            if (is_64bit_mode()) result.bytes.push_back(0x48);
            result.bytes.push_back(0xF7);
            result.bytes.push_back(static_cast<uint8_t>(0xE8 | (*reg & 0x7)));
            return result;
        }
        if (inst.operands.size() == 2 &&
            inst.operands[0].kind == IROperandKind::Register &&
            inst.operands[1].kind == IROperandKind::Register) {
            const auto dst = encode_register_id(std::get<IRRegisterOperand>(inst.operands[0].value).name);
            const auto src = encode_register_id(std::get<IRRegisterOperand>(inst.operands[1].value).name);
            if (!dst || !src) { errors.push_back("bad register in IMUL"); return result; }
            if (is_64bit_mode()) result.bytes.push_back(compute_rex(true, dst, src));
            result.bytes.push_back(0x0F);
            result.bytes.push_back(0xAF);
            result.bytes.push_back(static_cast<uint8_t>(0xC0 | ((*dst & 0x7) << 3) | (*src & 0x7)));
            return result;
        }
        if (inst.operands.size() == 3 &&
            inst.operands[0].kind == IROperandKind::Register &&
            inst.operands[1].kind == IROperandKind::Register &&
            inst.operands[2].kind == IROperandKind::Immediate) {
            const auto dst = encode_register_id(std::get<IRRegisterOperand>(inst.operands[0].value).name);
            const auto src = encode_register_id(std::get<IRRegisterOperand>(inst.operands[1].value).name);
            if (!dst || !src) { errors.push_back("bad register in IMUL"); return result; }
            const int64_t imm = std::get<IRImmediateOperand>(inst.operands[2].value).value;
            if (is_64bit_mode()) result.bytes.push_back(compute_rex(true, src, dst));
            if (fits_i8(imm)) {
                result.bytes.push_back(0x6B);
                result.bytes.push_back(static_cast<uint8_t>(0xC0 | ((*src & 0x7) << 3) | (*dst & 0x7)));
                result.bytes.push_back(static_cast<uint8_t>(static_cast<int8_t>(imm)));
            } else {
                result.bytes.push_back(0x69);
                result.bytes.push_back(static_cast<uint8_t>(0xC0 | ((*src & 0x7) << 3) | (*dst & 0x7)));
                append_u32(result.bytes, static_cast<uint32_t>(imm));
            }
            return result;
        }
    }

    if (mnemonic == "ADC" || mnemonic == "SBB") {
        if (inst.operands.size() != 2 ||
            inst.operands[0].kind != IROperandKind::Register ||
            inst.operands[1].kind != IROperandKind::Register) {
            errors.push_back("x86 backend expects " + inst.mnemonic + " reg, reg");
            return result;
        }
        const auto dst = encode_register_id(std::get<IRRegisterOperand>(inst.operands[0].value).name);
        const auto src = encode_register_id(std::get<IRRegisterOperand>(inst.operands[1].value).name);
        if (!dst || !src) { errors.push_back("bad register in " + inst.mnemonic); return result; }
        const uint8_t opcode = mnemonic == "ADC" ? 0x11 : 0x19;
        if (is_64bit_mode()) result.bytes.push_back(compute_rex(true, src, dst));
        result.bytes.push_back(opcode);
        result.bytes.push_back(static_cast<uint8_t>(0xC0 | ((*src & 0x7) << 3) | (*dst & 0x7)));
        return result;
    }

    if (mnemonic == "MOVSX" || mnemonic == "MOVZX") {
        if (inst.operands.size() != 2) {
            errors.push_back("x86 backend expects " + inst.mnemonic + " with two operands");
            return result;
        }
        const auto& dst = inst.operands[0];
        const auto& src = inst.operands[1];
        const uint8_t subcode = mnemonic == "MOVSX" ? 0xBE : 0xB6;

        // MOVSX/MOVZX reg, reg — the DESTINATION is the reg field, the
        // SOURCE is the rm field.
        if (dst.kind == IROperandKind::Register && src.kind == IROperandKind::Register) {
            const auto d = encode_register_id(std::get<IRRegisterOperand>(dst.value).name);
            const auto s = encode_register_id(std::get<IRRegisterOperand>(src.value).name);
            if (!d || !s) { errors.push_back("bad register in " + inst.mnemonic); return result; }
            if (is_64bit_mode()) result.bytes.push_back(compute_rex(true, d, s));
            result.bytes.push_back(0x0F);
            result.bytes.push_back(subcode);
            result.bytes.push_back(static_cast<uint8_t>(0xC0 | ((*d & 0x7) << 3) | (*s & 0x7)));
            return result;
        }
        // MOVSX/MOVZX reg, [mem] — encoding: [REX] 0F B6/B7 modrm...
        if (dst.kind == IROperandKind::Register && src.kind == IROperandKind::Memory) {
            const auto d = encode_register_id(std::get<IRRegisterOperand>(dst.value).name);
            if (!d) { errors.push_back("bad register in " + inst.mnemonic); return result; }
            const auto& mem = std::get<IRMemoryOperand>(src.value);
            // Default-initialize then conditionally assign: a ternary between
            // parse_reg_id() and nullopt makes GCC 13's LTO optimizer lose the
            // initialization path and report a -Wmaybe-uninitialized false
            // positive on the optional payloads below.
            std::optional<uint8_t> mbase = std::nullopt;
            std::optional<uint8_t> midx = std::nullopt;
            if (mem.base) mbase = parse_reg_id(upper_copy(*mem.base));
            if (mem.index) midx = parse_reg_id(upper_copy(*mem.index));
            if (!mem.base && !mem.index) {
                errors.push_back(inst.mnemonic + " requires a base or index register");
                return result;
            }
            // REX (with W when the destination is a 64-bit register)
            if (is_64bit_mode()) {
                result.bytes.push_back(compute_rex(true, *d, mbase, midx));
            } else if ((mbase && *mbase >= 8) || (midx && *midx >= 8) || (*d >= 8)) {
                result.bytes.push_back(compute_rex(false, *d, mbase, midx));
            }
            result.bytes.push_back(0x0F);
            result.bytes.push_back(subcode);
            // Reuse the shared modrm/sib/disp emitter via encode_memory_operand32,
            // dropping its leading opcode+REX bytes.
            const size_t prefix_len = result.bytes.size();
            const auto encoded_mem = encode_memory_operand32(mem, *d, 0x90, is_64bit_mode(), errors);
            if (!errors.empty()) return result;
            // skip the REX + opcode that encode_memory_operand32 emitted
            size_t skip = (encoded_mem.bytes[0] & 0xF0) == 0x40 ? 2 : 1;
            result.bytes.insert(result.bytes.end(),
                                encoded_mem.bytes.begin() + skip,
                                encoded_mem.bytes.end());
            (void)prefix_len;
            return result;
        }
        errors.push_back("x86 backend expects " + inst.mnemonic + " reg, reg or reg, [mem]");
        return result;
    }

    if (mnemonic == "SAL" || mnemonic == "SAR") {
        if (inst.operands.size() != 2 ||
            inst.operands[0].kind != IROperandKind::Register) {
            errors.push_back("x86 backend expects " + inst.mnemonic + " reg, imm8 or reg, CL");
            return result;
        }
        const auto reg = encode_register_id(std::get<IRRegisterOperand>(inst.operands[0].value).name);
        if (!reg) { errors.push_back("bad register in " + inst.mnemonic); return result; }
        const uint8_t subcode = mnemonic == "SAL" ? 0xE0 : 0xF8;
        if (inst.operands[1].kind == IROperandKind::Immediate) {
            if (is_64bit_mode()) result.bytes.push_back(0x48);
            result.bytes.push_back(0xC1);
            result.bytes.push_back(static_cast<uint8_t>(subcode | (*reg & 0x7)));
            result.bytes.push_back(static_cast<uint8_t>(std::get<IRImmediateOperand>(inst.operands[1].value).value & 0xFF));
            return result;
        }
        if (inst.operands[1].kind == IROperandKind::Register || inst.operands[1].kind == IROperandKind::Symbol) {
            if (is_64bit_mode()) result.bytes.push_back(0x48);
            result.bytes.push_back(0xD3);
            result.bytes.push_back(static_cast<uint8_t>(subcode | (*reg & 0x7)));
            return result;
        }
    }

    if (mnemonic == "LOOP" || mnemonic == "LOOPE" || mnemonic == "LOOPNE") {
        if (inst.operands.size() != 1 || inst.operands[0].kind != IROperandKind::Symbol) {
            errors.push_back("x86 backend expects " + inst.mnemonic + " label");
            return result;
        }
        const auto& symbol = std::get<IRSymbolOperand>(inst.operands[0].value).name;
        uint8_t opcode = 0xE2;
        if (mnemonic == "LOOPE") opcode = 0xE1;
        if (mnemonic == "LOOPNE") opcode = 0xE0;
        result.bytes.push_back(opcode);
        auto it = text_symbol_offsets.find(symbol);
        if (it != text_symbol_offsets.end()) {
            const int64_t rel = static_cast<int64_t>(it->second) - static_cast<int64_t>(instruction_offset + 2);
            result.bytes.push_back(static_cast<uint8_t>(static_cast<int8_t>(rel)));
            return result;
        }
        result.bytes.push_back(0);
        IRRelocation relocation;
        relocation.section = IRSectionKind::Text;
        relocation.offset = instruction_offset + 1;
        relocation.symbol = symbol;
        relocation.kind = IRRelocationKind::PcRelative8;
        relocation.addend = 0;
        result.relocations.push_back(std::move(relocation));
        return result;
    }

    if (mnemonic.rfind("SET", 0) == 0) {
        if (inst.operands.size() != 1 ||
            inst.operands[0].kind != IROperandKind::Register) {
            errors.push_back("x86 backend expects SETcc reg8");
            return result;
        }
        const auto reg = encode_register_id(std::get<IRRegisterOperand>(inst.operands[0].value).name);
        if (!reg) { errors.push_back("bad register in " + inst.mnemonic); return result; }
        uint8_t cc = 0x94;
        if (mnemonic == "SETNZ" || mnemonic == "SETNE") cc = 0x95;
        else if (mnemonic == "SETC" || mnemonic == "SETB") cc = 0x92;
        else if (mnemonic == "SETNC" || mnemonic == "SETNB") cc = 0x93;
        else if (mnemonic == "SETO") cc = 0x90;
        else if (mnemonic == "SETNO") cc = 0x91;
        else if (mnemonic == "SETS") cc = 0x98;
        else if (mnemonic == "SETNS") cc = 0x99;
        else if (mnemonic == "SETG") cc = 0x9F;
        else if (mnemonic == "SETGE") cc = 0x9D;
        else if (mnemonic == "SETL") cc = 0x9C;
        else if (mnemonic == "SETLE") cc = 0x9E;
        result.bytes.push_back(0x0F);
        result.bytes.push_back(cc);
        result.bytes.push_back(static_cast<uint8_t>(0xC0 | (*reg & 0x7)));
        return result;
    }

    // Zero-operand instructions
    if (mnemonic == "CLC") { result.bytes = {0xF8}; return result; }
    if (mnemonic == "STC") { result.bytes = {0xF9}; return result; }
    if (mnemonic == "CMC") { result.bytes = {0xF5}; return result; }
    if (mnemonic == "CLD") { result.bytes = {0xFC}; return result; }
    if (mnemonic == "STD") { result.bytes = {0xFD}; return result; }
    if (mnemonic == "CBW" || mnemonic == "CWDE") { result.bytes = {0x98}; return result; }
    if (mnemonic == "CWD" || mnemonic == "CDQ") { result.bytes = {0x99}; return result; }
    if (mnemonic == "LAHF") { result.bytes = {0x9F}; return result; }
    if (mnemonic == "SAHF") { result.bytes = {0x9E}; return result; }
    if (mnemonic == "CPUID") { result.bytes = {0x0F, 0xA2}; return result; }
    if (mnemonic == "RDTSC") { result.bytes = {0x0F, 0x31}; return result; }
    if (mnemonic == "SYSCALL") { result.bytes = {0x0F, 0x05}; return result; }
    if (mnemonic == "SYSENTER") { result.bytes = {0x0F, 0x34}; return result; }
    if (mnemonic == "REP") { result.bytes = {0xF3}; return result; }

    // Rotates
    if (mnemonic == "ROL" || mnemonic == "ROR" || mnemonic == "RCL" || mnemonic == "RCR") {
        if (inst.operands.size() != 2 || inst.operands[0].kind != IROperandKind::Register) {
            errors.push_back("x86 backend expects " + inst.mnemonic + " reg, imm8 or reg, CL"); return result;
        }
        const auto reg = encode_register_id(std::get<IRRegisterOperand>(inst.operands[0].value).name);
        if (!reg) { errors.push_back("bad register in " + inst.mnemonic); return result; }
        uint8_t sub = 0;
        if (mnemonic == "ROL") sub = 0x00; else if (mnemonic == "ROR") sub = 0x08;
        else if (mnemonic == "RCL") sub = 0x10; else sub = 0x18;
        if (inst.operands[1].kind == IROperandKind::Immediate) {
            if (is_64bit_mode()) result.bytes.push_back(0x48);
            result.bytes.push_back(0xC1); result.bytes.push_back(static_cast<uint8_t>(0xC0 | (sub << 3) | (*reg & 0x7)));
            result.bytes.push_back(static_cast<uint8_t>(std::get<IRImmediateOperand>(inst.operands[1].value).value & 0xFF));
            return result;
        }
        if (is_64bit_mode()) result.bytes.push_back(0x48);
        result.bytes.push_back(0xD3); result.bytes.push_back(static_cast<uint8_t>(0xC0 | (sub << 3) | (*reg & 0x7)));
        return result;
    }

    // IDIV
    if (mnemonic == "IDIV") {
        if (inst.operands.size() != 1) {
            errors.push_back("x86 backend expects IDIV reg"); return result;
        }
        const auto reg = encode_register_id(std::get<IRRegisterOperand>(inst.operands[0].value).name);
        if (!reg) { errors.push_back("bad register in IDIV"); return result; }
        if (is_64bit_mode()) result.bytes.push_back(0x48);
        result.bytes.push_back(0xF7); result.bytes.push_back(static_cast<uint8_t>(0xF8 | (*reg & 0x7)));
        return result;
    }

    // BSWAP
    if (mnemonic == "BSWAP") {
        if (inst.operands.size() != 1) {
            errors.push_back("x86 backend expects BSWAP reg"); return result;
        }
        const auto reg = encode_register_id(std::get<IRRegisterOperand>(inst.operands[0].value).name);
        if (!reg) { errors.push_back("bad register in BSWAP"); return result; }
        // BSWAP r32 = 0F C8+r with NO REX: a 64-bit BSWAP swaps all eight
        // bytes, zeroing the upper four — a dword store of that result
        // would write zeros (the black-window bug). REX.W only for true
        // 64-bit names: RAX/RBX/RCX/RDX/RSI/RDI/RBP/RSP/R8-R15 (the
        // 32-bit forms EAX..EDI and R8D..R15D get no REX).
        {
            const std::string n = std::get<IRRegisterOperand>(inst.operands[0].value).name;
            const bool is64 = (n.rfind("E", 0) != 0) && (n.find('D') != n.size() - 1);
            if (is_64bit_mode() && is64) result.bytes.push_back(0x48);
        }
        result.bytes.push_back(0x0F); result.bytes.push_back(static_cast<uint8_t>(0xC8 | (*reg & 0x7)));
        return result;
    }

    // XCHG
    if (mnemonic == "XCHG") {
        if (inst.operands.size() != 2) {
            errors.push_back("x86 backend expects XCHG with two operands"); return result;
        }
        const auto& op1 = inst.operands[0];
        const auto& op2 = inst.operands[1];

        // XCHG reg, reg
        if (op1.kind == IROperandKind::Register && op2.kind == IROperandKind::Register) {
            const auto d = encode_register_id(std::get<IRRegisterOperand>(op1.value).name);
            const auto s = encode_register_id(std::get<IRRegisterOperand>(op2.value).name);
            if (!d || !s) { errors.push_back("bad register in XCHG"); return result; }
            if (is_64bit_mode()) result.bytes.push_back(compute_rex(true, s, d));
            result.bytes.push_back(0x87);
            result.bytes.push_back(static_cast<uint8_t>(0xC0 | ((*s & 0x7) << 3) | (*d & 0x7)));
            return result;
        }
        // XCHG reg, [mem] or XCHG [mem], reg
        if (op1.kind == IROperandKind::Register && op2.kind == IROperandKind::Memory) {
            const auto reg = encode_register_id(std::get<IRRegisterOperand>(op1.value).name);
            if (!reg) { errors.push_back("bad register in XCHG"); return result; }
            const auto encoded_mem = encode_memory_operand32(std::get<IRMemoryOperand>(op2.value), *reg, 0x87, is_64bit_mode(), errors);
            if (!errors.empty()) return result;
            adopt_memory_operand(result, encoded_mem, instruction_offset, is_64bit_mode());
            return result;
        }
        if (op1.kind == IROperandKind::Memory && op2.kind == IROperandKind::Register) {
            const auto reg = encode_register_id(std::get<IRRegisterOperand>(op2.value).name);
            if (!reg) { errors.push_back("bad register in XCHG"); return result; }
            const auto encoded_mem = encode_memory_operand32(std::get<IRMemoryOperand>(op1.value), *reg, 0x87, is_64bit_mode(), errors);
            if (!errors.empty()) return result;
            adopt_memory_operand(result, encoded_mem, instruction_offset, is_64bit_mode());
            return result;
        }
        errors.push_back("x86 backend expects XCHG reg,reg or reg,[mem]");
        return result;
    }

    // ENTER
    if (mnemonic == "ENTER") {
        if (inst.operands.size() != 2 || inst.operands[0].kind != IROperandKind::Immediate
            || inst.operands[1].kind != IROperandKind::Immediate) {
            errors.push_back("x86 backend expects ENTER imm16, imm8"); return result;
        }
        auto fs = static_cast<uint16_t>(std::get<IRImmediateOperand>(inst.operands[0].value).value);
        auto nl = static_cast<uint8_t>(std::get<IRImmediateOperand>(inst.operands[1].value).value);
        result.bytes = {0xC8, static_cast<uint8_t>(fs & 0xFF), static_cast<uint8_t>((fs >> 8) & 0xFF), nl};
        return result;
    }

    // BT/BTS/BTR/BTC
    if (mnemonic == "BT" || mnemonic == "BTS" || mnemonic == "BTR" || mnemonic == "BTC") {
        if (inst.operands.size() != 2 || inst.operands[0].kind != IROperandKind::Register
            || inst.operands[1].kind != IROperandKind::Register) {
            errors.push_back("x86 backend expects " + inst.mnemonic + " reg, reg"); return result;
        }
        const auto d = encode_register_id(std::get<IRRegisterOperand>(inst.operands[0].value).name);
        const auto s = encode_register_id(std::get<IRRegisterOperand>(inst.operands[1].value).name);
        if (!d || !s) { errors.push_back("bad register"); return result; }
        uint8_t op = 0xA3; if (mnemonic == "BTS") op = 0xAB; else if (mnemonic == "BTR") op = 0xB3; else if (mnemonic == "BTC") op = 0xBB;
        if (is_64bit_mode()) result.bytes.push_back(0x48);
        result.bytes.push_back(0x0F); result.bytes.push_back(op);
        result.bytes.push_back(static_cast<uint8_t>(0xC0 | ((*s & 0x7) << 3) | (*d & 0x7)));
        return result;
    }

    // CMPXCHG / XADD
    if (mnemonic == "CMPXCHG" || mnemonic == "XADD") {
        if (inst.operands.size() != 2 || inst.operands[0].kind != IROperandKind::Register
            || inst.operands[1].kind != IROperandKind::Register) {
            errors.push_back("x86 backend expects " + inst.mnemonic + " reg, reg"); return result;
        }
        const auto d = encode_register_id(std::get<IRRegisterOperand>(inst.operands[0].value).name);
        const auto s = encode_register_id(std::get<IRRegisterOperand>(inst.operands[1].value).name);
        if (!d || !s) { errors.push_back("bad register"); return result; }
        uint8_t op = mnemonic == "CMPXCHG" ? 0xB1 : 0xC1;
        if (is_64bit_mode()) result.bytes.push_back(0x48);
        result.bytes.push_back(0x0F); result.bytes.push_back(op);
        result.bytes.push_back(static_cast<uint8_t>(0xC0 | ((*s & 0x7) << 3) | (*d & 0x7)));
        return result;
    }

    // CMOVcc (16 variants)
    if (mnemonic.rfind("CMOV", 0) == 0) {
        if (inst.operands.size() != 2 || inst.operands[0].kind != IROperandKind::Register
            || inst.operands[1].kind != IROperandKind::Register) {
            errors.push_back("x86 backend expects " + inst.mnemonic + " reg, reg"); return result;
        }
        const auto d = encode_register_id(std::get<IRRegisterOperand>(inst.operands[0].value).name);
        const auto s = encode_register_id(std::get<IRRegisterOperand>(inst.operands[1].value).name);
        if (!d || !s) { errors.push_back("bad register"); return result; }
        uint8_t cc = 0x44;
        if (mnemonic == "CMOVNZ" || mnemonic == "CMOVNE") cc = 0x45;
        else if (mnemonic == "CMOVC" || mnemonic == "CMOVB" || mnemonic == "CMOVNAE") cc = 0x42;
        else if (mnemonic == "CMOVNC" || mnemonic == "CMOVAE" || mnemonic == "CMOVNB") cc = 0x43;
        else if (mnemonic == "CMOVO") cc = 0x40;
        else if (mnemonic == "CMOVNO") cc = 0x41;
        else if (mnemonic == "CMOVS") cc = 0x48;
        else if (mnemonic == "CMOVNS") cc = 0x49;
        else if (mnemonic == "CMOVG" || mnemonic == "CMOVNLE") cc = 0x4F;
        else if (mnemonic == "CMOVGE" || mnemonic == "CMOVNL") cc = 0x4D;
        else if (mnemonic == "CMOVL" || mnemonic == "CMOVNGE") cc = 0x4C;
        else if (mnemonic == "CMOVLE" || mnemonic == "CMOVNG") cc = 0x4E;
        else if (mnemonic == "CMOVA" || mnemonic == "CMOVNBE") cc = 0x47;
        else if (mnemonic == "CMOVBE" || mnemonic == "CMOVNA") cc = 0x46;
        if (is_64bit_mode()) result.bytes.push_back(0x48);
        result.bytes.push_back(0x0F); result.bytes.push_back(cc);
        result.bytes.push_back(static_cast<uint8_t>(0xC0 | ((*s & 0x7) << 3) | (*d & 0x7)));
        return result;
    }

    // String ops
    if (mnemonic == "MOVSB") { result.bytes = {0xA4}; return result; }
    if (mnemonic == "MOVSW") { result.bytes = {0x66, 0xA5}; return result; }
    if (mnemonic == "MOVSD") { result.bytes = {0xA5}; return result; }
    if (mnemonic == "STOSB") { result.bytes = {0xAA}; return result; }
    if (mnemonic == "STOSW") { result.bytes = {0x66, 0xAB}; return result; }
    if (mnemonic == "STOSD") { result.bytes = {0xAB}; return result; }
    if (mnemonic == "LODSB") { result.bytes = {0xAC}; return result; }
    if (mnemonic == "LODSW") { result.bytes = {0x66, 0xAD}; return result; }
    if (mnemonic == "LODSD") { result.bytes = {0xAD}; return result; }

    // System/privilege-level instructions (OS-dev bootstrap essentials)
    if (mnemonic == "CLI") { result.bytes = {0xFA}; return result; }
    if (mnemonic == "STI") { result.bytes = {0xFB}; return result; }
    if (mnemonic == "HLT") { result.bytes = {0xF4}; return result; }

    // EFLAGS and all-registers stack ops (interrupt handler prologues)
    if (mnemonic == "PUSHF" || mnemonic == "PUSHFD") { result.bytes = {0x9C}; return result; }
    if (mnemonic == "POPF" || mnemonic == "POPFD") { result.bytes = {0x9D}; return result; }
    if (mnemonic == "PUSHA" || mnemonic == "PUSHAD") { result.bytes = {0x60}; return result; }
    if (mnemonic == "POPA" || mnemonic == "POPAD") { result.bytes = {0x61}; return result; }

    // Return from interrupt (32-bit: IRET = IRETD = CF)
    if (mnemonic == "IRET" || mnemonic == "IRETD") { result.bytes = {0xCF}; return result; }

    // Task/ldt register access — 0F 00 /0 SLDT, /1 STR, /2 LLDT, /3 LTR, /4 VERR, /5 VERW
    if (mnemonic == "STR" || mnemonic == "LLDT" || mnemonic == "LTR" ||
        mnemonic == "VERR" || mnemonic == "VERW") {
        if (inst.operands.size() != 1 || inst.operands[0].kind != IROperandKind::Register) {
            errors.push_back("x86 backend expects " + mnemonic + " reg16");
            return result;
        }
        const uint8_t subcode = mnemonic == "STR" ? 1 : mnemonic == "LLDT" ? 2
                              : mnemonic == "LTR" ? 3 : mnemonic == "VERR" ? 4 : 5;
        const auto reg = encode_register_id(std::get<IRRegisterOperand>(inst.operands[0].value).name);
        if (!reg) {
            errors.push_back("x86 backend does not support that register in " + mnemonic);
            return result;
        }
        result.bytes.push_back(0x0F);
        result.bytes.push_back(0x00);
        result.bytes.push_back(static_cast<uint8_t>(0xC0 | (subcode << 3) | (*reg & 0x7)));
        return result;
    }

    // Far control transfers: JMPF/CALLF seg, offset (imm16, imm32|symbol)
    if (mnemonic == "JMPF" || mnemonic == "CALLF") {
        if (inst.operands.size() != 2 ||
            inst.operands[0].kind != IROperandKind::Immediate ||
            (inst.operands[1].kind != IROperandKind::Immediate &&
             inst.operands[1].kind != IROperandKind::Symbol)) {
            errors.push_back("x86 backend expects " + mnemonic + " imm16, imm32|symbol (seg, offset)");
            return result;
        }
        const int64_t seg = std::get<IRImmediateOperand>(inst.operands[0].value).value;
        int64_t off = 0;
        if (inst.operands[1].kind == IROperandKind::Immediate) {
            off = std::get<IRImmediateOperand>(inst.operands[1].value).value;
        } else {
            const std::string& name = std::get<IRSymbolOperand>(inst.operands[1].value).name;
            auto it = text_symbol_offsets.find(name);
            if (it == text_symbol_offsets.end()) {
                // The size-probe pass encodes with empty maps; emit the
                // full-size placeholder so sizing stays correct.
                if (text_symbol_offsets.empty()) {
                    result.bytes.push_back(mnemonic == "JMPF" ? 0xEA : 0x9A);
                    append_u32(result.bytes, 0);
                    result.bytes.push_back(0);
                    result.bytes.push_back(0);
                    return result;
                }
                errors.push_back("x86 backend cannot resolve far target " + name + " in " + mnemonic);
                return result;
            }
            off = static_cast<int64_t>(it->second);
        }
        if (seg < 0 || seg > 0xFFFF) {
            errors.push_back("x86 backend expects a 16-bit segment in " + mnemonic);
            return result;
        }
        result.bytes.push_back(mnemonic == "JMPF" ? 0xEA : 0x9A);
        append_u32(result.bytes, static_cast<uint32_t>(off));
        result.bytes.push_back(static_cast<uint8_t>(seg & 0xFF));
        result.bytes.push_back(static_cast<uint8_t>((seg >> 8) & 0xFF));
        return result;
    }

    if (mnemonic == "IN" || mnemonic == "OUT") {
        // IN AL,DX = EC | IN EAX,DX = ED | IN AL,imm8 = E4 ib | IN EAX,imm8 = E5 ib
        // OUT DX,AL = EE | OUT DX,EAX = EF | OUT imm8,AL = E6 ib | OUT imm8,EAX = E7 ib
        // DASM order: IN acc, port — OUT port, acc. Locate the port operand
        // (DX or imm8) and the accumulator (AL/AX/EAX) whichever side each is on.
        if (inst.operands.size() != 2) {
            errors.push_back("x86 backend expects " + inst.mnemonic + " with two operands (port, accumulator)");
            return result;
        }
        auto reg_name = [](const IROperand& op) -> std::string {
            if (op.kind != IROperandKind::Register) return "";
            return upper_copy(std::get<IRRegisterOperand>(op.value).name);
        };
        const bool is_out = mnemonic == "OUT";
        const IROperand* port_operand = nullptr;
        const IROperand* acc_operand = nullptr;
        for (const auto& op : inst.operands) {
            const std::string name = reg_name(op);
            const bool is_port_reg = name == "DX";
            const bool is_acc_reg = name == "AL" || name == "AX" || name == "EAX";
            if (op.kind == IROperandKind::Immediate) {
                port_operand = &op;
            } else if (is_port_reg) {
                port_operand = &op;
            } else if (is_acc_reg) {
                acc_operand = &op;
            }
        }
        if (!port_operand || !acc_operand) {
            errors.push_back("x86 backend expects " + inst.mnemonic +
                             " with AL/AX/EAX and DX or imm8 — e.g. IN AL, DX / OUT 0x20, AL");
            return result;
        }
        const std::string acc_name = reg_name(*acc_operand);
        // AX is a genuine 16-bit I/O: operand-size prefix + the 16-bit form.
        // EAX uses the 32-bit forms; AL the 8-bit forms.
        const bool is_ax = acc_name == "AX";
        const bool wide = acc_name == "EAX";
        const bool port_is_dx = reg_name(*port_operand) == "DX";
        if (port_is_dx) {
            if (is_ax) {
                result.bytes = {0x66, static_cast<uint8_t>(is_out ? 0xEF : 0xED)};
            } else {
                result.bytes = {static_cast<uint8_t>(wide ? (is_out ? 0xEF : 0xED)
                                                          : (is_out ? 0xEE : 0xEC))};
            }
            return result;
        }
        if (port_operand->kind == IROperandKind::Immediate) {
            const int64_t p = std::get<IRImmediateOperand>(port_operand->value).value;
            if (p < 0 || p > 255) {
                errors.push_back("x86 backend only supports fixed ports 0-255 (use DX for wider ports)");
                return result;
            }
            if (is_ax) {
                result.bytes = {0x66, static_cast<uint8_t>(is_out ? 0xE7 : 0xE5),
                                static_cast<uint8_t>(p)};
            } else {
                result.bytes = {static_cast<uint8_t>(wide ? (is_out ? 0xE7 : 0xE5)
                                                          : (is_out ? 0xE6 : 0xE4)),
                                static_cast<uint8_t>(p)};
            }
            return result;
        }
        errors.push_back("x86 backend expects DX or imm8 as the port operand for " + inst.mnemonic);
        return result;
    }

    if (mnemonic == "LGDT" || mnemonic == "LIDT") {
        // 0F 01 /2 (LGDT m) / /3 (LIDT m). In 32-bit mode the descriptor
        // is m16&32, which needs the operand-size prefix (66 0F 01 /x);
        // without it the CPU reads an m32&16 form and loads garbage.
        if (inst.operands.size() != 1 || inst.operands[0].kind != IROperandKind::Memory) {
            errors.push_back("x86 backend expects " + inst.mnemonic + " [mem]");
            return result;
        }
        const uint8_t subcode = mnemonic == "LGDT" ? 2 : 3;
        const auto encoded_mem = encode_memory_operand32(std::get<IRMemoryOperand>(inst.operands[0].value),
                                                         subcode, 0x01, is_64bit_mode(), errors);
        if (!errors.empty()) return result;
        // 32-bit mode: the native 0F 01 /x form already reads the m16&32
        // descriptor (16-bit limit + 32-bit base) — no 0x66 prefix, which
        // would switch to the m16&16 form. encode_memory_operand32 emits
        // opcode+modrm+disp with opcode = 0x01; the 0F escape goes first.
        // Build the final bytes = 0F 01 + modrm + disp. adopt_memory_operand
        // would overwrite result.bytes with encoded_mem.bytes (dropping the
        // 0F), so record the relocation inline with the +1 prefix shift.
        result.bytes = encoded_mem.bytes;
        result.bytes.insert(result.bytes.begin(), 0x0F);
        if (encoded_mem.has_symbol_relocation) {
            IRRelocation relocation;
            relocation.section = IRSectionKind::Text;
            relocation.offset = instruction_offset + encoded_mem.displacement_offset + 1;
            relocation.symbol = encoded_mem.relocation_symbol;
            relocation.kind = IRRelocationKind::Absolute32;
            relocation.addend = encoded_mem.relocation_addend;
            result.relocations.push_back(std::move(relocation));
        }
        return result;
    }

    if (mnemonic == "MOVCR" || (mnemonic == "MOV" && inst.operands.size() == 2 &&
        ((inst.operands[0].kind == IROperandKind::Register &&
          upper_copy(std::get<IRRegisterOperand>(inst.operands[0].value).name).rfind("CR", 0) == 0) ||
         (inst.operands[1].kind == IROperandKind::Register &&
          upper_copy(std::get<IRRegisterOperand>(inst.operands[1].value).name).rfind("CR", 0) == 0)))) {
        // MOV CRn, reg = 0F 22 /r ; MOV reg, CRn = 0F 20 /r
        // movcr_syntax note: parse_reg_id does not know CRn, so the generic
        // MOV path rejects it earlier; this branch never sees mixed forms.
        errors.push_back("x86 backend does not yet support control-register moves (MOV CRn, reg)");
        return result;
    }

    errors.push_back("x86 backend does not yet support instruction: " + inst.mnemonic);
    return result;
}

IRProgram X86Backend::adjust_program_for_encoded_text(
    const IRProgram& program,
    const std::unordered_map<uint64_t, uint64_t>& text_offset_map) const {
    IRProgram adjusted = program;

    for (auto& symbol : adjusted.symbols) {
        if (symbol.section != IRSectionKind::Text) {
            continue;
        }
        auto it = text_offset_map.find(symbol.offset);
        if (getenv("DASM_SIZE_DEBUG") && symbol.name.find("text_str_eq") != std::string::npos)
            fprintf(stderr, "[adjust] %s logical=%llu -> byte=%llu\n", symbol.name.c_str(),
                    (unsigned long long)symbol.offset, (unsigned long long)it->second);
        if (it != text_offset_map.end()) {
            symbol.offset = it->second;
        }
    }

    for (auto& relocation : adjusted.relocations) {
        if (relocation.section != IRSectionKind::Text) {
            continue;
        }
        auto it = text_offset_map.find(relocation.offset);
        if (it != text_offset_map.end()) {
            relocation.offset = it->second;
        }
    }

    return adjusted;
}

bool X86Backend::is_64bit_mode() const {
    return mode_ == X86BackendMode::X86_64;
}

} // namespace Assembler