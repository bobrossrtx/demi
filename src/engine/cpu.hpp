#pragma once
#include <vector>
#include <memory>
#include <cstdint>
#include <string>
#include <stdexcept>
#include <unordered_set>
#include <unordered_map>

#include "../config.hpp"
#include "../debug/debug_handler.hpp"
#include "cpu_registers.hpp"  // New extended register architecture
#include "device_manager.hpp"
#include "interrupt_controller.hpp"  // Interrupt system support
#include "devices/timer_device.hpp"  // Timer device
// GfxDevice is only held by pointer here — forward-declared to keep the
// X11-polluting header (Bool/Status/None/CursorShape macros) out of every
// TU that includes cpu.hpp. Full definition comes from device_factory.hpp.
namespace vhw { class GfxDevice; }
// #include "speculative_execution.hpp"  // Speculative execution support (temporarily disabled)

#include "sandbox_policy.hpp"
#include "vfs.hpp"
#include "virtual_disk.hpp"

using DemiEngine_Registers::Register;
using DemiEngine_Registers::RegisterNames;
using DemiEngine_Registers::TOTAL_REGISTERS;

// CPU Runtime Exception
class CPUException : public std::runtime_error {
public:
    explicit CPUException(const std::string& message) 
        : std::runtime_error(message) {}
};

// CPU Operation Modes
enum class CPUMode : uint8_t {
    MODE_32BIT = 0,     // 32-bit mode (legacy compatibility)
    MODE_64BIT = 1      // 64-bit mode (extended operations)
};

// The ISA is defined once in src/isa/opcodes.hpp (demi::isa::Opcode).
#include "../isa/opcodes.hpp"
// Toolchain-wide call sites use the unqualified name; the canonical
// definition now lives in demi::isa.
using demi::isa::Opcode;


class CPU {
public:
    // Constants
    // Maximum call-stack nesting depth. The frame model consumes real stack
    // space per level (frame size + FP/ret), so genuine exhaustion is caught
    // by the SP-based stack validation (stack_limit_ / memory bounds) long
    // before this counter matters — it only guards against runaway recursion
    // that somehow avoids consuming stack. 65536 ≈ 1 MiB of minimum-size
    // frames with the default 1 MiB memory.
    static constexpr size_t MAX_CALL_DEPTH = 65536;
    static constexpr uint32_t DEFAULT_STACK_LIMIT = 64; // Default minimum SP (enough for 16 pushes) before overflow detection
    static constexpr int kFirstVirtualFd = 1000;        // synthetic vdisk fds start above any host fd the guest could guess

    // ── Addressing model ─────────────────────────────────────────────
    // All VM memory addresses are 64-bit (uint64_t) end to end. The memory
    // map for a program with size N bytes:
    //   [0 .. code_end)        bytecode + data, entry at address 0
    //   [0x10000 .. heap_top)  heap (bump allocator; SYS_ALLOC, arrays,
    //                          struct literals). Heap base stays 0x10000.
    //   [N-4 .. N)             stack top — RSP/RBP start at N and grow down.
    // Addresses come from bytecode operands (read_address_from_program,
    // always a 4-byte little-endian imm32 -- the 4 GB memory ceiling is
    // the whole address space; LOADEX/STOREX carry the 64-bit forms) or
    // registers; both are 64-bit. The only
    // allocation ceiling is DEMI_MAX_MEMORY_SIZE (config.hpp).
    // NOTE: the Program Counter (RIP) remains uint32_t — bytecode offsets,
    // not memory addresses. Program size is bounded by memory size but the
    // executable image itself is expected to stay well under 4 GB.

    explicit CPU(size_t memory_size = 0); // 0 means use default size
    static CPU create_test_cpu(); // Factory method for test compatibility
    ~CPU();

    void reset();
    void execute(const std::vector<uint8_t>& program, uint32_t entry_address = 0, size_t max_steps = 0);
    void run(const std::vector<uint8_t>& program); // resets and runs whole program
    bool step(const std::vector<uint8_t>& program); // executes one instruction, returns false if halted or error
    void print_state(const std::string& info) const;
    void print_registers() const;
    void print_extended_registers() const; // Show all 50 registers
    void print_register_update(Register reg, uint64_t old_value, uint64_t new_value) const; // Print register change message
    void print_memory(std::size_t start = 0, std::size_t end = 0x20) const; // Print first 32 bytes by default

