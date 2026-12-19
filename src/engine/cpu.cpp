#ifdef _WIN32
    // mingw has no <sys/wait.h>; the SYS_WAITPID/FORK/EXECVE handlers below
    // return -ENOSYS on Windows (host process control is Linux-only).
#else
    #include <sys/wait.h>
#endif
#include <sys/stat.h>
#include <cstring>
#include <algorithm>
#include <iomanip>
#include <chrono>
#include <thread>
#include <cmath>
#include <ctime>
#include <sstream>
#include <unordered_set>
#include <fmt/core.h>
#include <unistd.h>
#include <fcntl.h>
#ifdef _WIN32
    #include <io.h>
    #include <direct.h>
    // Dummy syscall implementation for Windows compatibility
    template<typename... Args>
    inline long syscall(long number, Args... args) {
        return -1; // ENOSYS equivalent if it ever reached this directly instead of POSIX wrappers
    }
#else
    #include <sys/syscall.h>
#endif
#include <errno.h>

#include "cpu.hpp"
#include "opcodes/opcode_dispatcher_inlined.hpp"  // pins USE_THREADED_CODE before X11: Xlib.h defines __has_feature(x) 0, which would disable the computed-goto dispatcher for this TU
#include "devices/gfx_device.hpp"  // full type for the GFX syscall handlers (X11 — keep after the dispatcher include, see above)
#include "syscalls.hpp"
#include "cpu_flags.hpp"
#include "../debug/debug_handler.hpp"
#include "../debug/error_handler.hpp"
#include <iostream>
#include <iomanip>

#include "cpu_registers.hpp"
#include "../config.hpp"
#include "opcodes/opcode_dispatcher.hpp"
#include "opcodes/opcode_dispatcher_inlined.hpp"
#include "opcodes/instruction_fusion.hpp"

using namespace DemiEngine_Registers;
using namespace DemiEngine;

constexpr size_t CPU_LEGACY_REGISTER_COUNT = 8;
constexpr size_t CPU_TEST_MEMORY_SIZE = 256;
// Memory limits come from config.hpp so the whole engine agrees
constexpr size_t CPU_DEFAULT_MEMORY_SIZE = DEMI_DEFAULT_MEMORY_SIZE;
constexpr size_t CPU_MIN_MEMORY_SIZE = DEMI_MIN_MEMORY_SIZE;
constexpr size_t CPU_MAX_MEMORY_SIZE = DEMI_MAX_MEMORY_SIZE;
const uint32_t INVALID_ADDR = static_cast<uint32_t>(-1);
// R2: NOP (0x00) padding appended to the program vector copy so out-of-image
// dispatch reads and dynamic-PC landings execute harmless NOPs and fall off
// the end cleanly instead of reading past the vector.
constexpr size_t kProgramPadBytes = 16;
// Cap for grow-on-null array writes ([] then a[i]=v): prevents a runaway
// index from demanding the whole heap in one allocation.
constexpr uint32_t MAX_GROW_SIZE = 1024 * 1024;

CPU::CPU(size_t memory_size)
    : cpu_mode(CPUMode::MODE_32BIT),
      registers(TOTAL_REGISTERS, 0), legacy_registers(TOTAL_REGISTERS, 0) {

    // G2 mode selection: explicit -x86/-x64 win, then the DBC1 container's
    // mode flag, then the 64-bit default.
    if (Config::architecture == Architecture::X86) {
        cpu_mode = CPUMode::MODE_32BIT;
    } else if (Config::architecture == Architecture::X64) {
        cpu_mode = CPUMode::MODE_64BIT;
    } else if (Config::dbc1_mode == 0) {
        cpu_mode = CPUMode::MODE_32BIT;  // container says 32-bit payload
    } else {
        cpu_mode = CPUMode::MODE_64BIT;  // VM default (also dbc1_mode == 1)
    }

    if (memory_size == 0) {
        memory_size = CPU_DEFAULT_MEMORY_SIZE;
    }

    if (memory_size < CPU_MIN_MEMORY_SIZE) {
        Logging::DebugHandler::instance().report(
            Logging::DebugCategory::MEM_ALLOCATION,
            fmt::format("Memory size {} bytes is below minimum {}, using minimum",
                memory_size, CPU_MIN_MEMORY_SIZE),
            Logging::DebugLevel::IMPORTANT);
        memory_size = CPU_MIN_MEMORY_SIZE;
    }
    if (memory_size > CPU_MAX_MEMORY_SIZE) {
        Logging::DebugHandler::instance().report(
            Logging::DebugCategory::MEM_ALLOCATION,
            fmt::format("Memory size {} bytes exceeds maximum {}, using maximum",
                memory_size, CPU_MAX_MEMORY_SIZE),
            Logging::DebugLevel::IMPORTANT);
        memory_size = CPU_MAX_MEMORY_SIZE;
    }

    memory.resize(memory_size, 0);

    registers[static_cast<size_t>(Register::RIP)] = 0;
    registers[static_cast<size_t>(Register::RSP)] = memory.size();
    registers[static_cast<size_t>(Register::RBP)] = memory.size();
    registers[static_cast<size_t>(Register::RFLAGS)] = 0;

    arg_offset = 0;
    stack_limit_ = DEFAULT_STACK_LIMIT;
    last_accessed_addr = INVALID_ADDR;
    last_modified_addr = INVALID_ADDR;

    sync_legacy_registers();

    if (!Config::test_mode) {
        Logging::DebugHandler::instance().report(
            Logging::DebugCategory::CPU_EXECUTION,
            fmt::format("Virtual CPU initialized with {} bytes ({:.1f}MB) of memory and {} total registers",
                memory.size(), memory.size() / (1024.0 * 1024.0), TOTAL_REGISTERS),
            Logging::DebugLevel::INFO);
    }
}

CPU::~CPU() = default;

uint64_t CPU::get_register(Register reg) const {
    auto index = static_cast<size_t>(reg);
    if (index < TOTAL_REGISTERS) {
        return registers[index];
    }
    return 0;
}

void CPU::set_register(Register reg, uint64_t value) {
    auto index = static_cast<size_t>(reg);
    if (index < TOTAL_REGISTERS) {
        uint64_t old_value = registers[index];
        
        registers[index] = value;
        
        // Only sync legacy registers if we're modifying a legacy register (R0-R7)
        // This prevents FPU/extended register updates from corrupting legacy registers
        if (index < CPU_LEGACY_REGISTER_COUNT) {
            sync_legacy_registers();
        }

        // Print register update if value changed
        if (old_value != value) {
            print_register_update(reg, old_value, value);
        }
    }
}

std::string CPU::get_register_name(Register reg) const {
    return RegisterNames::get_name(reg);
}

void CPU::sync_legacy_registers() {
    for (size_t i = 0; i < CPU_LEGACY_REGISTER_COUNT && i < TOTAL_REGISTERS; ++i) {
        legacy_registers[i] = static_cast<uint32_t>(registers[i]);
    }
}

void CPU::sync_from_legacy_registers() {
    for (size_t i = 0; i < CPU_LEGACY_REGISTER_COUNT && i < TOTAL_REGISTERS; ++i) {
        // Only update the lower 32 bits, preserve upper 32 bits
        registers[i] = (registers[i] & 0xFFFFFFFF00000000ULL) | legacy_registers[i];
    }
}

void CPU::prune_landing_pads(uint64_t chain_top) {
    // A pad is stale once its frame is no longer on the R5 chain rooted at
    // chain_top (the current frame pointer). Walk the chain, collect the
    // live FPs, keep only pads whose frame is present. The chain is at most
    // the call depth (bounded), and pads are few — linear scans are fine.
    if (landing_pads_.empty()) return;
    std::unordered_set<uint64_t> live_fps;
    uint64_t fp = chain_top;
    size_t guard = 0;
    // Chain links are 4-byte values: CALL's oldFP push and the prologue's
    // PUSH R5 both write mem32. Reading 64 bits mixes the link with the
    // adjacent return address.
    while (fp != 0 && guard++ < 65536) {
        live_fps.insert(fp);
        if (fp + 8 > memory.size()) break;
        // Frame layout (handle_call pushes ret then oldFP, sets R5 = the
        // ret slot; the prologue's PUSH R5 pushes that address again):
        //   [R5]   = the caller's ret-slot address (prologue's saved value)
        //   [R5+4] = the return address
        //   [R5+8] = oldFP = the caller's R5 — the chain link.
        fp = read_mem32(fp + 8);
    }
    landing_pads_.erase(
        std::remove_if(landing_pads_.begin(), landing_pads_.end(),
                       [&](const LandingPad& pad) { return !live_fps.count(pad.frame_fp); }),
        landing_pads_.end());
}

CPU CPU::create_test_cpu() {
    return CPU(CPU_TEST_MEMORY_SIZE);
}

void CPU::resize_memory(size_t new_size) {
    if (new_size < CPU_MIN_MEMORY_SIZE) {
        Logging::DebugHandler::instance().report(
            Logging::DebugCategory::MEM_ALLOCATION,
            fmt::format("Cannot resize memory to {} bytes (below minimum {})",
                new_size, CPU_MIN_MEMORY_SIZE),
            Logging::DebugLevel::IMPORTANT);
        return;
    }
    if (new_size > CPU_MAX_MEMORY_SIZE) {
        Logging::DebugHandler::instance().report(
            Logging::DebugCategory::MEM_ALLOCATION,
            fmt::format("Cannot resize memory to {} bytes (exceeds maximum {})",
                new_size, CPU_MAX_MEMORY_SIZE),
            Logging::DebugLevel::IMPORTANT);
        return;
    }

    size_t old_size = memory.size();
    memory.resize(new_size, 0); // Initialize new memory to zero

    // Adjust stack pointer if it's now out of bounds
    auto current_sp = static_cast<size_t>(registers[static_cast<size_t>(Register::RSP)]);
    if (current_sp >= new_size) {
        registers[static_cast<size_t>(Register::RSP)] = new_size - 4; // Move stack pointer to valid location
        registers[static_cast<size_t>(Register::RBP)] = registers[static_cast<size_t>(Register::RSP)]; // Reset frame pointer too
    }

    Logging::DebugHandler::instance().report(
        Logging::DebugCategory::MEM_ALLOCATION,
        fmt::format("Memory resized from {} bytes ({:.1f}MB) to {} bytes ({:.1f}MB)",
            old_size, old_size / (1024.0 * 1024.0),
            new_size, new_size / (1024.0 * 1024.0)),
        Logging::DebugLevel::INFO);
}

void CPU::reset() {
    std::fill(registers.begin(), registers.end(), 0);
    std::fill(legacy_registers.begin(), legacy_registers.end(), 0);
    std::fill(memory.begin(), memory.end(), 0); // Clear memory

    // G2 mode selection (same rules as the constructor): explicit
    // -x86/-x64 win, then the DBC1 container's mode flag, then the
    // 64-bit default.
    if (Config::architecture == Architecture::X86) {
        cpu_mode = CPUMode::MODE_32BIT;
    } else if (Config::architecture == Architecture::X64) {
        cpu_mode = CPUMode::MODE_64BIT;
    } else if (Config::dbc1_mode == 0) {
        cpu_mode = CPUMode::MODE_32BIT;  // container says 32-bit payload
    } else {
        cpu_mode = CPUMode::MODE_64BIT;  // VM default (also dbc1_mode == 1)
    }

    // Reset special registers
    registers[static_cast<size_t>(Register::RIP)] = 0;
    registers[static_cast<size_t>(Register::RSP)] = memory.size();
    registers[static_cast<size_t>(Register::RBP)] = memory.size();
    registers[static_cast<size_t>(Register::RFLAGS)] = 0;

    arg_offset = 0; // Initialize arg_offset for PUSH_ARG/POP_ARG operations
    call_depth = 0; // Reset call stack depth
    last_accessed_addr = INVALID_ADDR; // Clear highlight
    last_modified_addr = INVALID_ADDR; // Clear highlight

    // Sync legacy registers
    sync_legacy_registers();

    // Reset heap pointer
    heap_ptr_ = 0x10000;
    array_capacity_.clear();
}

