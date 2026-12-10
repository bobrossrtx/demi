#pragma once
// ---------------------------------------------------------------------------
// src/isa/encoding.hpp - the single source of truth for Demi bytecode
// instruction encodings, and the load-time bytecode validator (G1).
//
// Every fact here is derived from what the VM handlers actually read
// (src/engine/opcodes/*.cpp and the inlined dispatcher) and what the
// assembler emits (AssemblerEngine::enc_*). When those two disagreed
// historically, the handler's read decided -- the validator must mirror
// execution, not intent.
//
// Layering: like opcodes.hpp, this header includes nothing from the
// engine, assembler, codegen, or language. Consumers (all of them):
//   - validate_bytecode(): load-time gate, called from the program
//     loaders (main.cpp, engine_api.cpp) before any execution.
//   - instruction_length_at(): replaces CodeGen::get_instruction_length
//     (native codegen walk, debugger listing).
//
// Register bound: bytecode register operands index the CPU's register
// array. The array holds DemiEngine_Registers::TOTAL_REGISTERS == 138
// entries (src/engine/cpu_registers.hpp); that header belongs to the
// engine layer, so the bound is restated here and pinned by a unit test
// (bytecode_validation_tests.cpp).
// ---------------------------------------------------------------------------

#include "opcodes.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace demi {
namespace isa {

// Register-array bound for bytecode register operands. Must equal
// DemiEngine_Registers::TOTAL_REGISTERS (pinned by unit test).
constexpr size_t k_bytecode_register_count = 138;

// How the decoder derives an instruction's length.
enum class OpKind : uint8_t {
    // Fixed length in each address mode (fixed_len32 / fixed_len64).
    kFixed = 0,
    // Length = addr_base + address size (4 in 32-bit mode, 8 in 64-bit):
    // LOAD, STORE, FSTCW, FLDCW.
    kAddrSize,
    // FPU memory forms: a variant byte at pc+1 selects the length
    // (family rules in decode_instruction).
    kFpuMem,
    // DB (0x40): opcode + target byte + length byte + `length` data bytes.
    kDb,
    // DEBUG/exception family (0x42): sub-op byte at pc+1 selects the form.
    kDebug,
    // REP (0x2F): consumes the following string op when present.
    kRep,
    // Byte assembles but no dispatch case routes to a handler: executing
    // it always raises CPUException("Invalid opcode"). Rejected for
    // reachable code at load time.
    kUnroutable,
};

struct OpEncoding {
    OpKind kind;
    uint8_t fixed_len32;  // kFixed: total bytes in 32-bit mode
    uint8_t fixed_len64;  // kFixed: total bytes in 64-bit mode
    uint8_t addr_base;    // kAddrSize: length = addr_base + address size
    // Bit i set: the byte at pc+1+i is a register operand. Only offsets
    // 1..4 occur in the ISA.
    uint8_t reg_mask;
    // Offset of the imm32 jump/call target from pc, 0xFF = none.
    // Applies to code targets only (JMP/Jcc/CALL/LOOP*/TRY_PUSH); data
    // addresses (LOAD_IMM, LEA, SWAP, ...) are not code targets.
    uint8_t target_off;
    // Instruction pushes a return address at pc + length (CALL): the
    // return site is an additional reachable boundary.
    bool is_call;
    // Control flow never continues at pc + length (unconditional JMP);
    // the walker must not enqueue a fallthrough edge.
    bool no_fallthrough;
};

// Result of decoding one instruction.
struct Decoded {
    bool valid;        // false: malformed (truncated, bad register index)
    bool unroutable;   // false: opcode never reaches a handler
    bool halts;        // control flow terminates after this instruction
    uint16_t length;   // bytes the VM consumes (opcode included)
    uint32_t target;   // code target (has_target)
    bool has_target;
    bool is_call;
    // MODE32/MODE64: the following instructions decode in the other mode.
    bool flips_mode;
    // Unconditional control transfer: no fallthrough edge exists.
    bool no_fallthrough;
};

constexpr uint8_t k_no_target = 0xFF;

namespace detail {

// Format a hex number for diagnostics (4 digits, PC-style).
inline std::string hex32(uint32_t v) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%04X", v);
    return std::string(buf);
}

constexpr uint8_t reg_at(unsigned operand_index) {
    // operand_index is the offset from pc (1-based): bit (index-1).
    return static_cast<uint8_t>(1u << (operand_index - 1));
}

constexpr OpEncoding fixed(uint8_t len, uint8_t regs = 0, uint8_t target = k_no_target,
                           bool call = false, bool no_fallthrough = false) {
    return OpEncoding{OpKind::kFixed, len, len, 0, regs, target, call, no_fallthrough};
}

// Same length in both modes today; kept explicit for future divergence.
constexpr OpEncoding addr_size(uint8_t base, uint8_t regs = 0) {
    return OpEncoding{OpKind::kAddrSize, 0, 0, base, regs, k_no_target, false, false};
}

constexpr OpEncoding fpu(uint8_t regs = 0) {
    return OpEncoding{OpKind::kFpuMem, 0, 0, 0, regs, k_no_target, false, false};
}

constexpr OpEncoding unroutable() {
    return OpEncoding{OpKind::kUnroutable, 0, 0, 0, 0, k_no_target, false, false};
}

// Build the 256-entry encoding table from the ISA audit of the handlers.
constexpr std::array<OpEncoding, 256> make_encoding_table() {
    std::array<OpEncoding, 256> t{};
    for (auto& e : t) e = unroutable();

    auto set = [&t](uint8_t op, OpEncoding e) { t[op] = e; };

    // -- 1-byte, no operands, fallthrough -------------------------------
    set(0x00, fixed(1));                                    // NOP
    for (uint8_t op : {0x2A, 0x2B, 0x2C, 0x2D})             // CPUID RDTSC SYSCALL SYSENTER
        set(op, fixed(1));
    for (uint8_t op : {0x4A, 0x4B, 0x4C, 0x4D, 0x4E, 0x4F,  // CLC..LAHF
                       0x74, 0x75, 0x76, 0x77, 0x78})       // SAHF CBW CWDE CWD CDQ
        set(op, fixed(1));
    for (uint8_t op : {0x9A, 0x9B, 0x9C, 0x9D, 0x9E, 0x9F,  // MOVSB..STOSD
                       0xB7, 0xB8, 0xB9})                   // LODSB/LODSW/LODSD
        set(op, fixed(1));
    for (uint8_t op : {0xAA, 0xAB, 0xAC, 0xAD, 0xAE, 0xAF,  // FSIN..FCHS
                       0xB0, 0xB1, 0xB5, 0xB6})             // FINIT FCLEX FCOMPP FUCOMPP
        set(op, fixed(1));
    for (uint8_t op : {0xD4, 0xD5, 0xD6, 0xD7, 0xD8,        // VADD..VCMPGT
                       0xD9, 0xDA, 0xDB})                   // VCMPGT PACKB UNPACKB
        set(op, fixed(1));
    set(0xFA, fixed(1));                                    // CLI
    set(0xFB, fixed(1));                                    // STI

    // -- 1-byte, terminal (dynamic or no following control flow) --------
    set(0xFF, fixed(1));                                    // HALT: stops
    // RET (0x1B) and IRET (0xCF) resume at a data-dependent PC (their
    // return sites are covered by the CALL / interrupt edges that pushed
    // them); the walker treats them as terminal.
    set(0x1B, fixed(1));                                    // RET: PC from stack
    set(0xCF, fixed(1));                                    // IRET: PC from frame

    // -- 2-byte, one register operand -----------------------------------
    for (uint8_t op : {0x08, 0x09, 0x12, 0x13, 0x17,        // PUSH POP INC DEC NOT
                       0x1C, 0x1D,                          // PUSH_ARG POP_ARG
                       0x5D, 0x5E, 0x59,                    // INC64 DEC64 NOT64
                       0x68, 0x69,                          // PUSHEX POPEX
                       0xF8})                               // BSWAP
        set(op, fixed(2, reg_at(1)));
    for (uint8_t op = 0xEB; op <= 0xF6; ++op)               // SETcc
        set(op, fixed(2, reg_at(1)));
    set(0xCD, fixed(2));                                    // INT: vector byte, not a register

    // -- 1-byte, flag stack ops ------------------------------------------
    set(0x1E, fixed(1));                                    // PUSH_FLAG
    set(0x1F, fixed(1));                                    // POP_FLAG

    // -- 3-byte, register + port byte (I/O family) ----------------------
    for (uint8_t op = 0x30; op <= 0x39; ++op)
        set(op, fixed(3, reg_at(1)));

    // -- 3-byte, two register operands ----------------------------------
    for (uint8_t op : {0x02, 0x03, 0x04, 0x0A, 0x10, 0x11,  // ADD SUB MOV CMP MUL DIV
                       0x14, 0x15, 0x16, 0x29,              // AND OR XOR MOD
                       0x44, 0x45, 0x46, 0x47,              // ADC SBB IMUL IDIV
                       0x50, 0x51, 0x52, 0x5C,              // ADD64 SUB64 MOV64 CMP64
                       0x60, 0x61, 0x62, 0x63, 0x64, 0x65,  // MOVEX..CMPEX
                       0x72,                                // MODECMP
                       0xF7, 0xF9, 0xFC,                    // XCHG MOVSX MOVZX
                       0xBE, 0xBF})                         // CMPXCHG XADD
        set(op, fixed(3, reg_at(1) | reg_at(2)));
    for (uint8_t op = 0x3A; op <= 0x3F; ++op)               // CMOVO..CMOVNZ
        set(op, fixed(3, reg_at(1) | reg_at(2)));
    for (uint8_t op = 0x6A; op <= 0x6F; ++op)               // CMOVS..CMOVLE
        set(op, fixed(3, reg_at(1) | reg_at(2)));
    set(0xFD, fixed(3, reg_at(1) | reg_at(2)));             // CMOVA
    set(0xFE, fixed(3, reg_at(1) | reg_at(2)));             // CMOVBE
    set(0x41, fixed(3, reg_at(1) | reg_at(2)));             // LOADR
    set(0x43, fixed(3, reg_at(1) | reg_at(2)));             // STORER

    // -- 3-byte, reg + imm8 (second byte is data, not a register) -------
    for (uint8_t op : {0x18, 0x19, 0x48, 0x49,              // SHL SHR SAL SAR
                       0x5A, 0x5B,                          // SHL64 SHR64
                       0x79, 0x7A, 0x7E, 0x7F,              // ROL ROR RCL RCR
                       0xBA, 0xBB, 0xBC, 0xBD})             // BT BTS BTR BTC
        set(op, fixed(3, reg_at(1)));

    // -- 3-byte, two XMM register operands (SSE reg-reg) ----------------
    for (uint8_t op = 0x80; op <= 0x8B; ++op)
        set(op, fixed(3, reg_at(1) | reg_at(2)));
    for (uint8_t op = 0x8D; op <= 0x98; ++op)
        set(op, fixed(3, reg_at(1) | reg_at(2)));

    // -- 4-byte ----------------------------------------------------------
    for (uint8_t op : {0x54, 0x55, 0x56, 0x57, 0x58, 0x5F}) // MUL64..MOD64 (3 regs)
        set(op, fixed(4, reg_at(1) | reg_at(2) | reg_at(3)));
    set(0x8C, fixed(4, reg_at(1) | reg_at(2)));             // CMPPS: + predicate byte
    set(0x99, fixed(4, reg_at(1) | reg_at(2)));             // CMPPD: + predicate byte

    // -- 5-byte jumps: opcode + imm32 absolute target --------------------
    // JMP is unconditional: no fallthrough edge. The conditional jumps and
    // LOOP family fall through when their condition is false.
    set(0x05, fixed(5, 0, 1, false, true));                 // JMP
    for (uint8_t op : {0x0B, 0x0C, 0x0D, 0x0E, 0x0F,        // JZ JNZ JS JNS JC
                       0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28,   // JNC..JLE
                       0x7B, 0x7C, 0x7D})                   // LOOP LOOPE LOOPNE
        set(op, fixed(5, 0, 1));
    set(0x1A, fixed(5, 0, 1, true));                        // CALL

    // -- 6-byte: register + imm32 data address (not a code target) ------
    set(0x01, fixed(6, reg_at(1)));                         // LOAD_IMM
    set(0x20, fixed(6, reg_at(1)));                         // LEA
    set(0x21, fixed(6, reg_at(1)));                         // SWAP
    set(0xDE, fixed(6, reg_at(1)));                         // LEA_RODATA

    // -- 10-byte ----------------------------------------------------------
    set(0x53, fixed(10, reg_at(1)));                        // LOAD_IMM64
    set(0x66, fixed(10, reg_at(1)));                        // LOADEX
    set(0x67, fixed(10, reg_at(1)));                        // STOREX

    // -- address-size forms ----------------------------------------------
    set(0x06, addr_size(2, reg_at(1)));                     // LOAD
    set(0x07, addr_size(2, reg_at(1)));                     // STORE
    set(0xB2, addr_size(1));                                // FSTCW (no variant byte)
    set(0xB3, addr_size(1));                                // FLDCW (no variant byte)

    // -- FPU memory forms (variant byte at pc+1) --------------------------
    set(0xA0, fpu());                                       // FLD
    set(0xA1, fpu());                                       // FST
    set(0xA2, fpu());                                       // FSTP
    set(0xA3, fpu());                                       // FILD
    set(0xA4, fpu());                                       // FIST
    set(0xA5, fpu());                                       // FISTP
    set(0xA6, fpu());                                       // FADD
    set(0xA7, fpu());                                       // FSUB
    set(0xA8, fpu());                                       // FMUL
    set(0xA9, fpu());                                       // FDIV
    set(0xB4, fpu());                                       // FSTSW

    // -- variable families -------------------------------------------------
    set(0x40, OpEncoding{OpKind::kDb, 0, 0, 0, 0, k_no_target, false, false});
    set(0x42, OpEncoding{OpKind::kDebug, 0, 0, 0, 0, 2, false, false});  // TRY_PUSH target @+2
    set(0x2F, OpEncoding{OpKind::kRep, 0, 0, 0, 0, k_no_target, false, false});

    // -- 1-byte mode switches (mode handled by the walker) ----------------
    set(0x70, fixed(1));                                    // MODE32
    set(0x71, fixed(1));                                    // MODE64

    // -- 1-byte prefix: WIDE latches dword semantics for the next memory op
    set(0xDF, fixed(1));

    // -- unroutable: assemble but always CPUException at runtime ----------
    // ENTER (0x2E), MODEFLAG (0x73), AVX families, MMX family. See
    // dispatch_opcode's default case (opcodes_consolidated.cpp) and the
    // encoding audit (notes/isa-encoding-audit.md section 5).
    // (Already the table default; listed for documentation.)

    return t;
}

constexpr std::array<OpEncoding, 256> k_op_encodings = make_encoding_table();

}  // namespace detail