    // Memory management
    size_t get_memory_size() const { return memory.size(); }
    void resize_memory(size_t new_size); // Dynamic memory resizing

    // CPU Mode Management (x32/x64 support)
    CPUMode get_cpu_mode() const { return cpu_mode; }
    void set_cpu_mode(CPUMode mode) {
        cpu_mode = mode;
        // Only log mode switch if not in quiet assembly test mode
        if (!Config::quiet_assembly_test) {
            Logging::DebugHandler::instance().report(Logging::DebugCategory::CPU_EXECUTION, fmt::format(
                "CPU mode switched to {}-bit",
                (mode == CPUMode::MODE_64BIT) ? 64 : 32), Logging::DebugLevel::INFO);
        }
    }
    bool is_64bit_mode() const { return cpu_mode == CPUMode::MODE_64BIT; }
    bool is_32bit_mode() const { return cpu_mode == CPUMode::MODE_32BIT; }

    // Mode-aware register operations
    uint64_t get_register_mode_aware(Register reg) const {
        if (is_32bit_mode()) {
            return get_register_32(reg); // Return only lower 32 bits in 32-bit mode
        }
        return get_register_64(reg); // Return full 64 bits in 64-bit mode
    }

    void set_register_mode_aware(Register reg, uint64_t value) {
        if (is_32bit_mode()) {
            set_register_32(reg, static_cast<uint32_t>(value)); // Only set lower 32 bits
        } else {
            set_register_64(reg, value); // Set full 64 bits
        }
    }

    // Get effective register size based on current mode
    size_t get_register_size() const {
        return is_64bit_mode() ? 8 : 4; // 8 bytes for 64-bit, 4 bytes for 32-bit
    }

    // Address size helper
    size_t get_address_size() const {
        return is_64bit_mode() ? 8 : 4;
    }

    // Operand mask helper
    uint64_t get_operand_mask() const {
        return is_64bit_mode() ? 0xFFFFFFFFFFFFFFFF : 0xFFFFFFFF;
    }

    // Helper to read address from program stream
    uint64_t read_address_from_program(const std::vector<uint8_t>& program, uint64_t offset) const;

    // Extended register access (64-bit registers)
    uint64_t get_register(Register reg) const;
    void set_register(Register reg, uint64_t value);

    // Enhanced register operations with size specification
    uint64_t get_register_64(Register reg) const { return get_register(reg); }
    uint32_t get_register_32(Register reg) const { return static_cast<uint32_t>(get_register(reg)); }
    uint16_t get_register_16(Register reg) const { return static_cast<uint16_t>(get_register(reg)); }
    uint8_t get_register_8(Register reg) const { return static_cast<uint8_t>(get_register(reg)); }

    void set_register_64(Register reg, uint64_t value) { set_register(reg, value); }
    void set_register_32(Register reg, uint32_t value) {
        // In x86-64, writing to 32-bit register zeros the upper 32 bits
        // This is standard x86-64 behavior
        set_register(reg, static_cast<uint64_t>(value));
    }
    void set_register_16(Register reg, uint16_t value) {
        // Preserve upper 48 bits when setting lower 16 bits
        uint64_t current = get_register(reg);
        set_register(reg, (current & 0xFFFFFFFFFFFF0000ULL) | value);
    }
    void set_register_8(Register reg, uint8_t value) {
        // Preserve upper 56 bits when setting lower 8 bits
        uint64_t current = get_register(reg);
        set_register(reg, (current & 0xFFFFFFFFFFFFFF00ULL) | value);
    }

    // Extended register validation
    bool is_valid_register(Register reg) const {
        return static_cast<size_t>(reg) < TOTAL_REGISTERS;
    }
    bool is_extended_register(Register reg) const {
        auto index = static_cast<size_t>(reg);
        return index >= 8 && index < 16; // R8-R15
    }
    
    // Sync legacy registers to new register system (for testing)
    void sync_from_legacy_registers();