void CPU::print_state(const std::string& info) const {
    // If debug is not enabled, do not print the state
    // Config::debug is a runtime toggle (--debug flag). When disabled,
    // state printing is a no-op — intentional, not dead code.
    if (!Config::debug) return;

    // Get current time
    auto now = std::chrono::system_clock::now();
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;

    std::ostringstream oss;
    std::ostringstream pc_ss;
    pc_ss << "PC=0x" << std::setw(4) << std::setfill('0') << std::hex << std::uppercase << get_pc();
    oss << "[" << pc_ss.str() << "] "<< std::string("(" + info + ")") << " ";

    // Add CPU mode indicator
    oss << "MODE=" << (is_64bit_mode() ? "x64" : "x86") << " ";

    // x86/64 register names mapping
    const char* reg_names[] = {"RAX", "RCX", "RDX", "RBX", "RSP", "RBP", "RSI", "RDI"};
    for (size_t i = 0; i < 8; ++i) {
        uint64_t val = registers[i];
        int width = is_64bit_mode() ? 16 : 8;
        if (!is_64bit_mode()) val &= 0xFFFFFFFF;
        
        oss << reg_names[i] << "=0x" << std::setw(width) << std::setfill('0') << std::hex << std::uppercase << val << " ";
    }
    oss << "FLAGS=0x" << std::setw(8) << std::setfill('0') << std::hex << std::uppercase << get_flags();

    // Use DebugHandler instead of Logger to avoid deadlock
    DEBUG_INFO(Logging::DebugCategory::CPU_REGISTERS, "{}", oss.str());
}

void CPU::print_stack_frame(const std::string& label) const {
    // If debug is not enabled, do not print the state
    // Config::debug is a runtime toggle (--debug flag). When disabled,
    // state printing is a no-op — intentional, not dead code.
    if (!Config::debug) return;

    // Use DebugHandler instead of Logger to avoid deadlock
    DEBUG_INFO(Logging::DebugCategory::CPU_STACK, "[{}] FP=0x{:X} SP=0x{:X} arg_offset={}", 
        label, get_fp(), get_sp(), arg_offset);
}

uint8_t CPU::fetch_operand() {
    DEBUG_TRACE(Logging::DebugCategory::CPU_EXECUTION, "Fetching operand at PC=0x{:04X}", get_pc());
    if (static_cast<size_t>(get_pc()) + 1 >= memory.size()) {
        DEBUG_CRITICAL(Logging::DebugCategory::MEM_BOUNDS, "Operand fetch out of bounds at PC=0x{:04X}, memory size={}", get_pc(), memory.size());
        return 0;
    }
    uint8_t operand = memory[static_cast<size_t>(get_pc()) + 1];
    DEBUG_TRACE(Logging::DebugCategory::CPU_EXECUTION, "Fetched operand=0x{:02X}, advancing PC from 0x{:04X}", operand, get_pc());
    set_pc(static_cast<uint32_t>(static_cast<size_t>(get_pc()) + 1));
    DEBUG_TRACE(Logging::DebugCategory::CPU_EXECUTION, "PC advanced to 0x{:04X}", get_pc());
    return operand;
}

uint64_t CPU::read_address_from_program(const std::vector<uint8_t>& program, uint64_t offset) const {
    if (offset >= program.size()) {
        throw CPUException("Program counter out of bounds reading address");
    }

    // Memory addresses are encoded as little-endian imm32 in every
    // instruction form the assembler emits (LOAD/STORE/SWAP/LEA, FPU
    // memory forms): the 4 GB memory ceiling is the whole address space.
    // 64-bit addressing has its own opcodes (LOADEX/STOREX, imm64). The
    // width is mode-invariant so an image decodes identically in both
    // modes (G2 mode coverage).
    constexpr size_t kAddrBytes = 4;
    if (offset + kAddrBytes > program.size()) {
        throw CPUException("Program counter out of bounds reading address bytes");
    }

    uint64_t addr = 0;
    for (size_t i = 0; i < kAddrBytes; ++i) {
        addr |= static_cast<uint64_t>(program[offset + i]) << (i * 8);
    }
    return addr;
}

// Memory access validation — always active.
// Reports errors via ErrorHandler and returns false on bounds violation.
bool CPU::validate_memory_read(uint64_t addr, size_t size) const {
    if (addr + size > memory.size()) {
        Logging::ErrorHandler::instance().report_runtime(
            Logging::ErrorCode::CPU_MEMORY_OUT_OF_BOUNDS,
            fmt::format("Memory read out of bounds at address=0x{:X}, size={}, memory size={}", addr, size, memory.size()),
            get_pc(),
            "Memory bounds violation (read)");
        return false;
    }
    return true;
}

bool CPU::validate_memory_write(uint64_t addr, size_t size) const {
    if (addr + size > memory.size()) {
        Logging::ErrorHandler::instance().report_runtime(
            Logging::ErrorCode::CPU_MEMORY_OUT_OF_BOUNDS,
            fmt::format("Memory write out of bounds at address=0x{:X}, size={}, memory size={}", addr, size, memory.size()),
            get_pc(),
            "Memory bounds violation (write)");
        return false;
    }
    return true;
}

bool CPU::validate_stack_push(size_t bytes) const {
    uint64_t sp = get_sp();
    if (sp < stack_limit_ + bytes) {
        Logging::ErrorHandler::instance().report_runtime(
            Logging::ErrorCode::CPU_STACK_OVERFLOW,
            fmt::format("Stack overflow at SP=0x{:08X}, need {} bytes, stack_limit=0x{:08X}", sp, bytes, stack_limit_),
            get_pc(),
            "Stack overflow (push)");
        return false;
    }
    return true;
}

bool CPU::validate_stack_pop(size_t bytes) const {
    uint64_t sp = get_sp();
    if (sp + bytes > memory.size()) {
        Logging::ErrorHandler::instance().report_runtime(
            Logging::ErrorCode::CPU_STACK_UNDERFLOW,
            fmt::format("Stack underflow at SP=0x{:08X}, bytes={}, memory size={}", sp, bytes, memory.size()),
            get_pc(),
            "Stack underflow (pop)");
        return false;
    }
    if (sp < stack_limit_) {
        Logging::ErrorHandler::instance().report_runtime(
            Logging::ErrorCode::CPU_STACK_UNDERFLOW,
            fmt::format("Stack pointer below stack limit at SP=0x{:08X}, stack_limit=0x{:08X}", sp, stack_limit_),
            get_pc(),
            "Stack underflow (SP below limit)");
        return false;
    }
    return true;
}

uint32_t CPU::read_mem32(uint64_t addr) const {
    if (!validate_memory_read(addr, 4)) {
        return 0;
    }
    last_accessed_addr = addr;
    return (static_cast<uint32_t>(memory[addr])      ) |
           (static_cast<uint32_t>(memory[addr + 1]) << 8 ) |
           (static_cast<uint32_t>(memory[addr + 2]) << 16) |
           (static_cast<uint32_t>(memory[addr + 3]) << 24);
}

void CPU::write_mem32(uint64_t addr, uint32_t value) {
    if (!validate_memory_write(addr, 4)) {
        return;
    }
    last_modified_addr = addr;
    memory[addr    ] = static_cast<uint8_t>(value      );
    memory[addr + 1] = static_cast<uint8_t>(value >> 8 );
    memory[addr + 2] = static_cast<uint8_t>(value >> 16);
    memory[addr + 3] = static_cast<uint8_t>(value >> 24);
}

uint64_t CPU::read_mem64(uint64_t addr) const {
    if (!validate_memory_read(addr, 8)) {
        return 0;
    }
    last_accessed_addr = addr;
    return static_cast<uint64_t>(read_mem32(addr)) |
           (static_cast<uint64_t>(read_mem32(addr + 4)) << 32);
}

void CPU::write_mem64(uint64_t addr, uint64_t value) {
    if (!validate_memory_write(addr, 8)) {
        return;
    }
    last_modified_addr = addr;
    write_mem32(addr, static_cast<uint32_t>(value));
    write_mem32(addr + 4, static_cast<uint32_t>(value >> 32));
}

void CPU::execute(const std::vector<uint8_t>& program, uint32_t entry_address, size_t max_steps) {
    // Check if program fits in memory
    if (program.size() > memory.size()) {
        throw std::runtime_error("Program size (" + std::to_string(program.size()) + 
                                " bytes) exceeds available memory (" + std::to_string(memory.size()) + " bytes)");
    }
    
    // Copy program into memory
    std::copy(program.begin(), program.end(), memory.begin());

    // R2: the dispatcher reads the program vector, which may end anywhere
    // (the last instruction can be truncated, and a dynamic PC -- RET/IRET
    // to a garbage address -- can land in the tail). Pad the vector with
    // NOPs so any out-of-image read or landing executes harmless NOPs and
    // falls off the end cleanly instead of reading past the vector. The
    // padding mirrors the image in VM memory (which is zero there), so VM
    // and native semantics agree.
    std::vector<uint8_t> padded_program(program);
    padded_program.insert(padded_program.end(), kProgramPadBytes, 0x00);
    
    // Debug: Print entry address and PC before setting
    DEBUG_CPU("Starting execution at entry address 0x{:04X}, initial PC was 0x{:04X}", entry_address, get_pc());
    // Use entry address if provided, otherwise default to 0
    set_pc(entry_address);
    DEBUG_CPU("PC set to entry address: 0x{:04X}", get_pc());
    registers[static_cast<size_t>(Register::RSP)] = memory.size(); // Stack pointer starts at the end of memory
    registers[static_cast<size_t>(Register::RBP)] = get_sp();
    bool running = true;
    size_t step_count = 0;
    executed_instructions_ = 0;

    while (get_pc() < padded_program.size() && running) {
        DEBUG_DETAIL(Logging::DebugCategory::CPU_EXECUTION, "Execution loop iteration: running={}, step_count={}", running, step_count);

        // Check step limit if provided (0 means unlimited)
        if (max_steps > 0 && step_count >= max_steps) {
            throw std::runtime_error("Test exceeded maximum execution steps (possible infinite loop)");
        }

        // Handle pending interrupts before executing next instruction
        if (handle_pending_interrupts(padded_program, running)) {
            DEBUG_INFO(Logging::DebugCategory::CPU_EXECUTION, "Interrupt handled, PC now at 0x{:04X}", get_pc());
        }
        if (!running) {
            DEBUG_INFO(Logging::DebugCategory::CPU_EXECUTION, "Execution stopped by interrupt handler{}", "");

        // Tick the timer device (fires periodic interrupts)
        if (has_timer_device()) {
            timer_device_->tick();
        }
            break;
        }

        try {
            uint32_t dispatch_pc = get_pc();
            DEBUG_INFO(Logging::DebugCategory::CPU_DISPATCHER, "[PRE-DISPATCH] PC=0x{:04X} step_count={}", dispatch_pc, step_count);
            // Try instruction fusion first for performance
            // If fusion doesn't apply, use the optimized dispatcher. The
            // computed-goto dispatcher runs many instructions per call, so
            // arm it with the remaining step budget and enforce max_steps
            // when it returns having consumed it (keeps the .maxsteps
            // watchdog, interrupt checks and timer ticks live on the fast
            // path while leaving the batched dispatch intact).
            if (!InstructionFusion::try_instruction_fusion(*this, program, running)) {
                if (max_steps > 0) {
                    clear_dispatch_budget_exhausted();
                    set_dispatch_step_budget(max_steps - step_count);
                } else {
                    set_dispatch_step_budget(0);
                }
                dispatch_opcode_inlined_optimized(*this, padded_program, running);
                if (max_steps > 0) {
                    // The dispatcher consumed budget 1:1 with dispatches;
                    // resync the outer counter so the limit holds.
                    step_count = max_steps - get_dispatch_step_budget();
                    if (dispatch_budget_exhausted()) {
                        if (step_count >= max_steps) {
                            throw std::runtime_error(
                                "Test exceeded maximum execution steps (possible infinite loop)");
                        }
                    }
                }
            }
        } catch (const std::exception& e) {
            DEBUG_CRITICAL(Logging::DebugCategory::CPU_DISPATCHER, "[DISPATCH_ERROR] PC=0x{:04X} step_count={} error={}", get_pc(), step_count, e.what());
            throw;
        }

        step_count++;
        executed_instructions_++;
    }
}

