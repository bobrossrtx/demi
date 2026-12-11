#include "cli_debugger.hpp"

#include "../config.hpp"
#include "../engine/cpu.hpp"
#include "../engine/cpu_flags.hpp"
#include "../engine/cpu_registers.hpp"
#include "../engine/device_factory.hpp"
#include "../engine/sandbox_policy.hpp"
#include "../engine/vfs.hpp"
#include "../engine/virtual_disk.hpp"
#include "../debug/debug_handler.hpp"

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

// Consolidated dispatcher: single-instruction dispatch, no fusion. Stepping
// through it keeps PC/instruction correspondence exact, which the fused
// execute() loop does not guarantee.
extern void dispatch_opcode(CPU& cpu, const std::vector<uint8_t>& program, bool& running);
namespace CodeGen {
size_t get_instruction_length(uint8_t opcode_byte, const uint8_t* program, size_t pos, size_t size);
}

namespace DemiDebug {

namespace {

// ---------------------------------------------------------------------------
// Bytecode disassembly (debugger-local; reuses CodeGen's length table so
// instruction boundaries match the dispatcher's view exactly).
// ---------------------------------------------------------------------------

const char* opcode_name(uint8_t op) {
    switch (static_cast<Opcode>(op)) {
        case Opcode::NOP: return "NOP";
        case Opcode::LOAD_IMM: return "LOAD_IMM";
        case Opcode::ADD: return "ADD";
        case Opcode::SUB: return "SUB";
        case Opcode::MOV: return "MOV";
        case Opcode::JMP: return "JMP";
        case Opcode::LOAD: return "LOAD";
        case Opcode::STORE: return "STORE";
        case Opcode::PUSH: return "PUSH";
        case Opcode::POP: return "POP";
        case Opcode::CMP: return "CMP";
        case Opcode::JZ: return "JZ";
        case Opcode::JNZ: return "JNZ";
        case Opcode::JS: return "JS";
        case Opcode::JNS: return "JNS";
        case Opcode::JC: return "JC";
        case Opcode::JNC: return "JNC";
        case Opcode::JO: return "JO";
        case Opcode::JNO: return "JNO";
        case Opcode::JG: return "JG";
        case Opcode::JL: return "JL";
        case Opcode::JGE: return "JGE";
        case Opcode::JLE: return "JLE";
        case Opcode::MOD: return "MOD";
        case Opcode::MUL: return "MUL";
        case Opcode::DIV: return "DIV";
        case Opcode::INC: return "INC";
        case Opcode::DEC: return "DEC";
        case Opcode::AND: return "AND";
        case Opcode::OR: return "OR";
        case Opcode::XOR: return "XOR";
        case Opcode::NOT: return "NOT";
        case Opcode::SHL: return "SHL";
        case Opcode::SHR: return "SHR";
        case Opcode::CALL: return "CALL";
        case Opcode::RET: return "RET";
        case Opcode::PUSH_ARG: return "PUSH_ARG";
        case Opcode::POP_ARG: return "POP_ARG";
        case Opcode::PUSH_FLAG: return "PUSH_FLAG";
        case Opcode::POP_FLAG: return "POP_FLAG";
        case Opcode::LEA: return "LEA";
        case Opcode::SWAP: return "SWAP";
        case Opcode::LOADR: return "LOADR";
        case Opcode::STORER: return "STORER";
        case Opcode::LOAD_IMM64: return "LOAD_IMM64";
        case Opcode::ADD64: return "ADD64";
        case Opcode::SUB64: return "SUB64";
        case Opcode::MOV64: return "MOV64";
        case Opcode::MUL64: return "MUL64";
        case Opcode::DIV64: return "DIV64";
        case Opcode::AND64: return "AND64";
        case Opcode::OR64: return "OR64";
        case Opcode::XOR64: return "XOR64";
        case Opcode::NOT64: return "NOT64";
        case Opcode::SHL64: return "SHL64";
        case Opcode::SHR64: return "SHR64";
        case Opcode::CMP64: return "CMP64";
        case Opcode::INC64: return "INC64";
        case Opcode::DEC64: return "DEC64";
        case Opcode::MOD64: return "MOD64";
        case Opcode::MOVEX: return "MOVEX";
        case Opcode::ADDEX: return "ADDEX";
        case Opcode::SUBEX: return "SUBEX";
        case Opcode::MULEX: return "MULEX";
        case Opcode::DIVEX: return "DIVEX";
        case Opcode::CMPEX: return "CMPEX";
        case Opcode::PUSHEX: return "PUSHEX";
        case Opcode::POPEX: return "POPEX";
        case Opcode::LOADEX: return "LOADEX";
        case Opcode::STOREX: return "STOREX";
        case Opcode::INT: return "INT";
        case Opcode::IRET: return "IRET";
        case Opcode::CLI: return "CLI";
        case Opcode::STI: return "STI";
        case Opcode::HALT: return "HALT";
        case Opcode::INB: return "INB";
        case Opcode::OUTB: return "OUTB";
        case Opcode::INW: return "INW";
        case Opcode::OUTW: return "OUTW";
        case Opcode::INL: return "INL";
        case Opcode::OUTL: return "OUTL";
        case Opcode::INSTR: return "INSTR";
        case Opcode::OUTSTR: return "OUTSTR";
        case Opcode::MODE32: return "MODE32";
        case Opcode::MODE64: return "MODE64";
        case Opcode::MODECMP: return "MODECMP";
        case Opcode::WIDE: return "WIDE";
        case Opcode::DB: return "DB";
        default: return nullptr;
    }
}

// Jump family with an imm32 target (op + 4-byte address).
bool is_jump_imm32(uint8_t op) {
    switch (op) {
        case 0x05:  // JMP
        case 0x0B:  // JZ
        case 0x0C:  // JNZ
        case 0x0D:  // JS
        case 0x0E:  // JNS
        case 0x0F:  // JC
        case 0x1A:  // CALL
        case 0x22:  // JNC
        case 0x23:  // JO
        case 0x24:  // JNO
        case 0x25:  // JG
        case 0x26:  // JL
        case 0x27:  // JGE
        case 0x28:  // JLE
            return true;
        default:
            return false;
    }
}

// Operand layout groups.
// 3-byte ALU: op reg1 reg2 (legacy 0x10-0x1F family + extended-register ops,
// plus CMP64/INC64/DEC64/NOT64 which the assembler emits as 2-reg forms —
// the debugger decodes what the assembler actually emits, byte-verified:
//   CMP R9, R5 (extended) → 5C 09 0F (CMP64 R9, R15? — 3 bytes, 2 operands)
//   INC R9 (extended)     → 5D 09       (INC64 R9, 2 bytes)
bool is_2reg_opcode(uint8_t op) {    switch (static_cast<Opcode>(op)) {
        case Opcode::ADD: case Opcode::SUB:
        case Opcode::MOV: case Opcode::CMP:
        case Opcode::MUL: case Opcode::DIV:
        case Opcode::AND: case Opcode::OR:
        case Opcode::XOR: case Opcode::SHL:
        case Opcode::SHR: case Opcode::MOD:
        case Opcode::MOVEX: case Opcode::ADDEX:
        case Opcode::SUBEX: case Opcode::MULEX:
        case Opcode::DIVEX: case Opcode::CMPEX:
        case Opcode::CMP64: case Opcode::ADD64:
        case Opcode::SUB64: case Opcode::MOV64:
            return true;
        default:
            return false;
    }
}

// 4-byte ALU: op dst src1 src2. The 0x50-0x5F family is NOT uniform — the
// assembler/handlers split per-mnemonic (byte-verified against the emitted
// hex and each handler's operand reads):
//   4-byte (enc_alu_3reg, handlers read pc+1/+2/+3):
//     MUL64 0x54, DIV64 0x55, AND64 0x56, OR64 0x57, XOR64 0x58, MOD64 0x5F
//   3-byte 2-reg (enc_alu_2reg, handlers read pc+1/+2):
//     ADD64 0x50, SUB64 0x51, MOV64 0x52, CMP64 0x5C
//   3-byte reg+imm8 (enc_shift, handler reads pc+1 reg, pc+2 imm8):
//     SHL64 0x5A, SHR64 0x5B
//   other: LOAD_IMM64 0x53 (10B), INC64 0x5D / DEC64 0x5E / NOT64 (2B via
//     enc_single_reg) — handled in their own branches.
bool is_3reg_opcode(uint8_t op) {
    switch (op) {
        case 0x54:  // MUL64
        case 0x55:  // DIV64
        case 0x56:  // AND64
        case 0x57:  // OR64
        case 0x58:  // XOR64
        case 0x5F:  // MOD64
            return true;
        default:
            return false;
    }
}

const char* register_name(uint8_t n) {
    static const char* kNames[] = {
        "RAX", "RCX", "RDX", "RBX", "RSP", "RBP", "RSI", "RDI",
        "R8", "R9", "R10", "R11", "R12", "R13", "R14", "R15",
    };
    return (n < 16) ? kNames[n] : "??";
}

// One formatted instruction at `addr` -> line + length (0 on unknown opcode).
size_t format_instruction(const std::vector<uint8_t>& program, uint32_t addr,
                          std::string& line) {
    if (addr >= program.size()) return 0;
    std::ostringstream oss;
    const uint8_t op = program[addr];
    const char* name = opcode_name(op);
    if (!name) {
        oss << "?? 0x" << std::hex << std::setw(2) << std::setfill('0')
            << static_cast<int>(op);
        line = oss.str();
        return 1;
    }
    oss << name;
    size_t len = 1;
    if (op == static_cast<uint8_t>(Opcode::LOAD_IMM64) &&
        addr + 9 < program.size()) {
        // op + reg + imm64 (10 bytes). Must be checked before the 3-reg
        // family: 0x53 sits inside the 0x50-0x5F range.
        const uint64_t imm = program[addr + 2] |
            (uint64_t(program[addr + 3]) << 8) | (uint64_t(program[addr + 4]) << 16) |
            (uint64_t(program[addr + 5]) << 24) | (uint64_t(program[addr + 6]) << 32) |
            (uint64_t(program[addr + 7]) << 40) | (uint64_t(program[addr + 8]) << 48) |
            (uint64_t(program[addr + 9]) << 56);
        oss << " " << register_name(program[addr + 1]) << ", 0x" << std::hex
            << imm;
        len = 10;
    } else if (is_3reg_opcode(op) && addr + 3 < program.size()) {
        oss << " " << register_name(program[addr + 1]) << ", "
            << register_name(program[addr + 2]) << ", "
            << register_name(program[addr + 3]);
        len = 4;
    } else if (is_2reg_opcode(op) && addr + 2 < program.size()) {
        oss << " " << register_name(program[addr + 1]) << ", "
            << register_name(program[addr + 2]);
        len = 3;
    } else if (is_jump_imm32(op) && addr + 4 < program.size()) {
        // JMP/JZ/JNZ/JG/JL/... : opcode + imm32 target. Resolve labels.
        const uint32_t target = program[addr + 1] |
                                (uint32_t(program[addr + 2]) << 8) |
                                (uint32_t(program[addr + 3]) << 16) |
                                (uint32_t(program[addr + 4]) << 24);
        oss << " 0x" << std::hex << target << std::dec;
        len = 5;
    } else if (op == static_cast<uint8_t>(Opcode::LOAD_IMM) &&
               addr + 5 < program.size()) {
        const uint32_t imm = program[addr + 2] |
                             (uint32_t(program[addr + 3]) << 8) |
                             (uint32_t(program[addr + 4]) << 16) |
                             (uint32_t(program[addr + 5]) << 24);
        oss << " " << register_name(program[addr + 1]) << ", 0x" << std::hex
            << imm;
        len = 6;
    } else if (op == static_cast<uint8_t>(Opcode::PUSH) ||
               op == static_cast<uint8_t>(Opcode::POP) ||
               op == static_cast<uint8_t>(Opcode::INC) ||
               op == static_cast<uint8_t>(Opcode::DEC) ||
               op == static_cast<uint8_t>(Opcode::NOT) ||
               op == static_cast<uint8_t>(Opcode::INC64) ||
               op == static_cast<uint8_t>(Opcode::DEC64) ||
               op == static_cast<uint8_t>(Opcode::NOT64)) {
        if (addr + 1 < program.size()) {
            oss << " " << register_name(program[addr + 1]);
            len = 2;
        }
    } else if (op == static_cast<uint8_t>(Opcode::LOADR) ||
               op == static_cast<uint8_t>(Opcode::STORER)) {
        if (addr + 2 < program.size()) {
            oss << " [" << register_name(program[addr + 1]) << "], "
                << register_name(program[addr + 2]);
            len = 3;
        }
    } else if (op == static_cast<uint8_t>(Opcode::HALT) ||
               op == static_cast<uint8_t>(Opcode::RET) ||
               op == static_cast<uint8_t>(Opcode::NOP)) {
        len = 1;
    } else {
        // Unknown operand shape: fall back to CodeGen's length table so the
        // listing stays aligned with real instruction boundaries.
        len = CodeGen::get_instruction_length(op, program.data(), addr,
                                              program.size());
    }
    line = oss.str();
    return len;
}

// ---------------------------------------------------------------------------
// Breakpoints
// ---------------------------------------------------------------------------

struct Breakpoint {
    int id;
    uint32_t address;
    bool enabled = true;
    uint64_t hit_count = 0;
    std::string condition;   // empty = unconditional; else "REG==VALUE"
    std::string label;       // original label name, if created via label
};

// Watchpoint: stop when any byte in [address, address+length) changes.
// Detected by shadow-snapshot comparison after each instruction (the VM has
// no per-byte write trap; single-byte stores bypass last_modified_addr).
struct Watchpoint {
    int id;
    uint32_t address;
    uint32_t length;
    bool enabled = true;
    uint64_t hit_count = 0;
    std::vector<uint8_t> shadow;   // last-seen bytes
};

// "RAX==5" / "R0 == 0x10" -> (register index, value); false if unparseable.
bool parse_condition(const std::string& cond, int& reg, uint64_t& value) {
    const auto eq = cond.find("==");
    if (eq == std::string::npos) return false;
    std::string reg_str = cond.substr(0, eq);
    std::string val_str = cond.substr(eq + 2);
    // trim
    const auto trim = [](std::string& s) {
        while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.erase(s.begin());
        while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.pop_back();
    };
    trim(reg_str);
    trim(val_str);
    int idx = -1;
    for (int i = 0; i < 16; ++i) {
        if (reg_str == register_name(static_cast<uint8_t>(i)) ||
            reg_str == "R" + std::to_string(i)) {
            idx = i;
            break;
        }
    }
    if (idx < 0) return false;
    try {
        value = static_cast<uint64_t>(std::stoull(val_str, nullptr, 0));
    } catch (...) {
        return false;
    }
    reg = idx;
    return true;
}

} // namespace

// ---------------------------------------------------------------------------
// Debugger session
// ---------------------------------------------------------------------------

class CliDebugger {
public:
    CliDebugger(const std::vector<uint8_t>& program,
                const DebuggerOptions& options)
        : program_(program), options_(options) {
        for (const auto& [name, addr] : options.symbols) {
            symbols_[addr] = name;
            symbol_addresses_[name] = addr;
        }
    }