    // SIMD register access (128-bit XMM registers)
    void get_xmm_register(Register xmm_reg, uint64_t& low, uint64_t& high) const {
        if (RegisterNames::is_simd(xmm_reg)) {
            low = get_register(xmm_reg);
            // Get corresponding high part
            auto high_reg = static_cast<Register>(static_cast<size_t>(xmm_reg) + 1);
            high = get_register(high_reg);
        }
    }

    void set_xmm_register(Register xmm_reg, uint64_t low, uint64_t high) {
        if (RegisterNames::is_simd(xmm_reg)) {
            set_register(xmm_reg, low);
            // Set corresponding high part
            auto high_reg = static_cast<Register>(static_cast<size_t>(xmm_reg) + 1);
            set_register(high_reg, high);
        }
    }

    // FPU register access (80-bit floating point)
    void get_fpu_register(Register st_reg, uint64_t& mantissa, uint64_t& exponent_sign) const {
        mantissa = 0;
        exponent_sign = 0;
        if (RegisterNames::is_fpu(st_reg)) {
            mantissa = get_register(st_reg);
            // Get corresponding metadata part
            auto meta_reg = static_cast<Register>(static_cast<size_t>(st_reg) + 1);
            exponent_sign = get_register(meta_reg);
        }
    }

    void set_fpu_register(Register st_reg, uint64_t mantissa, uint64_t exponent_sign) {
        if (RegisterNames::is_fpu(st_reg)) {
            set_register(st_reg, mantissa);
            // Set corresponding metadata part
            auto meta_reg = static_cast<Register>(static_cast<size_t>(st_reg) + 1);
            set_register(meta_reg, exponent_sign);
        }
    }

    // Convenience method to get FPU register as double
    double get_fpu_register_as_double(Register st_reg) const {
        uint64_t mantissa, exponent_sign;
        get_fpu_register(st_reg, mantissa, exponent_sign);
        
        // Simple conversion for testing - in practice would need full 80-bit conversion
        // For now, interpret mantissa as 64-bit double representation via safe memcpy
        double result;
        std::memcpy(&result, &mantissa, sizeof(double));
        return result;
    }

    // Convert 64-bit integer representation to double using type-safe bitcast
    double fpu_get_double_x64(uint64_t raw) const {
        double result;
        std::memcpy(&result, &raw, sizeof(double));
        return result;
    }

    // AVX register access (256-bit YMM registers)
    void get_ymm_register(Register ymm_reg, uint64_t parts[4]) const {
        if (RegisterNames::is_simd(ymm_reg)) {
            // Lower 128 bits from XMM
            get_xmm_register(ymm_reg, parts[0], parts[1]);

            // Upper 128 bits from YMM high parts
            auto base_index = static_cast<size_t>(ymm_reg) - static_cast<size_t>(Register::XMM0);
            auto high2_reg = static_cast<Register>(static_cast<size_t>(Register::YMM0_HIGH2) + base_index * 2);
            auto high3_reg = static_cast<Register>(static_cast<size_t>(Register::YMM0_HIGH3) + base_index * 2);
            parts[2] = get_register(high2_reg);
            parts[3] = get_register(high3_reg);
        }
    }

    void set_ymm_register(Register ymm_reg, const uint64_t parts[4]) {
        if (RegisterNames::is_simd(ymm_reg)) {
            // Lower 128 bits to XMM
            set_xmm_register(ymm_reg, parts[0], parts[1]);

            // Upper 128 bits to YMM high parts
            auto base_index = static_cast<size_t>(ymm_reg) - static_cast<size_t>(Register::XMM0);
            auto high2_reg = static_cast<Register>(static_cast<size_t>(Register::YMM0_HIGH2) + base_index * 2);
            auto high3_reg = static_cast<Register>(static_cast<size_t>(Register::YMM0_HIGH3) + base_index * 2);
            set_register(high2_reg, parts[2]);
            set_register(high3_reg, parts[3]);
        }
    }

    // SIMD and FPU control register access
    uint32_t get_mxcsr() const { return static_cast<uint32_t>(get_register(Register::MXCSR)); }
    void set_mxcsr(uint32_t value) { set_register(Register::MXCSR, value); }

    uint16_t get_fpu_control() const { return static_cast<uint16_t>(get_register(Register::FPU_CONTROL)); }
    void set_fpu_control(uint16_t value) { set_register(Register::FPU_CONTROL, value); }