void CPU::print_registers() const {
    std::ostringstream oss;
    oss << "Registers:" << std::endl;
    // Legacy printout covers R0-R7 only: that is the range sync_legacy_registers
    // maintains; the extended slots exist so unchecked legacy-array indexing in
    // opcode handlers stays in bounds, not as a synced view.
    for (size_t i = 0; i < CPU_LEGACY_REGISTER_COUNT; ++i) {
        oss << "R" << i << "=0x" << std::setw(2) << std::setfill('0') << std::hex << std::uppercase << static_cast<int>(legacy_registers[i]) << " ";
    }
    oss << "SP=0x" << std::setw(3) << std::setfill('0') << std::hex << std::uppercase << get_sp() << " ";
    oss << "FLAGS=0x" << std::setw(8) << std::setfill('0') << std::hex << std::uppercase << get_flags();

    Logging::DebugHandler::instance().report(
        Logging::DebugCategory::CPU_REGISTERS,
        oss.str(),
        Logging::DebugLevel::INFO);
}

void CPU::print_register_update(Register reg, uint64_t old_value, uint64_t new_value) const {
    // Config::debug is a runtime toggle (set via CLI --debug). When disabled,
    // the entire function body is skipped — intentional no-op, not dead code.
    if (!Config::debug || !Config::extended_registers) return;

    std::string reg_name = get_register_name(reg);
    Logging::DebugHandler::instance().report(
        Logging::DebugCategory::CPU_REGISTERS,
        fmt::format("[REG_UPDATE] {} changed: 0x{:016X} -> 0x{:016X}",
            reg_name, old_value, new_value),
        Logging::DebugLevel::TRACE);
}

void CPU::print_extended_registers() const {
    std::ostringstream oss;
    oss << "Extended Registers:" << std::endl;

    // General purpose registers (RAX-R15) - 4 per line
    for (size_t i = 0; i < GENERAL_PURPOSE_COUNT; ++i) {
        if (i % 4 == 0) {
            if (i > 0) oss << std::endl;
            oss << "GP" << (i/4 + 1) << ": ";
        }
        Register reg = static_cast<Register>(i);
        std::string reg_name = get_register_name(reg);

        // Reset all formatting before register name
        oss << std::left << std::setw(3) << std::setfill(' ') << reg_name;

        // Format the hex value with proper settings
        oss << "=0x" << std::right << std::setw(16) << std::setfill('0')
            << std::hex << std::uppercase << get_register_64(reg) << " ";
    }
    oss << std::endl;

    // Special registers
    oss << "Special: ";
    oss << "RIP=0x" << std::setw(16) << std::setfill('0') << std::hex << std::uppercase << get_register_64(Register::RIP) << " ";
    oss << "RSP=0x" << std::setw(16) << std::setfill('0') << std::hex << std::uppercase << get_register_64(Register::RSP) << " ";
    oss << "RBP=0x" << std::setw(16) << std::setfill('0') << std::hex << std::uppercase << get_register_64(Register::RBP) << " ";
    oss << "RFLAGS=0x" << std::setw(16) << std::setfill('0') << std::hex << std::uppercase << get_register_64(Register::RFLAGS);

    Logging::DebugHandler::instance().report(
        Logging::DebugCategory::CPU_REGISTERS,
        oss.str(),
        Logging::DebugLevel::INFO);
}

void CPU::print_memory(std::size_t start, std::size_t end) const {
    std::ostringstream oss;
    oss << "Memory Dump:" << std::endl;
    
    // Align start to 16 bytes
    std::size_t aligned_start = start & ~0xF;
    
    for (std::size_t i = aligned_start; i < end && i < memory.size(); i += 16) {
        // Address
        oss << "0x" << std::setw(8) << std::setfill('0') << std::hex << std::uppercase << i << ": ";
        
        // Hex bytes
        std::string ascii_repr;
        for (std::size_t j = 0; j < 16; ++j) {
            std::size_t current_addr = i + j;
            
            if (current_addr < start) {
                oss << "   "; // Padding for alignment before start
                ascii_repr += ' ';
                continue;
            }
            
            if (current_addr < end && current_addr < memory.size()) {
                uint8_t val = memory[current_addr];
                
                // Highlight accessed/modified
                if (current_addr == last_modified_addr) {
                    oss << "\033[1;31m" << std::setw(2) << std::setfill('0') << std::hex << std::uppercase << static_cast<int>(val) << "\033[0m ";
                } else if (current_addr == last_accessed_addr) {
                    oss << "\033[1;32m" << std::setw(2) << std::setfill('0') << std::hex << std::uppercase << static_cast<int>(val) << "\033[0m ";
                } else {
                    oss << std::setw(2) << std::setfill('0') << std::hex << std::uppercase << static_cast<int>(val) << " ";
                }
                
                // Build ASCII string
                if (val >= 32 && val <= 126) {
                    ascii_repr += static_cast<char>(val);
                } else {
                    ascii_repr += '.';
                }
            } else {
                oss << "   "; // Padding for missing bytes
            }
        }
        
        // ASCII representation
        oss << " |" << ascii_repr << "|" << std::endl;
    }

    Logging::DebugHandler::instance().report(
        Logging::DebugCategory::MEM_ACCESS,
        oss.str(),
        Logging::DebugLevel::INFO);
}

void CPU::run(const std::vector<uint8_t>& program) {
    reset();
    execute(program);
}

bool CPU::step(const std::vector<uint8_t>& program) {
    // Copy program into memory if first step and memory is empty
    if (get_pc() == 0 && memory[0] == 0 && !program.empty()) {
        std::copy(program.begin(), program.end(), memory.begin());
        registers[static_cast<size_t>(Register::RSP)] = memory.size() - 4;
        registers[static_cast<size_t>(Register::RBP)] = get_sp();
    }

    // R2: same NOP-padding guard as execute() -- a single-step debugger or
    // guest can reach the tail of the image through a dynamic PC.
    static thread_local std::vector<uint8_t> padded;
    padded.assign(program.begin(), program.end());
    padded.insert(padded.end(), kProgramPadBytes, 0x00);

    if (get_pc() >= padded.size()) {
        return false; // Program ended
    }

    bool running = true;
    
    // Check for pending interrupts before executing instruction
    handle_pending_interrupts(padded, running);
    if (!running) return false;
    
    // Tick the timer device (fires periodic interrupts)
    if (has_timer_device()) {
        timer_device_->tick();
    }
    
    // Try instruction fusion first, fall back to optimized dispatch
    if (!InstructionFusion::try_instruction_fusion(*this, padded, running)) {
        dispatch_opcode_inlined_optimized(*this, padded, running);
    }

    executed_instructions_++;
    return running;
}

uint8_t CPU::readPort(uint8_t port) {
    return vhw::DeviceManager::instance().readPort(port);
}

void CPU::writePort(uint8_t port, uint8_t value) {
    vhw::DeviceManager::instance().writePort(port, value);
}

std::string CPU::readPortString(uint8_t port, uint8_t maxLength) {
    return vhw::DeviceManager::instance().readPortString(port, maxLength);
}

void CPU::writePortString(uint8_t port, const std::string& str) {
    vhw::DeviceManager::instance().writePortString(port, str);
}

void CPU::fpu_push(double value) {
    // Convert double to x87 80-bit format (simplified implementation)
    // For now, we'll store as 64-bit mantissa + 16-bit exponent/sign
    
    // Move stack top down (stack grows downward)
    fpu_stack_top = (fpu_stack_top - 1) & 0x7;
    
    // Convert double to our internal representation
    uint64_t mantissa;
    uint64_t exponent_sign;
    
    if (value == 0.0) {
        mantissa = 0;
        exponent_sign = 0;
    } else {
        // Use IEEE 754 double as mantissa for now (simplified)
        union { double d; uint64_t i; } converter;
        converter.d = value;
        mantissa = converter.i;
        exponent_sign = 0; // Simplified - normally would extract IEEE 754 parts
    }
    
    // Store in ST(0) position (current stack top)
    Register st_reg = static_cast<Register>(static_cast<size_t>(Register::ST0) + fpu_stack_top * 2);
    set_fpu_register(st_reg, mantissa, exponent_sign);
    
    // Update tag word to mark register as valid
    fpu_tag_word &= ~(0x3 << (fpu_stack_top * 2)); // Clear tag bits
    fpu_tag_word |= (0x0 << (fpu_stack_top * 2));  // Set as valid (00)
}

double CPU::fpu_pop() {
    // Get value from ST(0)
    double value = fpu_peek(0);
    
    // Mark register as empty
    fpu_tag_word |= (0x3 << (fpu_stack_top * 2)); // Set as empty (11)
    
    // Move stack top up
    fpu_stack_top = (fpu_stack_top + 1) & 0x7;
    
    return value;
}

double CPU::fpu_peek(uint8_t offset) const {
    // Calculate actual register index
    uint8_t reg_index = (fpu_stack_top + offset) & 0x7;
    Register st_reg = static_cast<Register>(static_cast<size_t>(Register::ST0) + reg_index * 2);
    
    uint64_t mantissa, exponent_sign;
    get_fpu_register(st_reg, mantissa, exponent_sign);
    
    // Convert back to double (simplified)
    if (mantissa == 0 && exponent_sign == 0) {
        return 0.0;
    }
    
    union { double d; uint64_t i; } converter;
    converter.i = mantissa;
    return converter.d;
}

void CPU::fpu_store(uint8_t offset, double value) {
    // Calculate actual register index
    uint8_t reg_index = (fpu_stack_top + offset) & 0x7;
    
    // Convert double to our internal representation
    uint64_t mantissa;
    uint64_t exponent_sign;
    
    if (value == 0.0) {
        mantissa = 0;
        exponent_sign = 0;
    } else {
        union { double d; uint64_t i; } converter;
        converter.d = value;
        mantissa = converter.i;
        exponent_sign = 0; // Simplified
    }
    
    // Store in specified ST register
    Register st_reg = static_cast<Register>(static_cast<size_t>(Register::ST0) + reg_index * 2);
    set_fpu_register(st_reg, mantissa, exponent_sign);
    
    // Update tag word to mark register as valid
    fpu_tag_word &= ~(0x3 << (reg_index * 2)); // Clear tag bits
    fpu_tag_word |= (0x0 << (reg_index * 2));  // Set as valid (00)
}

void CPU::fpu_init() {
    // Initialize FPU to default state
    fpu_stack_top = 0;
    fpu_control_word = 0x037F; // Default control word
    fpu_status_word = 0x0000;  // Clear status
    fpu_tag_word = 0xFFFF;     // All registers empty (changed from 0xFF to 0xFFFF for 16-bit)
    
    // Clear all FPU registers safely
    for (int i = 0; i < 8; i++) {
        Register st_reg = static_cast<Register>(static_cast<size_t>(Register::ST0) + i * 2);
        // Use the safer approach by setting registers directly
        set_register(st_reg, 0);  // mantissa part
        Register meta_reg = static_cast<Register>(static_cast<size_t>(st_reg) + 1);
        set_register(meta_reg, 0);  // exponent/sign part
    }
}

void CPU::trigger_interrupt(uint8_t vector) {
    interrupt_controller_.queue_interrupt(vector);
}