    bool run();

private:
    const std::vector<uint8_t>& program_;
    DebuggerOptions options_;

    CPU cpu_;
    bool running_ = false;
    uint64_t steps_ = 0;

    std::vector<Breakpoint> breakpoints_;
    int next_breakpoint_id_ = 1;
    bool stop_requested_ = false;

    std::vector<Watchpoint> watchpoints_;
    int next_watchpoint_id_ = 1;

    std::map<uint32_t, std::string> symbols_;          // addr -> name
    std::map<std::string, uint32_t> symbol_addresses_; // name -> addr

    // Saved registers for backtrace: (return address, frame base, caller PC)
    struct StackFrame { uint32_t return_pc; uint32_t fp; uint32_t call_site; };

    // --- core stepping -----------------------------------------------------
    bool step_once();
    // Steps until a breakpoint/watchpoint, HALT, or max; returns stop reason.
    enum class StopReason { Breakpoint, Watchpoint, Halted, MaxSteps, Interrupted };
    StopReason continue_running(uint64_t max_steps);
    bool hit_breakpoint(uint32_t pc) const;
    // Refresh watchpoint shadows; returns the first id whose bytes changed.
    int watch_check();
    void watch_refresh(Watchpoint& wp);

    // --- command handlers --------------------------------------------------
    void cmd_help();
    void cmd_step(const std::string& args);
    void cmd_continue();
    void cmd_next();
    void cmd_finish();
    void cmd_until(const std::string& args);
    void cmd_break(const std::string& args);
    void cmd_delete(const std::string& args);
    void cmd_enable_disable(const std::string& args, bool enable);
    void cmd_info(const std::string& args);
    void cmd_print(const std::string& args);
    void cmd_examine(const std::string& args);
    void cmd_disassemble(const std::string& args);
    void cmd_set(const std::string& args);
    void cmd_backtrace();
    void cmd_symbols();
    void cmd_watch(const std::string& args);