    uint16_t get_fpu_status() const { return static_cast<uint16_t>(get_register(Register::FPU_STATUS)); }
    void set_fpu_status(uint16_t value) { set_register(Register::FPU_STATUS, value); }

    uint16_t get_fpu_tag() const { return static_cast<uint16_t>(get_register(Register::FPU_TAG)); }
    void set_fpu_tag(uint16_t value) { set_register(Register::FPU_TAG, value); }

    // Register name support for debugging
    std::string get_register_name(Register reg) const;

    // Legacy register access (for backward compatibility)
    const std::vector<uint32_t>& get_registers() const { return legacy_registers; }
    std::vector<uint32_t>& get_registers() { return legacy_registers; } // Non-const version for opcodes

    // 64-bit register access (for extended operations like LOADEX, STOREX, DIV64, MUL64, etc.)
    const std::vector<uint64_t>& get_registers_64() const { return registers; }
    std::vector<uint64_t>& get_registers_64() { return registers; } // Non-const version for opcodes

    std::vector<uint8_t>& get_memory() { return memory; }
    const std::vector<uint8_t>& get_memory() const { return memory; }
    uint32_t get_flags() const { return static_cast<uint32_t>(registers[static_cast<size_t>(Register::RFLAGS)]); }
    void set_flags(uint32_t value) { registers[static_cast<size_t>(Register::RFLAGS)] = value; }
    uint32_t get_pc() const { return static_cast<uint32_t>(registers[static_cast<size_t>(Register::RIP)]); }
    // Stack pointers are 64-bit (RSP starts at memory.size(); see the
    // addressing model note above). PC remains uint32 (bytecode offsets).
    uint64_t get_sp() const { return registers[static_cast<size_t>(Register::RSP)]; }
    uint64_t get_fp() const { return registers[static_cast<size_t>(Register::RBP)]; }
    int get_arg_offset() const { return arg_offset; }
    void set_arg_offset(int value) { arg_offset = value; }
    
    // Call stack depth management
    size_t get_call_depth() const { return call_depth; }
    void increment_call_depth() { call_depth++; }
    void decrement_call_depth() { if (call_depth > 0) call_depth--; }
    void reset_call_depth() { call_depth = 0; }
    
    // Set custom max call depth for testing (0 = use default MAX_CALL_DEPTH)
    void set_max_call_depth_override(size_t depth) { max_call_depth_override = depth; }
    size_t get_effective_max_call_depth() const { 
        return max_call_depth_override > 0 ? max_call_depth_override : MAX_CALL_DEPTH; 
    }

    void set_pc(uint32_t value) { registers[static_cast<size_t>(Register::RIP)] = value; }
    void set_sp(uint64_t value) { registers[static_cast<size_t>(Register::RSP)] = value; }
    void set_fp(uint64_t value) { registers[static_cast<size_t>(Register::RBP)] = value; }

    uint8_t fetch_operand();
    void write_mem32(uint64_t addr, uint32_t value);
    uint32_t read_mem32(uint64_t addr) const;
    void write_mem64(uint64_t addr, uint64_t value);
    uint64_t read_mem64(uint64_t addr) const;

    // Overflow-safe buffer validation for syscall handlers (SC-002 class):
    // `addr + len` is never computed, so no wraparound can pass the check.
    // Returns true iff [addr, addr+len) lies entirely within VM memory.
    static bool validate_buffer(uint64_t addr, uint64_t len, size_t mem_size) {
        return addr <= mem_size && len <= mem_size - addr;
    }

    // Debug-only memory access validation (no-op in release builds)
    // Returns true if access is valid, false if out-of-bounds
    bool validate_memory_read(uint64_t addr, size_t size = 1) const;
    bool validate_memory_write(uint64_t addr, size_t size = 1) const;

    // Stack limit for overflow detection (configurable minimum SP value)
    uint32_t get_stack_limit() const { return stack_limit_; }
    void set_stack_limit(uint32_t limit) { stack_limit_ = limit; }

    // Debug-only stack access validation (no-op in release builds)
    // Returns true if push/pop is safe, false if overflow/underflow would occur
    // Uses stack_limit_ to detect potential overflow before SP would underflow
    bool validate_stack_push(size_t bytes = 4) const;
    bool validate_stack_pop(size_t bytes = 4) const;