// Decode one instruction at `pos`. Never reads out of bounds: every
// program access is guarded by `size`. `mode64` selects the address-size
// forms' lengths (LOAD/STORE/FPU memory variants/FSTCW/FLDCW).
inline Decoded decode_instruction(const uint8_t* program, size_t pos, size_t size,
                                  bool mode64) {
    Decoded d{};
    d.valid = false;
    d.has_target = false;
    d.is_call = false;
    d.halts = false;
    d.flips_mode = false;
    d.no_fallthrough = false;
    d.length = 1;

    const uint8_t op = program[pos];
    const OpEncoding& e = detail::k_op_encodings[op];

    // Fixed / address-size forms.
    if (e.kind == OpKind::kFixed || e.kind == OpKind::kAddrSize) {
        size_t len;
        if (e.kind == OpKind::kFixed) {
            len = mode64 ? e.fixed_len64 : e.fixed_len32;
        } else {
            len = e.addr_base + (mode64 ? 8u : 4u);
        }
        if (pos + len > size) {
            return d;  // truncated: operand bytes run past the image
        }
        d.length = static_cast<uint16_t>(len);
        for (unsigned i = 0; i < 4; ++i) {
            if (e.reg_mask & (1u << i)) {
                if (program[pos + 1 + i] >= k_bytecode_register_count) {
                    return d;  // register index outside the CPU's register array
                }
            }
        }
        d.valid = true;
        if (e.target_off != k_no_target) {
            d.target = static_cast<uint32_t>(program[pos + e.target_off]) |
                       (static_cast<uint32_t>(program[pos + e.target_off + 1]) << 8) |
                       (static_cast<uint32_t>(program[pos + e.target_off + 2]) << 16) |
                       (static_cast<uint32_t>(program[pos + e.target_off + 3]) << 24);
            d.has_target = true;
            d.is_call = e.is_call;
        }
        d.flips_mode = (op == 0x70 || op == 0x71);
        d.no_fallthrough = e.no_fallthrough;
        d.halts = (op == 0xFF || op == 0x1B || op == 0xCF);
        return d;
    }

    // FPU memory forms: variant byte at pc+1 selects the shape.
    if (e.kind == OpKind::kFpuMem) {
        if (pos + 2 > size) return d;  // variant byte missing
        const uint8_t v = program[pos + 1];
        const size_t addr = mode64 ? 8u : 4u;
        size_t len;
        switch (op) {
            case 0xA0:  // FLD: 0/1 mem, 2 imm64, 3 ST(i); unknown halts
                if (v <= 1) len = 2 + addr;
                else if (v == 2) len = 10;
                else if (v == 3) len = 3;
                else { d.length = 2; d.halts = true; d.valid = true; return d; }
                break;
            case 0xA1:  // FST / FSTP: 0/1 mem, 3 ST(i); unknown halts
            case 0xA2:
                if (v <= 1) len = 2 + addr;
                else if (v == 3) len = 3;
                else { d.length = 2; d.halts = true; d.valid = true; return d; }
                break;
            case 0xA6:  // FADD/FSUB/FMUL/FDIV: 0/1 mem, 2 imm64; unknown halts
            case 0xA7:
            case 0xA8:
            case 0xA9:
                if (v <= 1) len = 2 + addr;
                else if (v == 2) len = 10;
                else { d.length = 2; d.halts = true; d.valid = true; return d; }
                break;
            case 0xA3:  // FILD: 0 imm32, else mem
                len = (v == 0) ? 6 : 2 + addr;
                break;
            case 0xA4:  // FIST/FISTP: mem forms
            case 0xA5:
                len = 2 + addr;
                break;
            case 0xB4:  // FSTSW: 0 mem, 1 AX; unknown halts without advancing
                if (v == 0) len = 2 + addr;
                else if (v == 1) len = 2;
                else { d.length = 1; d.halts = true; d.valid = true; return d; }
                break;
            default:
                return d;  // unreachable: table only routes the families above
        }
        if (pos + len > size) return d;  // truncated
        d.length = static_cast<uint16_t>(len);
        d.valid = true;
        return d;
    }

    // DB (0x40): opcode + target byte + length byte + data. The handler
    // clamps its memory writes and program reads; the validator only
    // requires the declared data to fit so the walk stays aligned.
    if (e.kind == OpKind::kDb) {
        if (pos + 3 > size) return d;  // need target + length bytes
        const size_t data_len = program[pos + 2];
        if (pos + 3 + data_len > size) return d;
        d.length = static_cast<uint16_t>(3 + data_len);
        d.valid = true;
        return d;
    }

    // DEBUG / exception family (0x42): sub-op byte at pc+1.
    if (e.kind == OpKind::kDebug) {
        if (pos + 2 > size) return d;  // sub-op byte missing
        switch (program[pos + 1]) {
            case 0x00:  // THROW reg
            case 0x03:  // GETOBJ reg
                if (pos + 3 > size) return d;
                if (program[pos + 2] >= k_bytecode_register_count) return d;
                d.length = 3;
                break;
            case 0x01:  // TRY_PUSH id32: handler PC = landing pad (code target)
                if (pos + 6 > size) return d;
                d.length = 6;
                d.target = static_cast<uint32_t>(program[pos + 2]) |
                           (static_cast<uint32_t>(program[pos + 3]) << 8) |
                           (static_cast<uint32_t>(program[pos + 4]) << 16) |
                           (static_cast<uint32_t>(program[pos + 5]) << 24);
                d.has_target = true;
                break;
            case 0x02:  // TRY_POP
                d.length = 2;
                break;
            default:
                d.unroutable = true;  // "Unknown exception sub-op" at runtime
                return d;
        }
        d.valid = true;
        return d;
    }

    // REP (0x2F): consumes the following string op when one is present.
    if (e.kind == OpKind::kRep) {
        if (pos + 1 >= size) {
            d.length = 1;
            d.halts = true;  // handler stops (no next byte to read)
            d.valid = true;
            return d;
        }
        const uint8_t next = program[pos + 1];
        const bool is_string = (next >= 0x9A && next <= 0x9F) || (next >= 0xB7 && next <= 0xB9);
        d.length = is_string ? 2 : 1;
        d.valid = true;
        return d;
    }

    // OpKind::kUnroutable: assembles, but no dispatch case routes to a
    // handler; execution always raises CPUException.
    d.unroutable = true;
    return d;
}