bool CPU::handle_pending_interrupts(const std::vector<uint8_t>& program, bool& running) {
    (void)program; // Mark as intentionally unused
    // Check if we have pending interrupts and interrupts are enabled
    if (!interrupt_controller_.has_pending_interrupts()) {
        return false;
    }
    
    // Get next interrupt vector
    uint8_t vector = interrupt_controller_.get_next_interrupt();
    if (vector == 0xFF) {
        return false; // No interrupt available
    }
    
    // Handle Linux-style syscalls (INT 0x80)
    if (vector == 0x80) {
        handle_syscall(running);
        return true;
    }

    // Handle external stdlib calls (INT 0x81)
    if (vector == 0x81) {
        handle_extcall(running);
        return true;
    }
    
    // Read handler address from IVT in memory
    // IVT base address + (vector * 4) gives us the handler address location
    uint32_t ivt_base = interrupt_controller_.get_ivt_base();
    uint32_t max_ivt_offset = static_cast<uint32_t>(vector) * 4 + 4;

    // M10: Guard against IVT base near end of memory causing wrap-around
    if (ivt_base > memory.size() || max_ivt_offset > memory.size() - ivt_base) {
        Logging::ErrorHandler::instance().report_runtime(
            Logging::ErrorCode::CPU_MEMORY_OUT_OF_BOUNDS,
            fmt::format("[CPU] IVT access out of bounds: base=0x{:08X}, vector=0x{:02X}, memory size={}",
                ivt_base, vector, memory.size()),
            get_pc(),
            "IVT out of bounds");
        running = false;
        return false;
    }

    uint32_t handler_entry_address = ivt_base + (static_cast<uint32_t>(vector) * 4);

    // Reject interrupt if nesting would exceed maximum (M2)
    if (interrupt_controller_.get_nesting_level() >= DemiEngine_Interrupts::InterruptController::MAX_NESTING_LEVEL) {
        Logging::ErrorHandler::instance().report_runtime(
            Logging::ErrorCode::CPU_GENERIC,
            fmt::format("[CPU] Interrupt nesting overflow ({} levels), rejecting vector 0x{:02X}",
                interrupt_controller_.get_nesting_level(), vector),
            get_pc(),
            "Interrupt nesting overflow - rejected");
        return false;
    }
    
    // Read 32-bit handler address from memory
    uint32_t handler_address = read_mem32(handler_entry_address);
    
    if (handler_address == 0) {
        // No handler installed for this vector
        Logging::ErrorHandler::instance().report_runtime(
            Logging::ErrorCode::CPU_GENERIC,
            fmt::format("[CPU] No handler for interrupt vector 0x{:02X} at IVT[0x{:04X}] - halting",
                vector, handler_entry_address),
            get_pc(),
            "Missing interrupt handler");
        running = false;
        return false;
    }
    
    Logging::DebugHandler::instance().report(
        Logging::DebugCategory::IO_INTERRUPT,
        fmt::format("[CPU] Handling interrupt 0x{:02X}, jumping to handler at 0x{:08X}",
            vector, handler_address),
        Logging::DebugLevel::DETAIL);
    
    // Save current CPU state to stack
    save_interrupt_state();
    
    // Enter interrupt context
    interrupt_controller_.enter_interrupt();
    
    // Jump to interrupt handler
    set_pc(handler_address);
    
    return true;
}

void CPU::save_interrupt_state() {
    // Save state in reverse order so IRET can restore correctly
    // This matches x86 interrupt stack frame:
    // 1. FLAGS
    // 2. CS (we don't have segmentation, so we'll skip this or use 0)
    // 3. EIP/RIP (program counter)
    
    uint64_t sp = get_sp();

    // Validate stack space for interrupt state save (4 bytes FLAGS + 4 CS + 4 PC + 16*8 registers)
    if (!validate_stack_push(4 + 4 + 4 + 16 * 8)) {
        Logging::ErrorHandler::instance().report_runtime(
            Logging::ErrorCode::CPU_STACK_OVERFLOW,
            fmt::format("Stack overflow during interrupt state save at SP=0x{:08X}", sp),
            get_pc(),
            "Stack overflow (interrupt save)");
        return;
    }
    
    // Push FLAGS
    set_sp(sp - 4);
    write_mem32(get_sp(), get_flags());
    
    // Push CS (code segment - we'll use 0 for now as we don't have segmentation)
    set_sp(get_sp() - 4);
    write_mem32(get_sp(), 0);
    
    // Push return address (current PC)
    set_sp(get_sp() - 4);
    write_mem32(get_sp(), get_pc());
    
    // Optionally save all general-purpose registers
    // This provides more context for the interrupt handler
    for (size_t i = 0; i < 16; i++) {  // Save first 16 registers (RAX-R15)
        Register reg = static_cast<Register>(i);
        if (is_64bit_mode()) {
            uint64_t value = get_register_64(reg);
            set_sp(get_sp() - 4);
            write_mem32(get_sp(), static_cast<uint32_t>(value >> 32));  // High 32 bits
            set_sp(get_sp() - 4);
            write_mem32(get_sp(), static_cast<uint32_t>(value & 0xFFFFFFFF));  // Low 32 bits
        } else {
            set_sp(get_sp() - 4);
            write_mem32(get_sp(), get_register_32(reg));
        }
    }
    
    Logging::DebugHandler::instance().report(
        Logging::DebugCategory::IO_INTERRUPT,
        fmt::format("[CPU] Saved interrupt state (SP: 0x{:08X} -> 0x{:08X})",
            sp, get_sp()),
        Logging::DebugLevel::DETAIL);
}

void CPU::restore_interrupt_state() {
    // FZ-003: validate the interrupt context BEFORE popping anything. IRET
    // from guest-controlled stack data previously restored all 16 registers
    // from unauthenticated stack bytes (register-control primitive) and only
    // then decremented the nesting counter. A guest can push a fake frame
    // and execute IRET without a matching interrupt entry; the check must
    // gate the pops, not follow them.
    if (!interrupt_controller_.in_interrupt_context()) {
        Logging::ErrorHandler::instance().report_runtime(
            Logging::ErrorCode::CPU_INVALID_OPCODE,
            fmt::format("IRET without matching interrupt entry at PC=0x{:08X} — registers not restored", get_pc()),
            get_pc(),
            "IRET outside interrupt context");
        throw CPUException("IRET without matching interrupt entry");
    }

    uint64_t sp = get_sp();

    // Validate stack before restoring interrupt state
    if (!validate_stack_pop(4 + 4 + 4 + 16 * 8)) {
        Logging::ErrorHandler::instance().report_runtime(
            Logging::ErrorCode::CPU_STACK_UNDERFLOW,
            fmt::format("Stack underflow during interrupt state restore at SP=0x{:08X}", sp),
            get_pc(),
            "Stack underflow (interrupt restore)");
        return;
    }

    // Restore general-purpose registers (in reverse order)
    for (int i = 15; i >= 0; i--) {
        Register reg = static_cast<Register>(i);
        if (is_64bit_mode()) {
            uint32_t low = read_mem32(get_sp());
            set_sp(get_sp() + 4);
            uint32_t high = read_mem32(get_sp());
            set_sp(get_sp() + 4);
            uint64_t value = (static_cast<uint64_t>(high) << 32) | low;
            set_register_64(reg, value);
        } else {
            set_register_32(reg, read_mem32(get_sp()));
            set_sp(get_sp() + 4);
        }
    }
    
    // Pop return address
    uint32_t return_address = read_mem32(get_sp());
    set_sp(get_sp() + 4);
    
    // Pop CS (discard)
    set_sp(get_sp() + 4);
    
    // Pop FLAGS
    set_flags(read_mem32(get_sp()));
    set_sp(get_sp() + 4);
    
    // Exit interrupt context
    interrupt_controller_.exit_interrupt();
    
    // Return to interrupted code
    set_pc(return_address);
    
    Logging::DebugHandler::instance().report(
        Logging::DebugCategory::IO_INTERRUPT,
        fmt::format("[CPU] Restored interrupt state, returning to 0x{:08X} (SP: 0x{:08X} -> 0x{:08X})",
            return_address, sp, get_sp()),
        Logging::DebugLevel::DETAIL);
}

// Invoke a stdlib function with the stdlib native ABI:
//   rdi/rsi/rdx/rcx = args, r14 = ABI block, r15 = VM memory base, rax = ret
// The register-asm locals pin r14/r15 to those exact registers; GCC must not
// also allocate the free "r" constraint on fn to either of them, so [fn] is
// loaded immediately before the asm and the asm vars are true hard-register
// bindings (a register-asm variable used as an operand reserves its register
// from general allocation in the same statement).
// The four argument registers are declared in+out, not plain inputs: under
// MS x64 (Windows hosts) rdi/rsi are callee-saved, and the SysV callee is
// free to trash them — GCC must assume they are modified or it may re-read
// the stale input values afterwards. Under SysV they are caller-saved, so
// the same declaration changes nothing.
static uint64_t call_extern_shim(void* fn, void* abi_block, void* mem_base,
                                 uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3) {
    uint64_t ret;
    register void* r14_in __asm__("r14") = abi_block;
    register void* r15_in __asm__("r15") = mem_base;
    __asm__ volatile(
        "call *%[fn]"
        : "=a"(ret), "+D"(a0), "+S"(a1), "+d"(a2), "+c"(a3)
        : [fn] "r"(fn), "r"(r14_in), "r"(r15_in)
        : "r8", "r9", "r10", "r11", "memory");
    return ret;
}

void CPU::handle_extcall(bool& running) {
    // R6 (RSI) = extern function id; args in R0-R3.
    uint64_t id = get_register_64(Register::RSI);
    if (id >= extern_symbols_.size() || !extern_symbols_[id]) {
        Logging::ErrorHandler::instance().report_runtime(
            Logging::ErrorCode::CPU_GENERIC,
            fmt::format("[EXTCALL] Unresolved extern function id {} ({} registered)",
                id, extern_symbols_.size()),
            get_pc(),
            id >= extern_symbols_.size() ? "extern id out of range" : "extern symbol is null");
        running = false;
        set_register_64(Register::RAX, 0);
        return;
    }
    void* fn = extern_symbols_[id];
    uint64_t a0 = get_register_64(Register::RAX);
    uint64_t a1 = get_register_64(Register::RCX);
    uint64_t a2 = get_register_64(Register::RDX);
    uint64_t a3 = get_register_64(Register::RBX);
    uint64_t result = call_extern_shim(fn, abi_block_, memory.data(), a0, a1, a2, a3);
    set_register_64(Register::RAX, result);
}

static inline void dword_write_helper(uint8_t* mem, uint64_t addr, uint32_t val) {
    mem[addr]     = static_cast<uint8_t>(val);
    mem[addr + 1] = static_cast<uint8_t>(val >> 8);
    mem[addr + 2] = static_cast<uint8_t>(val >> 16);
    mem[addr + 3] = static_cast<uint8_t>(val >> 24);
}