    void print_stack_frame(const std::string& label) const;

    uint64_t get_last_accessed_addr() const { return last_accessed_addr; }
    uint64_t get_last_modified_addr() const { return last_modified_addr; }

    // I/O operations for opcode handlers
    uint8_t read_port(uint8_t port) { return readPort(port); }
    void write_port(uint8_t port, uint8_t value) { writePort(port, value); }
    std::string read_port_string(uint8_t port, uint8_t maxLength = 255) { return readPortString(port, maxLength); }
    void write_port_string(uint8_t port, const std::string& str) { writePortString(port, str); }

    // Additional I/O methods for word and dword operations
    uint16_t read_port_word(uint8_t port) { return vhw::DeviceManager::instance().readPortWord(port); }
    void write_port_word(uint8_t port, uint16_t value) { vhw::DeviceManager::instance().writePortWord(port, value); }
    uint32_t read_port_dword(uint8_t port) { return vhw::DeviceManager::instance().readPortDWord(port); }
    void write_port_dword(uint8_t port, uint32_t value) { vhw::DeviceManager::instance().writePortDWord(port, value); }

    // FPU Stack Management
    void fpu_push(double value);
    double fpu_pop();
    double fpu_peek(uint8_t offset = 0) const;
    void fpu_store(uint8_t offset, double value);
    uint8_t get_fpu_stack_top() const { return fpu_stack_top; }
    void set_fpu_stack_top(uint8_t top) { fpu_stack_top = top & 0x7; }
    uint16_t get_fpu_control_word() const { return fpu_control_word; }
    void set_fpu_control_word(uint16_t cw) { fpu_control_word = cw; }
    uint16_t get_fpu_status_word() const { return fpu_status_word; }
    void set_fpu_status_word(uint16_t sw) { fpu_status_word = sw; }
    void fpu_init(); // Initialize FPU state

    // Interrupt System Support
    DemiEngine_Interrupts::InterruptController& get_interrupt_controller() { return interrupt_controller_; }
    const DemiEngine_Interrupts::InterruptController& get_interrupt_controller() const { return interrupt_controller_; }

    void set_timer_device(std::shared_ptr<vhw::TimerDevice> td) { timer_device_ = std::move(td); }
    bool has_timer_device() const { return timer_device_ != nullptr; }
    void set_gfx_device(vhw::GfxDevice* gd) { gfx_device_ = gd; }

    // Heap allocator
    uint64_t get_heap_ptr() const { return heap_ptr_; }
    void set_heap_ptr(uint64_t p) { heap_ptr_ = p; }

    // WIDE prefix state (item 6): WIDE (0xDF) makes the next LOAD/STORE/
    // SWAP access a 4-byte little-endian dword. The prefix self-clears
    // after one memory instruction.
    bool is_wide_pending() const { return wide_pending_; }
    void set_wide_pending(bool v) { wide_pending_ = v; }

    // ── Exception support (opcode 0x42 sub-ops) ──────────────────────────
    //
    // A landing pad is one frame's registered catch point: the FP of the
    // frame that ran TRY_PUSH and the PC of its catch handler. Pads live on
    // an engine-side stack; THROW walks it newest-first, unwinding the frame
    // chain (R5'=[R5]; PC=[R5+4]; R4=R5+8) until a pad whose FP is still on
    // the current chain matches, then jumps to the handler with the active
    // exception object address in R0. Unhandled throws propagate to the
    // host as CPUException (the pre-existing panic path).
    struct LandingPad {
        uint64_t frame_fp;   // R5 of the frame owning the try
        uint64_t handler_pc; // catch-block entry PC
    };
    void try_push(uint64_t fp, uint64_t handler_pc) { landing_pads_.push_back({fp, handler_pc}); }
    void try_pop() { if (!landing_pads_.empty()) landing_pads_.pop_back(); }
    void clear_landing_pads() { landing_pads_.clear(); }
    // Drop every pad whose frame_fp is not on the R5 chain rooted at fp_from
    // (stale pads from frames unwound past their try).
    void prune_landing_pads(uint64_t chain_top);
    const std::vector<LandingPad>& landing_pads() const { return landing_pads_; }