// Decode without register/target semantics: total length only. Used by
// linear walkers (native codegen, debugger listing) that must never
// fail; unknown or malformed bytes keep the historical length 1.
inline size_t instruction_length_at(const uint8_t* program, size_t pos, size_t size,
                                    bool mode64 = false) {
    Decoded d = decode_instruction(program, pos, size, mode64);
    if (!d.valid || d.unroutable) return 1;
    return d.length;
}

struct ValidationOptions {
    // Where execution starts (offset into `program`).
    uint32_t entry = 0;
    // Initial VM address mode (Config::architecture / DBC1 64-bit flag).
    bool initial_64bit = false;
};

// Load-time bytecode validator (G1). Walks every instruction boundary
// reachable from `entry` -- via fallthrough, static jump/call targets,
// CALL return sites, and TRY_PUSH landing pads -- in both address modes
// where a boundary is reachable in both. Rejects the image when any
// reachable instruction:
//   - is truncated (its operand bytes would run past the image),
//   - names a register index outside the CPU's register array,
//   - has an unroutable opcode (always CPUException at runtime),
//   - jumps or calls a target outside the image.
// Unreachable bytes (data sections, dead code) are not decoded: the VM
// never dispatches them.
//
// Returns true when the image is safe to execute. On failure returns
// false and fills *error with "PC 0x...: reason".
inline bool validate_bytecode(const std::vector<uint8_t>& program,
                              const ValidationOptions& opts,
                              std::string* error = nullptr) {
    auto fail = [&](size_t pc, const std::string& reason) {
        if (error) {
            *error = "PC 0x" + detail::hex32(static_cast<uint32_t>(pc)) + ": " + reason;
        }
        return false;
    };

    const size_t size = program.size();
    if (size == 0) {
        if (error) *error = "bytecode image is empty";
        return false;
    }
    if (opts.entry >= size) {
        if (error) {
            *error = "entry point 0x" + detail::hex32(opts.entry) +
                     " is outside the image";
        }
        return false;
    }

    // Visited map over (boundary, mode).
    std::vector<uint8_t> visited(size * 2, 0);
    std::vector<std::pair<uint32_t, bool>> stack;
    stack.push_back({opts.entry, opts.initial_64bit});

    while (!stack.empty()) {
        const auto [pc, mode64] = stack.back();
        stack.pop_back();
        const size_t state = static_cast<size_t>(pc) * 2 + (mode64 ? 1 : 0);
        if (visited[state]) continue;
        visited[state] = 1;

        const Decoded d = decode_instruction(program.data(), pc, size, mode64);
        if (d.unroutable) {
            char buf[80];
            std::snprintf(buf, sizeof(buf), "opcode 0x%02X has no handler (always faults)",
                          program[pc]);
            return fail(pc, buf);
        }
        if (!d.valid) {
            return fail(pc, "malformed instruction (truncated or invalid register index)");
        }
        if (d.has_target && d.target >= size) {
            return fail(pc, "jump/call target 0x" + detail::hex32(d.target) +
                                " is outside the image");
        }

        const bool next_mode = d.flips_mode ? !mode64 : mode64;
        if (!d.halts && !d.no_fallthrough) {
            const size_t next = static_cast<size_t>(pc) + d.length;
            if (next < size) stack.push_back({static_cast<uint32_t>(next), next_mode});
            // next == size: fell off the end, the dispatcher halts cleanly.
        }
        if (d.has_target) {
            stack.push_back({d.target, next_mode});
        }
        if (d.is_call) {
            const size_t ret = static_cast<size_t>(pc) + 5;  // CALL is 5 bytes
            if (ret < size) stack.push_back({static_cast<uint32_t>(ret), next_mode});
        }
    }
    return true;
}

// One-release transition hatch (G1): DEMI_BYTECODE_PERMISSIVE=1 downgrades
// load-time validation failures to warnings at the call sites.
inline bool bytecode_validation_permissive() {
    const char* v = std::getenv("DEMI_BYTECODE_PERMISSIVE");
    return v != nullptr && v[0] == '1';
}

}  // namespace isa
}  // namespace demi