    // --- helpers -----------------------------------------------------------
    void print_registers() const;
    void print_flags() const;
    void print_context() const;
    void print_breakpoint_line(const Breakpoint& bp) const;
    uint32_t resolve_address(const std::string& token, bool& ok) const;
    bool eval_register(const std::string& name, uint64_t& value) const;
    bool condition_met(const Breakpoint& bp) const;
    std::string symbol_for(uint32_t addr) const;
};

bool CliDebugger::step_once() {
    if (cpu_.get_pc() >= program_.size()) return false;
    bool running = true;
    cpu_.handle_pending_interrupts(program_, running);
    if (!running) return false;
    ++steps_;
    dispatch_opcode(cpu_, program_, running);
    return running;
}

bool CliDebugger::hit_breakpoint(uint32_t pc) const {
    for (const auto& bp : breakpoints_) {
        if (bp.enabled && bp.address == pc && condition_met(bp)) return true;
    }
    return false;
}

CliDebugger::StopReason CliDebugger::continue_running(uint64_t max_steps) {
    for (uint64_t i = 0; i < max_steps; ++i) {
        // Breakpoints fire on arrival: check the PC before executing it.
        if (hit_breakpoint(cpu_.get_pc())) {
            for (auto& bp : breakpoints_) {
                if (bp.enabled && bp.address == cpu_.get_pc()) ++bp.hit_count;
            }
            return StopReason::Breakpoint;
        }
        if (!step_once()) return StopReason::Halted;
        if (stop_requested_) return StopReason::Interrupted;
        // Watchpoints fire after the instruction that touched their bytes.
        if (!watchpoints_.empty()) {
            const int hit_id = watch_check();
            if (hit_id > 0) {
                for (auto& wp : watchpoints_) {
                    if (wp.id == hit_id) ++wp.hit_count;
                }
                return StopReason::Watchpoint;
            }
        }
    }
    return StopReason::MaxSteps;
}

// Refresh one watchpoint's shadow from live memory.
void CliDebugger::watch_refresh(Watchpoint& wp) {
    const auto& mem = cpu_.get_memory();
    wp.shadow.assign(wp.length, 0);
    for (uint32_t i = 0; i < wp.length; ++i) {
        const uint64_t a = static_cast<uint64_t>(wp.address) + i;
        wp.shadow[i] = (a < mem.size()) ? mem[a] : 0;
    }
}

// Compare live memory against each enabled watchpoint's shadow.
// Updates shadows while scanning; returns the first changed id (0 = none).
int CliDebugger::watch_check() {
    const auto& mem = cpu_.get_memory();
    for (auto& wp : watchpoints_) {
        if (!wp.enabled) continue;
        bool changed = false;
        for (uint32_t i = 0; i < wp.length; ++i) {
            const uint64_t a = static_cast<uint64_t>(wp.address) + i;
            const uint8_t live = (a < mem.size()) ? mem[a] : 0;
            if (i < wp.shadow.size() && live != wp.shadow[i]) {
                changed = true;
            }
        }
        if (changed) {
            watch_refresh(wp);
            return wp.id;
        }
        watch_refresh(wp);
    }
    return 0;
}

bool CliDebugger::condition_met(const Breakpoint& bp) const {
    if (bp.condition.empty()) return true;
    int reg = -1;
    uint64_t expected = 0;
    if (!parse_condition(bp.condition, reg, expected)) return true; // bad cond = unconditional
    return cpu_.get_register(static_cast<Register>(reg)) == expected;
}

void CliDebugger::print_registers() const {
    std::cout << "  PC=0x" << std::hex << std::setw(4) << std::setfill('0')
              << cpu_.get_pc() << std::dec;
    const auto sym = symbol_for(cpu_.get_pc());
    if (!sym.empty()) std::cout << " <" << sym << ">";
    std::cout << "  SP=0x" << std::hex << cpu_.get_sp() << std::dec << "\n";
    static const char* kNames[16] = {
        "RAX", "RCX", "RDX", "RBX", "RSP", "RBP", "RSI", "RDI",
        "R8", "R9", "R10", "R11", "R12", "R13", "R14", "R15",
    };
    for (int row = 0; row < 2; ++row) {
        std::cout << "  ";
        for (int col = 0; col < 8; ++col) {
            const int idx = row * 8 + col;
            std::cout << kNames[idx] << "=0x" << std::hex << std::setw(8)
                      << std::setfill('0')
                      << cpu_.get_register_32(static_cast<Register>(idx))
                      << std::dec << " ";
        }
        std::cout << "\n";
    }
    print_flags();
}

void CliDebugger::print_flags() const {
    const uint32_t f = cpu_.get_flags();
    std::cout << "  FLAGS="
              << (f & FLAG_ZERO ? "Z" : "-")
              << (f & FLAG_SIGN ? "S" : "-")
              << (f & FLAG_CARRY ? "C" : "-")
              << (f & FLAG_OVERFLOW ? "O" : "-")
              << (f & FLAG_DIRECTION ? "D" : "-")
              << (f & FLAG_INTERRUPT ? "I" : "-")
              << "  (raw 0x" << std::hex << f << std::dec << ")\n";
}

std::string CliDebugger::symbol_for(uint32_t addr) const {
    auto it = symbols_.find(addr);
    return it != symbols_.end() ? it->second : std::string();
}

void CliDebugger::print_context() const {
    const uint32_t pc = cpu_.get_pc();
    std::string line;
    const size_t len = format_instruction(program_, pc, line);
    std::cout << "=> " << std::hex << std::setw(4) << std::setfill('0')
              << pc << std::dec << ":  " << line;
    const auto sym = symbol_for(pc);
    if (!sym.empty()) std::cout << "   ; <" << sym << ">";
    std::cout << "\n";
    // Two instructions of look-ahead.
    uint32_t next = pc + static_cast<uint32_t>(len ? len : 1);
    for (int i = 0; i < 2 && next < program_.size(); ++i) {
        size_t l2 = format_instruction(program_, next, line);
        std::cout << "   " << std::hex << std::setw(4) << std::setfill('0')
                  << next << std::dec << ":  " << line << "\n";
        next += static_cast<uint32_t>(l2 ? l2 : 1);
    }
}

uint32_t CliDebugger::resolve_address(const std::string& token, bool& ok) const {
    ok = true;
    // Label?
    auto sym_it = symbol_addresses_.find(token);
    if (sym_it != symbol_addresses_.end()) return sym_it->second;
    try {
        return static_cast<uint32_t>(std::stoul(token, nullptr, 0));
    } catch (...) {
        ok = false;
        return 0;
    }
}

bool CliDebugger::eval_register(const std::string& name, uint64_t& value) const {
    for (int i = 0; i < 16; ++i) {
        if (name == register_name(static_cast<uint8_t>(i)) ||
            name == "R" + std::to_string(i)) {
            value = cpu_.get_register(static_cast<Register>(i));
            return true;
        }
    }
    if (name == "PC") { value = cpu_.get_pc(); return true; }
    if (name == "SP") { value = cpu_.get_sp(); return true; }
    if (name == "FLAGS") { value = cpu_.get_flags(); return true; }
    return false;
}

// --- commands ---------------------------------------------------------------

void CliDebugger::cmd_help() {
    std::cout <<
        "Execution:\n"
        "  run (r)            restart the program from the entry point\n"
        "  continue (c)       run until breakpoint/watchpoint or HALT\n"
        "  step (s) [N]       execute N instructions (default 1)\n"
        "  next (n)           step over CALL\n"
        "  finish (fin)       run until the current function returns\n"
        "  until ADDR         run until address ADDR\n"
        "Breakpoints:\n"
        "  break (b) A [if R==V]  breakpoint at address/label; optional condition\n"
        "  watch A [LEN]      stop when bytes at ADDR (default 1 byte) change\n"
        "  delete (d) ID|all  delete one or all breakpoints/watchpoints\n"
        "  enable|disable ID  toggle a breakpoint or watchpoint\n"
        "  info breakpoints|watchpoints\n"
        "Inspection:\n"
        "  info registers|flags\n"
        "  print (p) REG      read a register (RAX..R15, PC, SP, FLAGS)\n"
        "  x ADDR [N]         hex-dump N bytes of memory (default 16)\n"
        "  disassemble (dis) [ADDR [N]]  list instructions (default PC, 10)\n"
        "  backtrace (bt)     walk RBP-chained call frames\n"
        "  symbols            list known labels\n"
        "Modification:\n"
        "  set REG VALUE      write a register (VALUE: dec or 0x hex)\n"
        "  set pc ADDR        set the program counter\n"
        "Misc:\n"
        "  help (h)           this help\n"
        "  quit (q)           exit the debugger\n";
}

void CliDebugger::cmd_step(const std::string& args) {
    uint64_t n = 1;
    if (!args.empty()) {
        try { n = std::stoull(args, nullptr, 0); } catch (...) { n = 1; }
    }
    for (uint64_t i = 0; i < n; ++i) {
        if (!running_) { std::cout << "Program halted.\n"; return; }
        if (!step_once()) {
            running_ = false;
            std::cout << "Program halted after step " << steps_ << " at PC=0x"
                      << std::hex << cpu_.get_pc() << std::dec << "\n";
            print_registers();
            return;
        }
        // Per-instruction trace for multi-step so each executed instruction
        // is visible (single step prints the full context below).
        if (n > 1) {
            std::string text;
            const uint32_t pc_before = cpu_.get_pc();
            // step_once already advanced PC; re-format the *previous*
            // instruction by walking back is unreliable — instead show the
            // completed step count and current PC line.
            std::cout << "step " << (i + 1) << ": PC=0x" << std::hex
                      << cpu_.get_pc() << std::dec << "\n";
        }
    }
    print_context();
    print_registers();
}

void CliDebugger::cmd_continue() {
    if (!running_) { std::cout << "Program halted. Use 'run' to restart.\n"; return; }
    const StopReason reason = continue_running(1'000'000'000);
    switch (reason) {
        case StopReason::Breakpoint:
            std::cout << "Breakpoint hit";
            for (const auto& bp : breakpoints_) {
                if (bp.enabled && bp.address == cpu_.get_pc()) {
                    std::cout << " (id " << bp.id << ", hit " << bp.hit_count << ")";
                    break;
                }
            }
            std::cout << ":\n";
            print_context();
            print_registers();
            break;
        case StopReason::Watchpoint: {
            std::cout << "Watchpoint hit:\n";
            print_context();
            print_registers();
            // Show the new bytes at the watched range.
            const auto& mem = cpu_.get_memory();
            for (const auto& wp : watchpoints_) {
                if (wp.hit_count == 0) continue;
                std::cout << "  wp" << wp.id << " @ 0x" << std::hex << wp.address
                          << std::dec << " now:";
                for (uint32_t b = 0; b < wp.length; ++b) {
                    const uint64_t a = wp.address + b;
                    std::cout << " " << std::hex << std::setw(2)
                              << std::setfill('0')
                              << (a < mem.size() ? static_cast<int>(mem[a]) : 0);
                }
                std::cout << std::dec << "\n";
            }
            break;
        }
        case StopReason::Halted:
            running_ = false;
            std::cout << "Program halted at PC=0x" << std::hex << cpu_.get_pc()
                      << std::dec << " after " << steps_ << " steps.\n";
            print_registers();
            break;
        case StopReason::Interrupted:
            std::cout << "Interrupted.\n";
            break;
        case StopReason::MaxSteps:
            std::cout << "Step budget exhausted.\n";
            break;
    }
}

void CliDebugger::cmd_next() {
    if (!running_) { std::cout << "Program halted. Use 'run' to restart.\n"; return; }
    const uint32_t pc = cpu_.get_pc();
    std::string text;
    const size_t len = format_instruction(program_, pc, text);
    const bool is_call = pc < program_.size() &&
        program_[pc] == static_cast<uint8_t>(Opcode::CALL);
    if (!is_call) { cmd_step(""); return; }
    // Step over: run until PC passes this CALL.
    const uint32_t target = pc + static_cast<uint32_t>(len ? len : 1);
    while (running_ && cpu_.get_pc() != target) {
        if (!step_once()) { running_ = false; }
    }
    if (running_) { std::cout << "CALL stepped over:\n"; print_context(); print_registers(); }
}

void CliDebugger::cmd_finish() {
    if (!running_) { std::cout << "Program halted. Use 'run' to restart.\n"; return; }
    // Run until the RET that returns to the caller's stack level. CALL
    // pushed 8 bytes (FP + return address), so "back to the caller" means
    // SP restored to >= start_sp while executing a RET. (Strictly greater
    // never happens — RET pops exactly back to the caller's level.)
    const uint32_t start_sp = cpu_.get_sp();
    while (running_) {
        const bool at_ret = cpu_.get_pc() < program_.size() &&
            program_[cpu_.get_pc()] == static_cast<uint8_t>(Opcode::RET);
        if (at_ret && cpu_.get_sp() >= start_sp) {
            // Execute the RET itself so PC lands on the instruction after
            // the CALL (the conventional 'finish' stop point).
            step_once();
            break;
        }
        if (!step_once()) { running_ = false; }
    }
    if (running_) { std::cout << "Function returned:\n"; print_context(); print_registers(); }
    else std::cout << "Program halted before return.\n";
}

void CliDebugger::cmd_until(const std::string& args) {
    bool ok = false;
    const uint32_t target = resolve_address(args, ok);
    if (args.empty() || !ok) { std::cout << "Usage: until ADDR|LABEL\n"; return; }
    while (running_ && cpu_.get_pc() != target) {
        if (!step_once()) { running_ = false; }
    }
    if (running_) { print_context(); print_registers(); }
    else std::cout << "Program halted before reaching " << std::hex << target << std::dec << ".\n";
}

void CliDebugger::cmd_break(const std::string& args) {
    std::istringstream iss(args);
    std::string addr_token, if_token, cond_token;
    iss >> addr_token >> if_token;
    if (if_token == "if") iss >> cond_token;
    else if (!if_token.empty()) cond_token = if_token; // tolerate "b 0x10 RAX==5"

    bool ok = false;
    const uint32_t addr = resolve_address(addr_token, ok);
    if (addr_token.empty() || !ok) {
        std::cout << "Usage: break ADDR|LABEL [if REG==VALUE]\n";
        return;
    }
    Breakpoint bp;
    bp.id = next_breakpoint_id_++;
    bp.address = addr;
    bp.label = symbol_for(addr);
    bp.condition = cond_token;
    if (!bp.condition.empty()) {
        int reg; uint64_t value;
        if (!parse_condition(bp.condition, reg, value)) {
            std::cout << "Warning: condition '" << bp.condition
                      << "' unparseable; treated as unconditional\n";
        }
    }
    breakpoints_.push_back(bp);
    print_breakpoint_line(bp);
}

void CliDebugger::print_breakpoint_line(const Breakpoint& bp) const {
    std::cout << "Breakpoint " << bp.id << " at 0x" << std::hex << bp.address
              << std::dec;
    if (!bp.label.empty()) std::cout << " <" << bp.label << ">";
    if (!bp.condition.empty()) std::cout << " if " << bp.condition;
    std::cout << "\n";
}

void CliDebugger::cmd_delete(const std::string& args) {
    if (args == "all") {
        breakpoints_.clear();
        watchpoints_.clear();
        std::cout << "All breakpoints and watchpoints deleted.\n";
        return;
    }
    int id = -1;
    try { id = std::stoi(args); } catch (...) { id = -1; }
    for (auto it = breakpoints_.begin(); it != breakpoints_.end(); ++it) {
        if (it->id == id) {
            breakpoints_.erase(it);
            std::cout << "Breakpoint " << id << " deleted.\n";
            return;
        }
    }
    for (auto it = watchpoints_.begin(); it != watchpoints_.end(); ++it) {
        if (it->id == id) {
            watchpoints_.erase(it);
            std::cout << "Watchpoint " << id << " deleted.\n";
            return;
        }
    }
    std::cout << "No breakpoint or watchpoint " << args << ".\n";
}

void CliDebugger::cmd_enable_disable(const std::string& args, bool enable) {
    int id = -1;
    try { id = std::stoi(args); } catch (...) { id = -1; }
    for (auto& bp : breakpoints_) {
        if (bp.id == id) {
            bp.enabled = enable;
            std::cout << "Breakpoint " << id << (enable ? " enabled" : " disabled") << ".\n";
            return;
        }
    }
    for (auto& wp : watchpoints_) {
        if (wp.id == id) {
            wp.enabled = enable;
            if (enable) watch_refresh(wp);  // resync shadow after re-enable
            std::cout << "Watchpoint " << id << (enable ? " enabled" : " disabled") << ".\n";
            return;
        }
    }
    std::cout << "No breakpoint or watchpoint " << args << ".\n";
}

void CliDebugger::cmd_info(const std::string& args) {
    if (args == "registers" || args == "reg" || args.empty()) { print_registers(); return; }
    if (args == "flags") { print_flags(); return; }
    if (args == "breakpoints" || args == "break" || args == "b") {
        if (breakpoints_.empty()) { std::cout << "No breakpoints.\n"; return; }
        std::cout << "ID  Address  Enabled  Hits  Condition  Label\n";
        for (const auto& bp : breakpoints_) {
            std::cout << bp.id << "    0x" << std::hex << bp.address << std::dec
                      << "  " << (bp.enabled ? "yes" : "no ")
                      << "      " << bp.hit_count << "  "
                      << (bp.condition.empty() ? "-" : bp.condition) << "  "
                      << (bp.label.empty() ? "-" : bp.label) << "\n";
        }
        return;
    }
    if (args == "watchpoints" || args == "watch" || args == "w") {
        if (watchpoints_.empty()) { std::cout << "No watchpoints.\n"; return; }
        std::cout << "ID  Address   Len  Enabled  Hits\n";
        for (const auto& wp : watchpoints_) {
            std::cout << wp.id << "    0x" << std::hex << wp.address << std::dec
                      << "  " << wp.length << "    "
                      << (wp.enabled ? "yes" : "no ") << "      "
                      << wp.hit_count << "\n";
        }
        return;
    }
    std::cout << "info: registers|flags|breakpoints|watchpoints\n";
}

void CliDebugger::cmd_watch(const std::string& args) {
    std::istringstream iss(args);
    std::string addr_token;
    uint32_t length = 1;
    iss >> addr_token >> length;
    if (addr_token.empty() || length == 0) {
        std::cout << "Usage: watch ADDR|LABEL [LEN]  (default LEN=1)\n";
        return;
    }
    bool ok = false;
    const uint32_t addr = resolve_address(addr_token, ok);
    if (!ok) { std::cout << "Bad address '" << addr_token << "'\n"; return; }
    Watchpoint wp;
    wp.id = next_watchpoint_id_++;
    wp.address = addr;
    wp.length = length;
    watch_refresh(wp);
    watchpoints_.push_back(std::move(wp));
    std::cout << "Watchpoint " << (next_watchpoint_id_ - 1) << " at 0x"
              << std::hex << addr << std::dec << " len " << length << "\n";
}

void CliDebugger::cmd_print(const std::string& args) {
    uint64_t value = 0;
    if (!eval_register(args, value)) {
        std::cout << "Unknown register '" << args
                  << "' (RAX..R15, PC, SP, FLAGS)\n";
        return;
    }
    std::cout << args << " = 0x" << std::hex << value << std::dec << " ("
              << value << ")\n";
}

void CliDebugger::cmd_examine(const std::string& args) {
    std::istringstream iss(args);
    std::string addr_token;
    int count = 16;
    iss >> addr_token >> count;
    bool ok = false;
    const uint32_t addr = resolve_address(addr_token, ok);
    if (addr_token.empty() || !ok) { std::cout << "Usage: x ADDR [N]\n"; return; }
    const auto& mem = cpu_.get_memory();
    for (int row = 0; row * 8 < count; ++row) {
        std::cout << "0x" << std::hex << std::setw(4) << std::setfill('0')
                  << (addr + row * 8) << std::dec << ": ";
        for (int col = 0; col < 8; ++col) {
            const uint32_t a = addr + static_cast<uint32_t>(row * 8 + col);
            if (a < mem.size()) {
                std::cout << std::hex << std::setw(2) << std::setfill('0')
                          << static_cast<int>(mem[a]) << " ";
            }
        }
        std::cout << "\n";
    }
}

void CliDebugger::cmd_disassemble(const std::string& args) {
    std::istringstream iss(args);
    std::string addr_token;
    int count = 10;
    iss >> addr_token >> count;
    uint32_t addr = cpu_.get_pc();
    if (!addr_token.empty()) {
        bool ok = false;
        addr = resolve_address(addr_token, ok);
        if (!ok) { std::cout << "Usage: disassemble [ADDR|LABEL [N]]\n"; return; }
    }
    uint32_t cur = addr;
    for (int i = 0; i < count && cur < program_.size(); ++i) {
        std::string line;
        const size_t len = format_instruction(program_, cur, line);
        const bool at_pc = (cur == cpu_.get_pc());
        std::cout << (at_pc ? "=>" : "  ") << " " << std::hex
                  << std::setw(4) << std::setfill('0') << cur << std::dec
                  << ":  " << line;
        const auto sym = symbol_for(cur);
        if (!sym.empty()) std::cout << "   ; <" << sym << ">";
        std::cout << "\n";
        cur += static_cast<uint32_t>(len ? len : 1);
    }
}

void CliDebugger::cmd_set(const std::string& args) {
    std::istringstream iss(args);
    std::string reg_token, value_token;
    iss >> reg_token >> value_token;
    if (reg_token.empty() || value_token.empty()) {
        std::cout << "Usage: set REG VALUE | set pc ADDR\n";
        return;
    }
    uint64_t value = 0;
    try { value = std::stoull(value_token, nullptr, 0); }
    catch (...) { std::cout << "Bad value '" << value_token << "'\n"; return; }

    if (reg_token == "pc") {
        if (value < program_.size()) {
            cpu_.set_pc(static_cast<uint32_t>(value));
            std::cout << "PC = 0x" << std::hex << value << std::dec << "\n";
            print_context();
        } else {
            std::cout << "PC out of program range (0..0x" << std::hex
                      << program_.size() << std::dec << ")\n";
        }
        return;
    }
    if (reg_token == "sp") { cpu_.set_sp(value); std::cout << "SP set.\n"; return; }

    for (int i = 0; i < 16; ++i) {
        if (reg_token == register_name(static_cast<uint8_t>(i)) ||
            reg_token == "R" + std::to_string(i)) {
            cpu_.set_register(static_cast<Register>(i), value);
            std::cout << reg_token << " = 0x" << std::hex << value << std::dec << "\n";
            return;
        }
    }
    std::cout << "Unknown register '" << reg_token << "'\n";
}

void CliDebugger::cmd_backtrace() {
    // Walk RBP-chained frames: [RBP] = saved RBP, [RBP+4] = return address.
    std::cout << "#0  0x" << std::hex << cpu_.get_pc() << std::dec;
    {
        const auto sym = symbol_for(cpu_.get_pc());
        if (!sym.empty()) std::cout << " in " << sym;
    }
    std::cout << "\n";
    uint64_t fp = cpu_.get_register(static_cast<Register>(5));  // RBP
    const auto& mem = cpu_.get_memory();
    int depth = 0;
    constexpr int kMaxFrames = 64;
    while (fp != 0 && depth < kMaxFrames) {
        if (fp + 8 > mem.size()) break;
        const uint64_t saved_fp = mem[fp] |
            (uint64_t(mem[fp + 1]) << 8) | (uint64_t(mem[fp + 2]) << 16) |
            (uint64_t(mem[fp + 3]) << 24);
        const uint64_t ret = mem[fp + 4] |
            (uint64_t(mem[fp + 5]) << 8) | (uint64_t(mem[fp + 6]) << 16) |
            (uint64_t(mem[fp + 7]) << 24);
        if (ret == 0) break;
        std::cout << "#" << (depth + 1) << "  0x" << std::hex << ret << std::dec;
        const auto sym = symbol_for(static_cast<uint32_t>(ret));
        if (!sym.empty()) std::cout << " in " << sym;
        std::cout << "\n";
        if (saved_fp <= fp) break;  // chain must grow toward the stack base
        fp = saved_fp;
        ++depth;
    }
}

void CliDebugger::cmd_symbols() {
    if (symbols_.empty()) {
        std::cout << "No symbols known (assemble with labels and pass the symbol table).\n";
        return;
    }
    for (const auto& [name, addr] : symbol_addresses_) {
        std::cout << "0x" << std::hex << addr << std::dec << "  " << name << "\n";
    }
}

bool CliDebugger::run() {
    if (program_.empty()) return false;

    // Program load identical to the CLI run path.
    cpu_.reset();
    initialize_devices(&cpu_);
    auto& mem = cpu_.get_memory();
    std::copy(program_.begin(), program_.end(), mem.begin());
    cpu_.set_pc(options_.entry_address);
    cpu_.set_sp(mem.size());
    cpu_.set_fp(mem.size());
    running_ = true;

    std::cout << "\n=== Demi CLI Debugger ===\n"
              << "Program: " << program_.size() << " bytes, entry=0x" << std::hex
              << options_.entry_address << std::dec
              << ", " << symbols_.size() << " symbols\n"
              << "Type 'help' for commands.\n\n";
    print_context();

    std::string line;
    while (true) {
        std::cout << "dbg> " << std::flush;
        if (!std::getline(std::cin, line)) break;
        // trim
        while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) line.erase(line.begin());
        while (!line.empty() && (line.back() == ' ' || line.back() == '\t' || line.back() == '\r')) line.pop_back();
        if (line.empty()) { print_context(); continue; }

        std::istringstream iss(line);
        std::string cmd, args;
        iss >> cmd;
        std::getline(iss, args);
        while (!args.empty() && (args.front() == ' ' || args.front() == '\t')) args.erase(args.begin());

        if (cmd == "q" || cmd == "quit" || cmd == "exit") { std::cout << "Debugger exit.\n"; break; }
        else if (cmd == "h" || cmd == "help") cmd_help();
        else if (cmd == "r" || cmd == "run") {
            cpu_.reset();
            std::copy(program_.begin(), program_.end(), mem.begin());
            cpu_.set_pc(options_.entry_address);
            cpu_.set_sp(mem.size());
            cpu_.set_fp(mem.size());
            steps_ = 0;
            running_ = true;
            for (auto& bp : breakpoints_) bp.hit_count = 0;
            std::cout << "Program restarted.\n";
            print_context();
        }
        else if (cmd == "c" || cmd == "continue") cmd_continue();
        else if (cmd == "s" || cmd == "step" || cmd == "si") cmd_step(args);
        else if (cmd == "n" || cmd == "next") {
            if (!running_) { std::cout << "Program halted. Use 'run' to restart.\n"; continue; }
            std::string text;
            const uint32_t pc = cpu_.get_pc();
            const size_t len = format_instruction(program_, pc, text);
            const bool is_call = pc < program_.size() &&
                program_[pc] == static_cast<uint8_t>(Opcode::CALL);
            if (!is_call) { cmd_step(""); continue; }
            const uint32_t target = pc + static_cast<uint32_t>(len ? len : 1);
            while (running_ && cpu_.get_pc() != target) {
                if (!step_once()) running_ = false;
            }
            if (running_) { std::cout << "CALL stepped over:\n"; print_context(); print_registers(); }
        }
        else if (cmd == "fin" || cmd == "finish") cmd_finish();
        else if (cmd == "u" || cmd == "until") cmd_until(args);
        else if (cmd == "b" || cmd == "break") cmd_break(args);
        else if (cmd == "watch") cmd_watch(args);
        else if (cmd == "d" || cmd == "delete") cmd_delete(args);
        else if (cmd == "enable") cmd_enable_disable(args, true);
        else if (cmd == "disable") cmd_enable_disable(args, false);
        else if (cmd == "i" || cmd == "info") cmd_info(args);
        else if (cmd == "p" || cmd == "print") cmd_print(args);
        else if (cmd == "x") cmd_examine(args);
        else if (cmd == "dis" || cmd == "disassemble") cmd_disassemble(args);
        else if (cmd == "bt" || cmd == "backtrace") cmd_backtrace();
        else if (cmd == "symbols") cmd_symbols();
        else if (cmd == "set") cmd_set(args);
        else if (cmd == "regs") print_registers();
        else std::cout << "Unknown command '" << cmd << "'. 'help' lists commands.\n";
    }
    return true;
}

bool run_cli_debugger(const std::vector<uint8_t>& program,
                      const DebuggerOptions& options) {
    CliDebugger dbg(program, options);
    return dbg.run();
}

} // namespace DemiDebug