    // The in-flight exception: the VM address of the exception object
    // (24-byte record: [0]=type_tag [1]=name [2]=id [3]=reason [4]=resolution,
    // allocated via SYS_ALLOC), and whether one is active.
    uint64_t active_exception_ = 0;
    bool exception_active_ = false;
    void set_active_exception(uint64_t obj) { active_exception_ = obj; exception_active_ = true; }
    void clear_active_exception() { active_exception_ = 0; exception_active_ = false; }
    bool exception_active() const { return exception_active_; }
    uint64_t active_exception() const { return active_exception_; }

    // Raised-fault metadata: set by fault sites (div-by-zero, stack
    // overflow, ...) before unwinding so the catch handler can inspect
    // what happened when the exception object is synthetic.
    void set_fault_code(uint32_t code) { fault_code_ = code; }
    uint32_t fault_code() const { return fault_code_; }

    
    /**
     * @brief Trigger an interrupt
     * @param vector Interrupt vector number (0x00-0xFF)
     */
    void trigger_interrupt(uint8_t vector);
    
    /**
     * @brief Handle pending interrupts (called before each instruction)
     * @param program Current program bytecode
     * @param running Reference to running flag
     * @return true if an interrupt was handled
     */
    bool handle_pending_interrupts(const std::vector<uint8_t>& program, bool& running);
    
    /**
     * @brief Handle Linux-style syscalls (INT 0x80)
     * @param running Reference to execution flag
     */
    void handle_syscall(bool& running);

    /**
     * @brief Handle external stdlib calls (INT 0x81).
     *
     * R6 (RSI) holds the extern function id; arguments arrive in R0-R3.
     * The callee is looked up in the extern symbol table installed by
     * set_extern_symbols() and invoked through call_extern() with
     * r14 = ABI block pointer, r15 = VM memory base. Result lands in R0.
     * @param running Reference to execution flag
     */
    void handle_extcall(bool& running);

    /**
     * @brief Install extern function pointers (id = index), resolved from
     *        libdemi_stdlib.so. Must be called before executing bytecode
     *        that contains INT 0x81 external calls.
     * @param fns Function pointers in EXTCALL id order
     */
    void set_extern_symbols(std::vector<void*> fns) {
        extern_symbols_ = std::move(fns);
    }

    /**
     * @brief Set the ABI block pointer passed to stdlib functions in r14.
     *        Layout: [0] = void (*)(const void* host, uint64_t len) —
     *        engine-side stdout emitter.
     * @param block Pointer to the block; copied into the engine
     */
    void set_abi_block(void* block) { abi_block_ = block; }
    
    /**
     * @brief Save CPU state to stack (for interrupt handling)
     */
    void save_interrupt_state();
    
    /**
     * @brief Restore CPU state from stack (for IRET)
     */
    void restore_interrupt_state();

    // Speculative Execution Support (temporarily disabled)
    // SpeculativeExecution::SpeculativeExecutor& get_speculative_executor() { return speculative_executor; }
    // const SpeculativeExecution::SpeculativeExecutor& get_speculative_executor() const { return speculative_executor; }

    // Sandbox & VFS attachments
    demi::sandbox::SyscallDispatcher* sandbox_dispatcher_ = nullptr;
    demi::sandbox::VirtualFileSystem* io_vfs_ = nullptr;
    bool has_security_fault_ = false;

    // Execution I/O hooks 
    using SyscallHook = std::function<bool(uint32_t syscall_id, uint32_t arg1, uint32_t arg2, uint32_t arg3, uint32_t arg4, uint32_t arg5, int32_t& result)>;
    using StdoutHook = std::function<void(int fd, const std::vector<uint8_t>& data)>;
    using StdinHook = std::function<void(size_t max_count, std::vector<uint8_t>& data)>;

    SyscallHook syscall_hook_;
    // Extern stdlib function pointers (EXTCALL id order) and the ABI block
    std::vector<void*> extern_symbols_;
    void* abi_block_ = nullptr;
    StdoutHook stdout_hook_;
    StdinHook stdin_hook_;
    // Host command line (native mode): the _start stub stores the entry
    // RSP at VM+0x1FF0; the runtime copies argc/argv out through
    // set_process_args so SYS_ARGC/SYS_ARGV can serve them.
    int host_argc_ = 0;
    char** host_argv_ = nullptr;