void CPU::handle_syscall(bool& running) {
    // Linux syscall conventions (INT 0x80):
    // EAX (RAX/R0) = syscall number
    // EBX (RBX/R3) = arg1
    // ECX (RCX/R1) = arg2
    // EDX (RDX/R2) = arg3
    // ESI (RSI/R6) = arg4
    // EDI (RDI/R7) = arg5
    // Return value in EAX (RAX/R0)
    
    // Syscall args are read mode-aware: full 64-bit registers in 64-bit
    // mode (addresses are 64-bit; see CPU addressing model in cpu.hpp),
    // lower 32 bits in 32-bit mode.
    uint32_t syscall_num = static_cast<uint32_t>(get_register_mode_aware(Register::RAX));
    uint64_t arg1 = get_register_mode_aware(Register::RBX);
    uint64_t arg2 = get_register_mode_aware(Register::RCX);
    uint64_t arg3 = get_register_mode_aware(Register::RDX);
    uint64_t arg4 = get_register_mode_aware(Register::RSI);  // arg4
    uint64_t arg5 = get_register_mode_aware(Register::RDI);  // arg5
    
    Syscall sc = to_syscall(syscall_num);
    const char* sc_name = syscall_name(sc);

    if (syscall_hook_) {
        int32_t hook_result = 0;
        if (syscall_hook_(syscall_num, arg1, arg2, arg3, arg4, arg5, hook_result)) {
            set_register_32(Register::RAX, static_cast<uint32_t>(hook_result));
            return;
        }
    }

    auto sandbox_check = demi::sandbox::SyscallResult::ALLOWED;
    if (sandbox_dispatcher_) {
        sandbox_check = sandbox_dispatcher_->validate_syscall(syscall_num);
        if (sandbox_check == demi::sandbox::SyscallResult::DENIED) {
            Logging::ErrorHandler::instance().report_runtime(
                Logging::ErrorCode::IO_GENERIC, // Using a generic IO error mapping
                fmt::format("[SECURITY FAULT] Denied syscall: {}({})", sc_name, syscall_num),
                get_pc(),
                "Sandbox security bounds exceeded");
            set_register_32(Register::RAX, static_cast<uint32_t>(-EACCES));
            has_security_fault_ = true;
            running = false;
            return;
        }
    }
    
    Logging::DebugHandler::instance().report(
        Logging::DebugCategory::CPU_EXECUTION,
        fmt::format("[SYSCALL] INT 0x80: {}({}), args=({}, {}, {}, {}, {})",
            sc_name, syscall_num, arg1, arg2, arg3, arg4, arg5),
        Logging::DebugLevel::INFO);

    // R1: host process control (fork/execve/waitpid) is gated in ALL
    // modes (SC-005 pattern) -- a guest may not fork or replace the
    // process image unless the embedder/operator explicitly allowed it.
    if (!allow_exec_ &&
        (sc == Syscall::SYS_FORK || sc == Syscall::SYS_EXECVE ||
         sc == Syscall::SYS_WAITPID)) {
        Logging::ErrorHandler::instance().report_runtime(
            Logging::ErrorCode::CPU_GENERIC,
            fmt::format("[SECURITY FAULT] Denied syscall: {} -- requires allow-exec", sc_name),
            get_pc(),
            "Process-control syscall refused (all-modes exec gate)");
        set_register_32(Register::RAX, static_cast<uint32_t>(-EPERM));
        has_security_fault_ = true;
        running = false;
        return;
    }

    long result = -ENOSYS;
    
    // Dispatch to appropriate handler
    switch (sc) {
        case Syscall::SYS_EXIT:
            Logging::DebugHandler::instance().report(
                Logging::DebugCategory::CPU_EXECUTION,
                fmt::format("[SYSCALL] {}({}) - stopping VM", sc_name, arg1),
                Logging::DebugLevel::INFO);
            running = false;
            set_register_32(Register::RAX, 0);
            return;
            
        case Syscall::SYS_READ:
            if (validate_buffer(arg2, arg3, memory.size())) {
                if (stdin_hook_ && arg1 == 0) {
                    std::vector<uint8_t> data;
                    stdin_hook_(arg3, data);
                    size_t count = std::min(static_cast<size_t>(arg3), data.size());
                    if (count > 0) {
                        std::copy(data.begin(), data.begin() + count, memory.begin() + arg2);
                    }
                    result = count;
                } else if (is_virtual_fd(arg1)) {
                    auto* vd = io_vfs_->get_virtual_disk();
                    int handle = virtual_fds_[arg1];
                    result = vd->read(handle, &memory[arg2], static_cast<int>(arg3));
                } else if (guest_fd_operation_allowed(classify_guest_fd(arg1), arg1, /*write=*/false)) {
                    // Line-buffered read: read byte by byte until newline or limit reached
                    // This makes sys_read work correctly with piped input
                    result = 0;
                    for (uint64_t i = 0; i < arg3; i++) {
                        char ch;
                        // Safe: reading exactly 1 byte into a single char; no buffer risk
                        // Bounds: arg2 + i is validated against memory.size before loop
#ifdef _WIN32
                        ssize_t bytes = ::_read(arg1, &ch, 1);
#else
                        ssize_t bytes = ::read(arg1, &ch, 1);
#endif
                        if (bytes <= 0) {
                            break;  // EOF or error
                        }
                        memory[arg2 + i] = static_cast<uint8_t>(ch);
                        result++;
                        if (ch == '\n') {
                            break;  // Stop at newline (line-buffered behavior)
                        }
                    }
                } else {
                    // G5: engine-owned or unknown descriptor -- refused.
                    // Matches SYS_CLOSE's SC-003 policy: a guest reading the
                    // bytecode-file fd, the log fd, or a device fd would
                    // read the engine's own state. There is no kernel
                    // passthrough for descriptors the guest did not open.
                    Logging::DebugHandler::instance().report(
                        Logging::DebugCategory::CPU_EXECUTION,
                        fmt::format("[SYSCALL] {}(fd={}) refused: engine-owned or unknown fd", sc_name, arg1),
                        Logging::DebugLevel::INFO);
                    result = -EBADF;
                }
                Logging::DebugHandler::instance().report(
                    Logging::DebugCategory::CPU_EXECUTION,
                    fmt::format("[SYSCALL] {}(fd={}, buf=0x{:08X}, count={}) = {} (line-buffered)",
                        sc_name, arg1, arg2, arg3, result),
                    Logging::DebugLevel::INFO);

            } else {
                Logging::ErrorHandler::instance().report_runtime(
                    Logging::ErrorCode::IO_GENERIC,
                    fmt::format("[SYSCALL] {}: buffer out of bounds (addr=0x{:08X}, count={}, mem_size={})",
                        sc_name, arg2, arg3, memory.size()),
                    get_pc(),
                    "Syscall buffer overflow");
                result = -EFAULT;
            }
            break;
            
        case Syscall::SYS_WRITE:
            if (validate_buffer(arg2, arg3, memory.size())) {
                if (stdout_hook_ && (arg1 == 1 || arg1 == 2)) {
                    std::vector<uint8_t> data(&memory[arg2], &memory[static_cast<size_t>(arg2) + static_cast<size_t>(arg3)]);
                    stdout_hook_(arg1, data);
                    result = arg3;
                } else if (is_virtual_fd(arg1)) {
                    auto* vd = io_vfs_->get_virtual_disk();
                    int handle = virtual_fds_[arg1];
                    result = vd->write(handle, &memory[arg2], static_cast<int>(arg3));
                } else if (guest_fd_operation_allowed(classify_guest_fd(arg1), arg1, /*write=*/true)) {
#ifdef _WIN32
                    result = ::_write(arg1, &memory[arg2], arg3);
                    if (result == -1) result = -errno;
#else
                    result = ::write(arg1, &memory[arg2], arg3);
                    if (result == -1) result = -errno;
#endif
                } else {
                    // G5: engine-owned or unknown descriptor -- refused
                    // (same policy as SYS_READ / SYS_CLOSE above). Writing
                    // to an fd the guest did not open could corrupt the
                    // engine's own files or devices.
                    Logging::DebugHandler::instance().report(
                        Logging::DebugCategory::CPU_EXECUTION,
                        fmt::format("[SYSCALL] {}(fd={}) refused: engine-owned or unknown fd", sc_name, arg1),
                        Logging::DebugLevel::INFO);
                    result = -EBADF;
                }
                Logging::DebugHandler::instance().report(
                    Logging::DebugCategory::CPU_EXECUTION,
                    fmt::format("[SYSCALL] {}(fd={}, buf=0x{:08X}, count={}) = {}",
                        sc_name, arg1, arg2, arg3, result),
                    Logging::DebugLevel::INFO);
            } else {
                Logging::ErrorHandler::instance().report_runtime(
                    Logging::ErrorCode::IO_GENERIC,
                    fmt::format("[SYSCALL] {}: buffer out of bounds (addr=0x{:08X}, count={}, mem_size={})",
                        sc_name, arg2, arg3, memory.size()),
                    get_pc(),
                    "Syscall buffer overflow");
                result = -EFAULT;
            }
            break;
            
        case Syscall::SYS_OPEN:
            if (arg1 < memory.size()) {
                // Need to verify null-terminated string is within bounds
                size_t max_len = memory.size() - arg1;
                const char* pathname = reinterpret_cast<const char*>(&memory[arg1]);
                size_t path_len = strnlen(pathname, max_len);
                
                if (path_len < max_len) {
                    std::string final_path = pathname;

                    // VirtualDisk-backed sandbox I/O: when a container is
                    // attached it is the jail — all opens go through it
                    // regardless of --allow-read/--allow-write (those flags
                    // govern the *host* filesystem path below). Synthetic
                    // fds (1000+) mark vdisk files for the is_virtual_fd()
                    // dispatch in SYS_READ/WRITE/LSEEK/CLOSE.
                    if (io_vfs_ && io_vfs_->has_virtual_disk()) {
                        auto* vd = io_vfs_->get_virtual_disk();
                        int handle = vd->open(std::string(pathname), static_cast<int>(arg2));
                        if (handle >= 0) {
                            int synth_fd = allocate_virtual_fd(handle);
                            result = synth_fd;
                        } else {
                            // VirtualDisk open failed: POSIX reports ENOENT for
                            // O_RDONLY on a missing file (EACCES is for real
                            // permission denials, which the policy layer
                            // already handles).
                            result = -ENOENT;
                        }
                        set_register_32(Register::RAX, static_cast<uint32_t>(result));
                        return;
                    }

                    if (io_vfs_ && sandbox_check == demi::sandbox::SyscallResult::HANDLED_INTERNALLY) {
                        auto safe_path = io_vfs_->resolve_safe_path(pathname);
                        if (!safe_path) {
                            Logging::ErrorHandler::instance().report_runtime(
                                Logging::ErrorCode::IO_GENERIC,
                                fmt::format("[SECURITY FAULT] Path traversal denied: '{}'", pathname),
                                get_pc(),
                                "Sandbox VFS bounds exceeded");
                            result = -EACCES;
                            set_register_32(Register::RAX, static_cast<uint32_t>(result));
                            return;
                        }
                        final_path = safe_path->string();
                    }

#ifdef _WIN32
                    // Windows has no /dev device directory: map the POSIX
                    // device path guests rely on to its Win32 equivalent.
                    if (final_path == "/dev/null") final_path = "NUL";
                    result = ::_open(final_path.c_str(), arg2, arg3);
#else
                    // SC-004: silent masking is the worst policy — guests pass
                    // O_CREAT/O_TRUNC/O_APPEND expecting creation/truncation
                    // and silently get read-only semantics on missing files.
                    // Real-host opens reject anything beyond the access-mode
                    // bits with -EINVAL so the discrepancy is visible. (The
                    // sandboxed VirtualDisk path supports the full flag set —
                    // see VirtualDisk::open.)
                    constexpr int KNOWN_ACCESS_FLAGS = O_RDONLY | O_WRONLY | O_RDWR;
                    if ((arg2 & ~KNOWN_ACCESS_FLAGS) != 0) {
                        Logging::ErrorHandler::instance().report_runtime(
                            Logging::ErrorCode::IO_GENERIC,
                            fmt::format("[SC-004] sys_open flags 0x{:X} contain unsupported bits "
                                        "(only O_RDONLY/O_WRONLY/O_RDWR supported) — use -EINVAL policy",
                                        arg2),
                            get_pc(),
                            "Unsupported open flags rejected instead of silently masked");
                        result = -EINVAL;
                        set_register_32(Register::RAX, static_cast<uint32_t>(result));
                        return;
                    }
                    result = ::open(final_path.c_str(), static_cast<int>(arg2), arg3);
                    if (result == -1) result = -errno;
#endif
                    if (result >= 0) {
                        register_vm_fd(result);
                    }
                    Logging::DebugHandler::instance().report(
                        Logging::DebugCategory::CPU_EXECUTION,
                        fmt::format("[SYSCALL] {}('{}' -> '{}', flags=0x{:X}, mode=0{:o}) = {}",
                            sc_name, pathname, final_path, arg2, arg3, result),
                        Logging::DebugLevel::INFO);
                } else {
                    Logging::ErrorHandler::instance().report_runtime(
                        Logging::ErrorCode::IO_GENERIC,
                        fmt::format("[SYSCALL] {}: pathname not null-terminated", sc_name),
                        get_pc(),
                        "Invalid syscall pathname");
                    result = -EFAULT;
                }
            } else {
                Logging::ErrorHandler::instance().report_runtime(
                    Logging::ErrorCode::IO_GENERIC,
                    fmt::format("[SYSCALL] {}: pathname address out of bounds (0x{:08X} >= {})",
                        sc_name, arg1, memory.size()),
                    get_pc(),
                    "Syscall path out of bounds");
                result = -EFAULT;
            }
            break;

        case Syscall::SYS_CREAT: {
            // POSIX creat(path, mode): open(path, O_CREAT|O_WRONLY|O_TRUNC,
            // mode), returning an fd. arg1 = path, arg2 = permission mode.
            // Same posture as the other mutation syscalls: the vdisk
            // container is the jail; without one, the host path mirrors
            // MKDIR/UNLINK and the fd is registered so SC-003 lets the
            // guest close only what it opened.
            if (arg1 >= memory.size()) {
                set_register_32(Register::RAX, static_cast<uint32_t>(-EFAULT));
                return;
            }
            const char* path = reinterpret_cast<const char*>(&memory[arg1]);
            if (strnlen(path, memory.size() - arg1) == memory.size() - arg1) {
                // Unterminated path string — refuse rather than scan past memory
                set_register_32(Register::RAX, static_cast<uint32_t>(-EFAULT));
                return;
            }
            if (io_vfs_ && io_vfs_->has_virtual_disk()) {
                // Guest ABI carries Linux flag values (x86: O_CREAT=0100,
                // O_TRUNC=01000); VirtualDisk::open applies the access mask
                // and O_TRUNC from the same raw bits.
                constexpr int kGuestO_WRONLY = 0x1;
                constexpr int kGuestO_CREAT = 0x40;
                constexpr int kGuestO_TRUNC = 0x200;
                auto* vd = io_vfs_->get_virtual_disk();
                int handle = vd->open(std::string(path),
                                      kGuestO_CREAT | kGuestO_WRONLY | kGuestO_TRUNC);
                if (handle >= 0) {
                    result = allocate_virtual_fd(handle);
                } else {
                    // Mirrors SYS_OPEN's vdisk-failure mapping (ENOENT for
                    // unresolvable paths; the container itself is the jail).
                    result = -ENOENT;
                }
            } else {
#ifdef _WIN32
                // UCRT _creat validates pmode and returns EINVAL for the
                // POSIX octal the guest ABI uses (0644 -> EINVAL). It only
                // understands _S_IREAD/_S_IWRITE: translate the POSIX
                // owner-write bit (0200) -- anything else creates read-only.
                constexpr int kPosixOwnerWrite = 0200; // S_IWUSR
                int crt_mode = (arg2 & kPosixOwnerWrite) ? _S_IWRITE : _S_IREAD;
                result = ::_creat(path, crt_mode);
#else
                result = ::creat(path, static_cast<mode_t>(arg2));
#endif
                if (result == -1) result = -errno;
                if (result >= 0) {
                    register_vm_fd(result);
                }
            }
            Logging::DebugHandler::instance().report(
                Logging::DebugCategory::CPU_EXECUTION,
                fmt::format("[SYSCALL] {}('{}') = {}", sc_name, path, result),
                Logging::DebugLevel::INFO);
            break;
        }

        case Syscall::SYS_CLOSE:
            if (is_virtual_fd(arg1)) {
                    auto* vd = io_vfs_->get_virtual_disk();
                    int handle = virtual_fds_[arg1];
                    result = vd->close(handle);
                    virtual_fds_.erase(arg1);
            } else if (is_vm_fd(arg1)) {
                // Guest-opened fd (via sys_open) — tracked in vm_opened_fds_,
                // safe to close and untrack.
#ifdef _WIN32
                result = ::_close(arg1);
#else
                result = ::close(arg1);
#endif
                if (result == 0) {
                    vm_opened_fds_.erase(arg1);
                }
            } else {
                // SC-003: reserved fds (0/1/2 = std streams, plus any fd the
                // engine owns — bytecode file, log file, device fds) and
                // unknown numbers are engine-owned. The guest may only close
                // fds it opened itself. A guest closing stdout used to kill
                // the host's output; a guest closing the bytecode-file fd
                // could corrupt the engine's own reads.
                Logging::DebugHandler::instance().report(
                    Logging::DebugCategory::CPU_EXECUTION,
                    fmt::format("[SYSCALL] close(fd={}) refused: reserved or unknown fd", arg1),
                    Logging::DebugLevel::INFO);
                result = -EBADF;
            }
            Logging::DebugHandler::instance().report(
                Logging::DebugCategory::CPU_EXECUTION,
                fmt::format("[SYSCALL] {}(fd={}) = {}", sc_name, arg1, result),
                Logging::DebugLevel::INFO);
            break;
            
        case Syscall::SYS_BRK:
            // Memory management - simulated
            Logging::DebugHandler::instance().report(
                Logging::DebugCategory::CPU_EXECUTION,
                fmt::format("[SYSCALL] {}(0x{:08X}) - simulated, returning current break",
                    sc_name, arg1),
                Logging::DebugLevel::INFO);
            result = memory.size();
            break;
            
        case Syscall::SYS_ACCESS: {
            if (arg1 >= memory.size()) { set_register_32(Register::RAX, static_cast<uint32_t>(-EFAULT)); return; }
            long result_ac = access(reinterpret_cast<const char*>(&memory[arg1]), static_cast<int>(arg2));
            if (result_ac == -1) result_ac = -errno;
            set_register_32(Register::RAX, static_cast<uint32_t>(result_ac));
            return;
        }
        case Syscall::SYS_GETDENTS: {
            if (arg3 == 0 || !validate_buffer(arg2, arg3, memory.size())) {
                set_register_32(Register::RAX, static_cast<uint32_t>(-EFAULT));
                return;
            }
            // G5 fd policy: directory reads only on std streams and
            // guest-opened fds; engine-owned/unknown descriptors refused.
            const auto gd_cls = classify_guest_fd(arg1);
            if (gd_cls != GuestFdClass::GUEST_OPENED && gd_cls != GuestFdClass::STD_STREAM) {
                Logging::DebugHandler::instance().report(
                    Logging::DebugCategory::CPU_EXECUTION,
                    fmt::format("[SYSCALL] {}(fd={}) refused: engine-owned, virtual, or unknown fd", sc_name, arg1),
                    Logging::DebugLevel::INFO);
                set_register_32(Register::RAX, static_cast<uint32_t>(-EBADF));
                return;
            }
#ifdef _WIN32
            long result_gd = -ENOSYS;
#else
            long result_gd = syscall(SYS_getdents, static_cast<unsigned int>(arg1), &memory[arg2], static_cast<unsigned int>(arg3));
            // Standard syscall error check: -1 means error, any other value is
            // a valid byte count. cppcheck cannot determine the return value
            // statically — this check is intentional, not always-true dead code.
            if (result_gd == -1) result_gd = -errno;
#endif
            set_register_32(Register::RAX, static_cast<uint32_t>(result_gd));
            return;
        }
        case Syscall::SYS_GETCWD: {
            if (arg1 >= memory.size() || arg2 == 0) { set_register_32(Register::RAX, static_cast<uint32_t>(-EFAULT)); return; }
            char* result_gc = getcwd(reinterpret_cast<char*>(&memory[arg1]), arg2);
            if (!result_gc) { set_register_32(Register::RAX, static_cast<uint32_t>(-errno)); }
            else { set_register_32(Register::RAX, 0); }
            return;
        }
        case Syscall::SYS_WAITPID: {
#ifdef _WIN32
            set_register_32(Register::RAX, static_cast<uint32_t>(-ENOSYS));
#else
            int status = 0;
            long result_wp = waitpid(static_cast<pid_t>(arg1), &status, static_cast<int>(arg3));
            if (result_wp == -1) result_wp = -errno;
            set_register_32(Register::RAX, static_cast<uint32_t>(result_wp));
#endif
            return;
        }
        case Syscall::SYS_STAT: {
            long result_stat = ::stat(reinterpret_cast<const char*>(&memory[arg1]), reinterpret_cast<struct stat*>(&memory[arg2]));
            if (result_stat == -1) result_stat = -errno;
            set_register_32(Register::RAX, static_cast<uint32_t>(result_stat));
            return;
        }
        case Syscall::SYS_FSTAT: {
            // G5 fd policy: stat only std streams and guest-opened fds.
            // Metadata of engine-owned fds (bytecode file, log) is the
            // engine's state; virtual-disk handles are not host descriptors.
            const auto fstat_cls = classify_guest_fd(arg1);
            if (fstat_cls == GuestFdClass::GUEST_OPENED ||
                fstat_cls == GuestFdClass::STD_STREAM) {
                long result_fstat = ::fstat(static_cast<int>(arg1), reinterpret_cast<struct stat*>(&memory[arg2]));
                if (result_fstat == -1) result_fstat = -errno;
                set_register_32(Register::RAX, static_cast<uint32_t>(result_fstat));
            } else {
                Logging::DebugHandler::instance().report(
                    Logging::DebugCategory::CPU_EXECUTION,
                    fmt::format("[SYSCALL] {}(fd={}) refused: engine-owned, virtual, or unknown fd", sc_name, arg1),
                    Logging::DebugLevel::INFO);
                set_register_32(Register::RAX, static_cast<uint32_t>(-EBADF));
            }
            return;
        }
        case Syscall::SYS_UNLINK: {
            // Vdisk attached: route through the container (it is the jail —
            // mutating it never touches the host FS). Host path otherwise.
            if (io_vfs_ && io_vfs_->has_virtual_disk()) {
                auto* vd = io_vfs_->get_virtual_disk();
                if (arg1 >= memory.size()) {
                    set_register_32(Register::RAX, static_cast<uint32_t>(-EFAULT));
                    return;
                }
                const char* path = reinterpret_cast<const char*>(&memory[arg1]);
                if (strnlen(path, memory.size() - arg1) == memory.size() - arg1) {
                    set_register_32(Register::RAX, static_cast<uint32_t>(-EFAULT));
                    return;
                }
                const int rc = vd->remove(std::string(path));
                result = (rc == 0) ? 0 : -ENOENT;
            } else {
                long result_ul = unlink(reinterpret_cast<const char*>(&memory[arg1]));
                if (result_ul == -1) result_ul = -errno;
                result = result_ul;
            }
            set_register_32(Register::RAX, static_cast<uint32_t>(result));
            return;
        }
        case Syscall::SYS_MKDIR:
        case Syscall::SYS_RMDIR: {
            if (arg1 >= memory.size()) {
                set_register_32(Register::RAX, static_cast<uint32_t>(-EFAULT));
                return;
            }
            const char* path = reinterpret_cast<const char*>(&memory[arg1]);
            if (strnlen(path, memory.size() - arg1) == memory.size() - arg1) {
                // Unterminated path string — refuse rather than scan past memory
                set_register_32(Register::RAX, static_cast<uint32_t>(-EFAULT));
                return;
            }
            if (io_vfs_ && io_vfs_->has_virtual_disk()) {
                // Vdisk present: directory ops always target the container.
                // (Policy gates reach here in two states: HANDLED_INTERNALLY
                // when write access is jailed, ALLOWED when --allow-write is
                // set — either way the guest must not touch the host FS.)
                auto* vd = io_vfs_->get_virtual_disk();
                const bool ok = (syscall_num == static_cast<uint32_t>(Syscall::SYS_MKDIR))
                    ? vd->mkdir(std::string(path))
                    : vd->rmdir(std::string(path));
                result = ok ? 0 : -ENOENT;
            } else {
                long r = (syscall_num == static_cast<uint32_t>(Syscall::SYS_MKDIR))
#ifdef _WIN32
                    ? ::_mkdir(path)
#else
                    ? ::mkdir(path, 0755)
#endif
                    : ::rmdir(path);
                if (r == -1) r = -errno;
                result = r;
            }
            Logging::DebugHandler::instance().report(
                Logging::DebugCategory::CPU_EXECUTION,
                fmt::format("[SYSCALL] {}('{}') = {}", sc_name, path, result),
                Logging::DebugLevel::INFO);
            break;
        }
        case Syscall::SYS_READLINK: {
            if (arg1 >= memory.size() || arg2 >= memory.size() || arg3 == 0) {
                set_register_32(Register::RAX, static_cast<uint32_t>(-EFAULT));
                return;
            }
            // Safe: readlink operates on a guest-provided path within the VM
            // sandbox (VFS-jailed when --sandbox is active). No TOCTOU risk:
            // the path is read from guest memory once and the VM is
            // single-threaded — no concurrent modification possible.
#ifdef _WIN32
            long result_rl = -ENOSYS;
#else
            long result_rl = readlink(reinterpret_cast<const char*>(&memory[arg1]), reinterpret_cast<char*>(&memory[arg2]), arg3 - 1);
            if (result_rl == -1) { result_rl = -errno; }
            else { memory[arg2 + result_rl] = 0; }
#endif
            set_register_32(Register::RAX, static_cast<uint32_t>(result_rl));
            return;
        }
        case Syscall::SYS_LSEEK: {
            // Offset is mode-aware signed: 32-bit guests pass int32 in ECX
            // (e.g. 0xFFFFFFFE = -2 for SEEK_CUR), 64-bit guests a full
            // int64. Unsigned reinterpretation would turn -2 into ~4 GiB.
            const int64_t offset = is_64bit_mode()
                ? static_cast<int64_t>(arg2)
                : static_cast<int64_t>(static_cast<int32_t>(static_cast<uint32_t>(arg2)));
            if (is_virtual_fd(arg1)) {
                auto* vd = io_vfs_->get_virtual_disk();
                const int64_t pos = vd->lseek(virtual_fds_[arg1], offset,
                    static_cast<int>(arg3));
                result = (pos >= 0) ? pos : -EINVAL;
            } else if (sandbox_check == demi::sandbox::SyscallResult::HANDLED_INTERNALLY) {
                // Sandboxed without host access: a non-vdisk fd is either a
                // std stream (position managed by the fd itself — re-seeking
                // 0/1/2 is meaningless) or unknown. -EBADF for unknowns;
                // streams report ESPIPE like a POSIX pipe would.
                if (arg1 <= 2) {
                    result = -ESPIPE;
                } else {
                    result = -EBADF;
                }
            } else {
                // G5 fd policy: only guest-opened fds may be repositioned;
                // std streams report ESPIPE, engine-owned/unknown fds are
                // refused (an lseek on the bytecode-file or log fd would
                // move the engine's own read position).
                const auto cls = classify_guest_fd(arg1);
                if (cls == GuestFdClass::GUEST_OPENED) {
                    long result_lseek = lseek(arg1, static_cast<off_t>(offset), static_cast<int>(arg3));
                    if (result_lseek == -1) result_lseek = -errno;
                    result = result_lseek;
                } else if (cls == GuestFdClass::STD_STREAM) {
                    result = -ESPIPE;
                } else {
                    Logging::DebugHandler::instance().report(
                        Logging::DebugCategory::CPU_EXECUTION,
                        fmt::format("[SYSCALL] {}(fd={}) refused: engine-owned or unknown fd", sc_name, arg1),
                        Logging::DebugLevel::INFO);
                    result = -EBADF;
                }
            }
            set_register_32(Register::RAX, static_cast<uint32_t>(result));
            return;
        }
        case Syscall::SYS_IOCTL: {
            // SC-005: raw ioctl reaches the kernel with VM-controlled request
            // and argument — TIOCSTI is a documented host terminal-injection
            // primitive. Two gates:
            //   1. The request denylist is unconditional (dangerous family).
            //   2. ioctl requires --allow-ioctl in ALL modes, not just sandbox.
#ifndef TIOCSTI
#define TIOCSTI 0x5412
#endif
#ifndef TIOCLINUX
#define TIOCLINUX 0x541C
#endif
            const uint64_t request = arg2;
            if (request == TIOCSTI || request == TIOCLINUX) {
                Logging::ErrorHandler::instance().report_runtime(
                    Logging::ErrorCode::CPU_GENERIC,
                    fmt::format("Denied dangerous ioctl request 0x{:X} on fd {}", request, arg1),
                    get_pc(),
                    "SC-005: terminal-injection ioctl family denied unconditionally");
                result = -EINVAL;
                break;
            }
            if (!allow_ioctl_) {
                Logging::ErrorHandler::instance().report_runtime(
                    Logging::ErrorCode::CPU_GENERIC,
                    fmt::format("ioctl(fd={}, request=0x{:X}) denied — requires --allow-ioctl", arg1, request),
                    get_pc(),
                    "SC-005: raw ioctl is gated in all modes");
                result = -EPERM;
                break;
            }
            // G5 fd policy: the guest may ioctl only std streams and fds it
            // opened itself (SC-005's request denylist and --allow-ioctl
            // gate still apply above). Virtual-disk handles are not host
            // descriptors, and engine-owned/unknown numbers are refused --
            // an ioctl on the bytecode-file or log fd could reposition or
            // close the engine's own files.
            const auto ioctl_cls = classify_guest_fd(arg1);
            if (ioctl_cls == GuestFdClass::GUEST_OPENED ||
                ioctl_cls == GuestFdClass::STD_STREAM) {
#ifdef _WIN32
                result = -ENOSYS;
#else
                result = syscall(SYS_ioctl, arg1, arg2, arg3);
#endif
            } else {
                Logging::DebugHandler::instance().report(
                    Logging::DebugCategory::CPU_EXECUTION,
                    fmt::format("[SYSCALL] {}(fd={}) refused: engine-owned, virtual, or unknown fd", sc_name, arg1),
                    Logging::DebugLevel::INFO);
                result = -EBADF;
            }
            break;
        }
            Logging::DebugHandler::instance().report(
                Logging::DebugCategory::CPU_EXECUTION,
                fmt::format("[SYSCALL] {}(fd={}, request={}, arg={}) = {}",
                    sc_name, arg1, arg2, arg3, result),
                Logging::DebugLevel::INFO);
            break;
            
        case Syscall::SYS_MMAP:
        case Syscall::SYS_MMAP2:
            Logging::DebugHandler::instance().report(
                Logging::DebugCategory::CPU_EXECUTION,
                fmt::format("[SYSCALL] {} - not fully supported", sc_name),
                Logging::DebugLevel::INFO);
            result = -ENOSYS;
            break;
            
        case Syscall::SYS_FORK:
#ifdef _WIN32
            result = -ENOSYS;
#else
            result = ::fork();
            if (result == 0) {
                register_vm_fd(0);  // child shares stdin
            }
#endif
            Logging::DebugHandler::instance().report(
                Logging::DebugCategory::CPU_EXECUTION,
                fmt::format("[SYSCALL] {}() = {}", sc_name, result),
                Logging::DebugLevel::INFO);
            break;

        case Syscall::SYS_EXECVE:
#ifdef _WIN32
            result = -ENOSYS;
#else
            if (arg1 < memory.size()) {
                size_t max_len = memory.size() - arg1;
                const char* pathname = reinterpret_cast<const char*>(&memory[arg1]);
                size_t path_len = strnlen(pathname, max_len);
                if (path_len < max_len) {
                    std::string path(pathname);
                    if (io_vfs_ && sandbox_check == demi::sandbox::SyscallResult::HANDLED_INTERNALLY) {
                        auto safe = io_vfs_->resolve_safe_path(pathname);
                        if (!safe) { result = -EACCES; break; }
                        path = safe->string();
                    }
                    // POSIX: argv and envp must be non-null arrays; pass an
                    // empty environment rather than nullptr (UB).
                    char* const no_env[] = {nullptr};
                    char* const no_args[] = {nullptr};
                    result = ::execve(path.c_str(), no_args, no_env);
                } else {
                    result = -EFAULT;
                }
            } else {
                result = -EFAULT;
            }
#endif
            Logging::DebugHandler::instance().report(
                Logging::DebugCategory::CPU_EXECUTION,
                fmt::format("[SYSCALL] {}({}) = {}", sc_name,
                    (arg1 < memory.size() ? reinterpret_cast<const char*>(&memory[arg1]) : "?"), result),
                Logging::DebugLevel::INFO);
            break;

        case Syscall::SYS_ALLOC: {
            // Bump allocate arg1 bytes from heap. Returns address or -1 if OOM.
            // Addresses are 64-bit (see CPU addressing model in cpu.hpp).
            // Overflow-safe: a guest-supplied size near 2^64 must not wrap the
            // alignment computation into a tiny allocation (SC-002 class).
            uint64_t size = arg1;
            if (size > memory.size()) {
                result = -1; // OOM (allocation larger than entire VM memory)
                break;
            }
            uint64_t addr = heap_ptr_;
            // Align to 4 bytes — safe: size <= mem_size (<= 4GB), no wrap.
            uint64_t aligned_size = (size + 3) & ~3ULL;
            if (validate_buffer(addr, aligned_size, memory.size())) {
                heap_ptr_ = addr + aligned_size;
                result = static_cast<long>(addr);
            } else {
                result = -1; // OOM
            }
            break;
        }
        case Syscall::SYS_FREE:
            // No-op for bump allocator
            result = 0;
            break;

        case Syscall::SYS_TIME_MS: {
            // Return monotonic milliseconds since epoch
            auto now = std::chrono::steady_clock::now().time_since_epoch();
            result = static_cast<long>(std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
            break;
        }
        case Syscall::SYS_RANDOM: {
            // Return pseudo-random u32 (LCG)
            static uint32_t seed = 12345;
            seed = seed * 1103515245 + 12345;
            result = static_cast<long>(seed);
            break;
        }

        case Syscall::SYS_MEMCPY: {
            // mem.copy(dst=R3, src=R1, n=R2)
            // Overflow-safe validation (SC-002): the old `dst + n <= size`
            // check wrapped for VM-controlled pointers near 2^64/2^32 and
            // passed the bounds check while memmove wrote outside the buffer.
            if (validate_buffer(arg1, arg3, memory.size()) &&
                validate_buffer(arg2, arg3, memory.size())) {
                std::memmove(&memory[arg1], &memory[arg2], arg3);
                result = static_cast<long>(arg1);
            } else {
                result = -EFAULT;
            }
            break;
        }
        case Syscall::SYS_MEMSET: {
            // mem.set(addr=R3, val=R1, n=R2)
            // Addresses are 64-bit (see CPU addressing model in cpu.hpp).
            // Overflow-safe validation (SC-002 class).
            if (validate_buffer(arg1, arg3, memory.size())) {
                std::memset(&memory[arg1], static_cast<int>(arg2 & 0xFF), arg3);
                result = static_cast<long>(arg1);
            } else {
                result = -EFAULT;
            }
            break;
        }
        case Syscall::SYS_STRLEN: {
            // str.len(addr=R3) — count bytes until null
            // Overflow-safe: bail out as soon as the scan reaches memory end.
            uint64_t addr = arg1;
            if (addr >= memory.size()) {
                result = -EFAULT;
                break;
            }
            uint64_t len = 0;
            while (len < memory.size() - addr && memory[addr + len] != 0) {
                len++;
            }
            result = static_cast<long>(len);
            break;
        }

        case Syscall::SYS_PRINT_INT: {
            // Print i32 as decimal ASCII digits to stdout (arg1 = value)
            int32_t val = static_cast<int32_t>(arg1);
            char buf[16];
            int pos = 0;
            if (val < 0) {
                std::cout << '-';
                val = -val;
            }
            if (val == 0) {
                std::cout << '0';
            } else {
                while (val > 0 && pos < 15) {
                    buf[pos++] = '0' + (val % 10);
                    val /= 10;
                }
                // Reverse and output
                for (int i = pos - 1; i >= 0; i--) {
                    std::cout << buf[i];
                }
            }
            result = 0;
            break;
        }

        case Syscall::SYS_ARRAY_NEW: {
            // Allocate (size+1)*4 bytes, store size at offset 0, return addr+4
            // Addresses are 64-bit (see CPU addressing model in cpu.hpp).
            uint64_t size = arg1;
            uint64_t bytes = (size + 1) * 4;
            uint64_t addr = heap_ptr_;
            if (addr + bytes <= memory.size()) {
                heap_ptr_ = addr + bytes;
                // Store element count at offset 0
                uint32_t* hdr = reinterpret_cast<uint32_t*>(&memory[addr]);
                hdr[0] = size;
                // Zero the element region — freshly bumped heap memory is
                // otherwise uninitialized, and for-in/reads would see garbage
                std::memset(&memory[addr + 4], 0, size * 4);
                result = addr + 4; // return address of first element
            } else {
                result = -1;
            }
            break;
        }
        case Syscall::SYS_ARRAY_GET: {
            // Get element i from array at arr (R3=arr, R1=i). arr points to data, header at arr-4.
            // Bounds use subtraction (no unsigned wrap): arr may be -1 on error handles.
            uint32_t arr = arg1, i = arg2;
            if (arr >= 4 && arr <= memory.size() && i < MAX_GROW_SIZE &&
                (i + 1) * 4 <= memory.size() - arr) {
                uint32_t* hdr = reinterpret_cast<uint32_t*>(&memory[arr - 4]);
                if (i < hdr[0]) {
                    uint32_t* data = reinterpret_cast<uint32_t*>(&memory[arr]);
                    result = static_cast<long>(data[i]);
                } else {
                    result = -1; // index out of bounds
                }
            } else {
                result = -1;
            }
            break;
        }
        case Syscall::SYS_ARRAY_SET: {
            // Set element i to val (R3=arr, R1=i, R2=val)
            // Grow-on-null: writing at or past the end behaves like an
            // append -- `let a = []; a[0] = v; a[1] = v; ...`. In-bounds
            // writes return 0. Growth extends in place when the array is
            // the last heap allocation (result 0, no adoption); otherwise
            // a fresh array is bumped, old elements copied, and the new
            // data address returned in R0 for the caller to adopt.
            // R3: growth reserves geometric slack, tracked host-side in
            // array_capacity_ (data addr -> capacity; [arr-4] stays the
            // logical length so GET/LEN/for-in readers are untouched).
            // Interleaved appends to several arrays used to copy on every
            // write and leak the old block, ~4N^2 heap bytes, OOM near
            // ~490 interleaved entries in the 1MB heap. With doubling,
            // each array copies O(log n) times. When the geometric size
            // would not fit, the code falls back to exact-size growth, so
            // the old reach is never lost. Native keeps exact-size growth
            // (native-codegen gap); the 4-byte header layout is shared.
            uint32_t arr = arg1, i = arg2, val = arg3;
            if (arr >= 4 && arr <= memory.size() && i < MAX_GROW_SIZE &&
                (i + 1) * 4 <= memory.size() - arr) {
                uint32_t* hdr = reinterpret_cast<uint32_t*>(&memory[arr - 4]);
                if (i < hdr[0]) {
                    uint32_t* data = reinterpret_cast<uint32_t*>(&memory[arr]);
                    data[i] = val;
                    result = 0;
                } else {
                    // Grow (append). cap = reserved slots (host-side map;
                    // fresh arrays have none, so cap == len exactly like
                    // the old exact-size behavior). The block always
                    // contains cap slots, so writes inside the slack are
                    // pure in-place stores regardless of heap position --
                    // only growth BEYOND cap allocates, doubling then, so
                    // an array copies O(log n) times total.
                    uint32_t old_len = hdr[0];
                    uint32_t cap = old_len;
                    auto cap_it = array_capacity_.find(arr);
                    if (cap_it != array_capacity_.end()) cap = cap_it->second;
                    uint32_t* data = reinterpret_cast<uint32_t*>(&memory[arr]);
                    if (i < cap) {
                        // Reserved slack absorbs the append in place.
                        hdr[0] = i + 1;
                        data[i] = val;
                        result = 0;
                    } else if (arr + static_cast<uint64_t>(cap) * 4 == heap_ptr_) {
                        // Last allocation -> extend in place, keep the
                        // address (no adoption needed)
                        uint32_t new_cap = (i + 1 > cap * 2) ? (i + 1) : cap * 2;
                        uint64_t bytes = static_cast<uint64_t>(new_cap - cap) * 4;
                        if (heap_ptr_ + bytes > memory.size()) {
                            new_cap = i + 1;  // geometric slack would not fit
                            bytes = static_cast<uint64_t>(new_cap - cap) * 4;
                        }
                        if (heap_ptr_ + bytes <= memory.size()) {
                            std::memset(&memory[heap_ptr_], 0, bytes);
                            heap_ptr_ += bytes;
                            hdr[0] = i + 1;
                            array_capacity_[arr] = new_cap;
                            data[i] = val;
                            result = 0;
                        } else {
                            result = -1; // OOM
                        }
                    } else {
                        // Displaced: bump a bigger array, copy, hand the
                        // new address to the caller
                        uint32_t new_cap = (i + 1 > cap * 2) ? (i + 1) : cap * 2;
                        uint64_t bytes = static_cast<uint64_t>(new_cap + 1) * 4;
                        uint64_t addr = heap_ptr_;
                        if (addr + bytes > memory.size() || addr + bytes <= addr) {
                            new_cap = i + 1;  // geometric slack would not fit
                            bytes = static_cast<uint64_t>(new_cap + 1) * 4;
                        }
                        if (addr + bytes <= memory.size() && addr + bytes > addr) {
                            heap_ptr_ = addr + bytes;
                            uint32_t* nh = reinterpret_cast<uint32_t*>(&memory[addr]);
                            nh[0] = i + 1;
                            if (old_len > 0) {
                                std::memmove(&memory[addr + 4], &memory[arr], old_len * 4);
                            }
                            std::memset(&memory[addr + 4 + old_len * 4], 0,
                                        static_cast<size_t>(new_cap - old_len) * 4);
                            data = reinterpret_cast<uint32_t*>(&memory[addr + 4]);
                            data[i] = val;
                            result = addr + 4; // caller must adopt the new address
                            array_capacity_.erase(arr);
                            array_capacity_[static_cast<uint32_t>(addr + 4)] = new_cap;
                        } else {
                            result = -1; // OOM
                        }
                    }
                }
            } else {
                result = -1;
            }
            break;
        }

        case Syscall::SYS_FILE_OPEN: {
            // file.open(path_addr, flags) → fd. path is null-terminated string in VM memory.
            const char* path = reinterpret_cast<const char*>(&memory[arg1]);
            int flags = static_cast<int>(arg2);
            int fd = open(path, flags, 0644);
            result = fd;
            break;
        }
        case Syscall::SYS_FILE_READ: {
            // file.read(fd, buf_addr, n) → bytes_read
            // Overflow-safe validation (SC-002 class).
            int fd = static_cast<int>(arg1);
            if (validate_buffer(arg2, arg3, memory.size())) {
                ssize_t n = read(fd, &memory[arg2], arg3);
                result = static_cast<long>(n);
            } else {
                result = -1;
            }
            break;
        }
        case Syscall::SYS_FILE_WRITE: {
            // file.write(fd, buf_addr, n) → bytes_written
            // Overflow-safe validation (SC-002 class).
            int fd = static_cast<int>(arg1);
            if (validate_buffer(arg2, arg3, memory.size())) {
                ssize_t n = write(fd, &memory[arg2], arg3);
                result = static_cast<long>(n);
            } else {
                result = -1;
            }
            break;
        }
        case Syscall::SYS_FILE_CLOSE: {
            int fd = static_cast<int>(arg1);
            result = close(fd);
            break;
        }

        case Syscall::SYS_SQRT_F: {
            float fval; int32_t iv = static_cast<int32_t>(arg1);
            std::memcpy(&fval, &iv, sizeof(fval));
            float r = sqrtf(fval);
            int32_t res; std::memcpy(&res, &r, sizeof(res));
            result = static_cast<long>(res);
            break;
        }

        case Syscall::SYS_ARRAY_LEN: {
            // arr points at data; the length dword lives at [arr-4]
            uint32_t arr = arg1;
            if (arr >= 4 && arr <= memory.size()) {
                uint32_t* hdr = reinterpret_cast<uint32_t*>(&memory[arr - 4]);
                result = static_cast<long>(hdr[0]);
            } else {
                result = -1;
            }
            break;
        }

        case Syscall::SYS_FORMAT_F32: {
            // arg1 = the f32 bit pattern; formats as decimal text (snprintf,
            // %g — compact, up to 6 significant digits) into the buffer at
            // arg2 (VM address). Returns the byte count written.
            uint32_t bits = static_cast<uint32_t>(arg1);
            float f;
            std::memcpy(&f, &bits, sizeof f);
            if (arg2 < memory.size()) {
                int n = std::snprintf(reinterpret_cast<char*>(&memory[arg2]),
                                      memory.size() - arg2, "%g",
                                      static_cast<double>(f));
                result = n > 0 ? n : -1;
            } else {
                result = -1;
            }
            break;
        }

        case Syscall::SYS_GFX_OPEN: {
            // arg1 = width, arg2 = height → RAX = fb handle (1), or -1
            // The framebuffer lives in VM memory: the device returns a
            // handle and the caller allocates w*h*4 bytes from the heap.
            if (!gfx_device_) { result = -1; break; }
            const uint64_t handle = gfx_device_->open(
                static_cast<uint32_t>(arg1), static_cast<uint32_t>(arg2));
            result = handle != 0 ? static_cast<long>(handle) : -1L;
            break;
        }

        case Syscall::SYS_GFX_PRESENT: {
            // arg1 = framebuffer VM address; validate fully before the copy
            const uint64_t fb = arg1;
            if (!gfx_device_ || !gfx_device_->is_open()) { result = -1; break; }
            const size_t fb_bytes = static_cast<size_t>(gfx_device_->width()) *
                                    gfx_device_->height() * 4;
            if (!validate_buffer(fb, fb_bytes, memory.size())) { result = -1; break; }
            result = gfx_device_->present(
                std::vector<uint8_t>(memory.begin() + fb, memory.begin() + fb + fb_bytes));
            break;
        }

        case Syscall::SYS_GFX_POLL: {
            // → event type: 0 none, 1 quit, 2 key, 3 mouse move,
            //   4 mouse down, 5 mouse up.
            // arg1 = state VM address (optional): when nonzero, the mouse
            // position/buttons and last_key fields (state+44..56) are
            // updated from the device after draining the event queue.
            if (!gfx_device_) { result = 1L; break; }
            int32_t mx = 0, my = 0;
            uint32_t btns = 0, lkey = 0;
            result = static_cast<long>(gfx_device_->poll_mouse(mx, my, btns, lkey));
            if (arg1 != 0 && arg1 + 64 <= memory.size()) {
                dword_write_helper(memory.data(), arg1 + 44, static_cast<uint32_t>(mx));
                dword_write_helper(memory.data(), arg1 + 48, static_cast<uint32_t>(my));
                dword_write_helper(memory.data(), arg1 + 52, btns);
                dword_write_helper(memory.data(), arg1 + 56, lkey);
            }
            break;
        }

        case Syscall::SYS_GFX_CLOSE: {
            result = gfx_device_ ? gfx_device_->close() : -1;
            break;
        }

        case Syscall::SYS_GFX_RESIZABLE: {
            // arg1 != 0 → lock the window at its current size
            if (!gfx_device_) { result = -1; break; }
            result = gfx_device_->set_resizable(arg1 != 0);
            break;
        }

        case Syscall::SYS_ARGC: {
            result = host_argc_;
            break;
        }

        case Syscall::SYS_ARGV: {
            // Copy the host argv strings into VM memory: one i32 pointer
            // per argument at the block start (NUL-terminated list of
            // pointers, last entry 0), strings packed after it. The block
            // is bump-allocated from the VM heap each call.
            // Layout: [ptr0][ptr1]..[ptrN=0][str0\0][str1\0]...
            if (host_argc_ <= 0 || !host_argv_) {
                result = 0;
                break;
            }
            size_t total = 0;
            for (int i = 0; i < host_argc_; ++i) {
                total += std::strlen(host_argv_[i]) + 1;
            }
            size_t need = (static_cast<size_t>(host_argc_) + 1) * 4 + total;
            // Bump-allocate from the VM heap (same discipline as SYS_ALLOC).
            uint64_t block = heap_ptr_;
            uint64_t aligned_need = (need + 3) & ~3ULL;
            if (!validate_buffer(block, aligned_need, memory.size())) {
                result = -1;        // OOM
                break;
            }
            heap_ptr_ = block + aligned_need;
            uint64_t ptr_area = block;
            uint64_t str_area = block + (static_cast<size_t>(host_argc_) + 1) * 4;
            uint64_t cursor = str_area;
            for (int i = 0; i < host_argc_; ++i) {
                size_t len = std::strlen(host_argv_[i]) + 1;
                std::memcpy(&memory[static_cast<size_t>(cursor)], host_argv_[i], len);
                uint32_t ptr = static_cast<uint32_t>(cursor);
                std::memcpy(&memory[static_cast<size_t>(ptr_area) + static_cast<size_t>(i) * 4], &ptr, 4);
                cursor += len;
            }
            uint32_t zero = 0;
            std::memcpy(&memory[static_cast<size_t>(ptr_area) + static_cast<size_t>(host_argc_) * 4], &zero, 4);
            result = static_cast<long>(block);
            break;
        }

        default:
            Logging::ErrorHandler::instance().report_runtime(
                Logging::ErrorCode::IO_GENERIC,
                fmt::format("[SYSCALL] Unsupported syscall: {} (num={})",
                    sc_name, syscall_num),
                get_pc(),
                "Unsupported syscall");
            result = -ENOSYS;
            break;
    }
    
    // Set return value (negative for errors, non-negative for success)
    set_register_32(Register::RAX, static_cast<uint32_t>(result));
}