    // Record the host process's argument vector for SYS_ARGC/SYS_ARGV.
    void set_process_args(int argc, char** argv) {
        host_argc_ = argc;
        host_argv_ = argv;
    }

    void set_hooks(SyscallHook syscall_hook, StdoutHook stdout_hook, StdinHook stdin_hook) {
        syscall_hook_ = std::move(syscall_hook);
        stdout_hook_ = std::move(stdout_hook);
        stdin_hook_ = std::move(stdin_hook);
    }

    void set_sandbox_environment(demi::sandbox::SyscallDispatcher* dispatcher, 
                                 demi::sandbox::VirtualFileSystem* vfs) {
        sandbox_dispatcher_ = dispatcher;
        io_vfs_ = vfs;
    }

    bool has_security_fault() const { return has_security_fault_; }
    void clear_security_fault() { has_security_fault_ = false; }

    void register_vm_fd(int fd) { vm_opened_fds_.insert(fd); }
    bool is_vm_fd(int fd) const { return vm_opened_fds_.count(fd) > 0; }

    // Synthetic vdisk fds must never collide with a live mapping: fd ids
    // are recycled ids from the lowest free slot (1000+), not size()-based
    // -- open, open, close, open would otherwise re-issue the id of a
    // still-open mapping and silently repoint its handle.
    int allocate_virtual_fd(int vd_handle) {
        int fd = kFirstVirtualFd;
        while (virtual_fds_.count(fd) != 0) ++fd;
        virtual_fds_[fd] = vd_handle;
        return fd;
    }

    // G5: classification for guest fd access, shared by every fd-taking
    // syscall (read/write/close/lseek/ioctl/fstat/getdents). The guest may
    // touch only fds it opened itself, the vdisk-backed virtual fds, and
    // the std stream a given operation naturally means (stdin for reads,
    // stdout/stderr for writes). Every other descriptor number --
    // including fds the engine itself holds open (bytecode file, log
    // file, device fds) -- is engine-owned and refused, matching
    // SYS_CLOSE's SC-003 policy.
    enum class GuestFdClass {
        VIRTUAL,       // sandbox vdisk handle (synthetic fds 1000+)
        GUEST_OPENED,  // opened by the guest via SYS_OPEN
        STD_STREAM,    // 0/1/2
        ENGINE_OWNED,  // unknown number or an fd the engine holds itself
    };

    GuestFdClass classify_guest_fd(int fd) const {
        if (is_virtual_fd(fd)) return GuestFdClass::VIRTUAL;
        if (is_vm_fd(fd)) return GuestFdClass::GUEST_OPENED;
        if (fd >= 0 && fd <= 2) return GuestFdClass::STD_STREAM;
        return GuestFdClass::ENGINE_OWNED;
    }

    // Whether the guest may perform a read (write=false) or write
    // (write=true) on a descriptor of the given class. Std streams are
    // directional: stdin only reads, stdout/stderr only write.
    static bool guest_fd_operation_allowed(GuestFdClass cls, int fd, bool write) {
        switch (cls) {
            case GuestFdClass::VIRTUAL:
            case GuestFdClass::GUEST_OPENED:
                return true;
            case GuestFdClass::STD_STREAM:
                return write ? (fd != 0) : (fd == 0);
            case GuestFdClass::ENGINE_OWNED:
                return false;
        }
        return false;
    }

    // SC-005: raw ioctl is gated behind --allow-ioctl in ALL modes (not just
    // sandbox), and the dangerous request family is always denied.
    void set_allow_ioctl(bool v) { allow_ioctl_ = v; }
    bool allow_ioctl() const { return allow_ioctl_; }

    // R1: fork/execve/waitpid pass through to the host, so they are gated
    // in ALL modes (SC-005 pattern, like the ioctl gate) -- not just when
    // the sandbox dispatcher is attached. Default off.
    void set_allow_exec(bool v) { allow_exec_ = v; }
    bool allow_exec() const { return allow_exec_; }

    uint64_t get_executed_instructions() const { return executed_instructions_; }
    void reset_executed_instructions() { executed_instructions_ = 0; }

    // Step budget consumed by the inlined dispatcher's internal loop. The
    // computed-goto dispatcher executes many instructions per call, so
    // execute() arms this budget before dispatching and re-checks
    // max_steps when the dispatcher returns with budget exhausted. 0 =
    // unlimited (debugger single-step paths).
    uint64_t dispatch_step_budget_ = 0;
    uint64_t get_dispatch_step_budget() const { return dispatch_step_budget_; }
    void set_dispatch_step_budget(uint64_t budget) { dispatch_step_budget_ = budget; }
    // Set by the dispatcher when it stopped because the budget ran out
    // (as opposed to program end, !running, or a fault).
    bool dispatch_budget_exhausted_ = false;
    void note_dispatch_budget_exhausted() { dispatch_budget_exhausted_ = true; }
    bool dispatch_budget_exhausted() const { return dispatch_budget_exhausted_; }
    void clear_dispatch_budget_exhausted() { dispatch_budget_exhausted_ = false; }

    // Register synchronization (public for opcode handlers)
    void sync_legacy_registers();

private:
    // CPU operation mode (32-bit or 64-bit)
    CPUMode cpu_mode;

    // Extended 64-bit register array (50 registers total)
    std::vector<uint64_t> registers;

    // Legacy 32-bit register compatibility layer
    std::vector<uint32_t> legacy_registers;

    std::vector<uint8_t> memory;
    int arg_offset; // Offset for arguments
    size_t call_depth = 0; // Track CALL stack depth to prevent overflow
    size_t max_call_depth_override = 0; // Override for testing (0 = use MAX_CALL_DEPTH)
    uint32_t stack_limit_ = DEFAULT_STACK_LIMIT; // Minimum SP threshold for overflow detection
    mutable uint64_t last_accessed_addr = static_cast<uint64_t>(-1);
    uint64_t last_modified_addr = static_cast<uint64_t>(-1);

    // FPU Stack Management
    uint8_t fpu_stack_top = 0;        // Points to the top of the FPU stack (0-7)
    uint16_t fpu_control_word = 0x037F; // Default FPU control word
    uint16_t fpu_status_word = 0x0000;  // FPU status word
    uint16_t fpu_tag_word = 0xFFFF;     // Tag word (all empty initially)

    // Interrupt Controller
    DemiEngine_Interrupts::InterruptController interrupt_controller_;

    // Timer device for periodic interrupts
    std::shared_ptr<vhw::TimerDevice> timer_device_;
    vhw::GfxDevice* gfx_device_ = nullptr;  // not owned; registered in init.cpp
    bool allow_ioctl_ = false;  // SC-005: raw ioctl gate (all modes)
    bool allow_exec_ = false;   // R1: fork/execve/waitpid host passthrough gate (all modes)

    // Heap bump allocator pointer (64-bit; starts after code+stack at 0x10000)
    uint64_t heap_ptr_ = 0x10000;
    // Reserved slack per grown array (data addr -> capacity in elements),
    // R3: geometric growth so interleaved grow-on-null appends stop
    // re-copying on every write. Only arrays that outgrew their initial
    // allocation get an entry; the header at [arr-4] stays the logical
    // length, so all other readers are untouched.
    std::unordered_map<uint32_t, uint32_t> array_capacity_;

    // WIDE prefix latch (cleared by the next memory instruction)
    bool wide_pending_ = false;

    // Exception support state (see the public section for the contract)
    std::vector<LandingPad> landing_pads_;
    uint32_t fault_code_ = 0;

    // Speculative Execution Engine (temporarily disabled)
    // SpeculativeExecution::SpeculativeExecutor speculative_executor;

    std::unordered_set<int> vm_opened_fds_;
    std::unordered_map<int, int> virtual_fds_;  // real fd -> VirtualDisk handle
    bool is_virtual_fd(int fd) const { return virtual_fds_.count(fd) > 0; }

    uint64_t executed_instructions_ = 0;

    uint8_t readPort(uint8_t port);
    void writePort(uint8_t port, uint8_t value);
    std::string readPortString(uint8_t port, uint8_t maxLength = 255);
    void writePortString(uint8_t port, const std::string& str);
};