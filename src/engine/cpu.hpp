#pragma once
#include <vector>
#include <memory>
#include <cstdint>
#include <string>
#include <stdexcept>
#include <unordered_set>

#include "../config.hpp"
#include "../debug/debug_handler.hpp"
#include "cpu_registers.hpp"  // New extended register architecture
#include "device_manager.hpp"
#include "branch_prediction.hpp"  // Branch prediction support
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

enum class Opcode : uint8_t {
    NOP = 0x00,         // No operation
    LOAD_IMM = 0x01,    // Load immediate value into reg
    ADD = 0x02,         // Add reg1, reg2
    SUB = 0x03,         // Subtract reg1, reg2
    MOV = 0x04,         // Move reg1, reg2 (reg1 = reg2)
    JMP = 0x05,         // Jump to address
    LOAD = 0x06,        // Load value from memory to reg
    STORE = 0x07,       // Store value from reg to memory

    PUSH = 0x08,        // Push reg onto stack
    POP = 0x09,         // Pop value from stack to reg
    CMP = 0x0A,         // Compare reg1, reg2

    JZ  = 0x0B,         // Jump if zero flag set
    JNZ = 0x0C,         // Jump if zero flag not set
    JS  = 0x0D,         // Jump if sign flag set
    JNS = 0x0E,         // Jump if sign flag not set
    JC  = 0x0F,         // Jump if carry flag set
    JNC = 0x22,         // Jump if carry flag not set
    JO  = 0x23,         // Jump if overflow flag set
    JNO = 0x24,         // Jump if overflow flag not set
    JG  = 0x25,         // Jump if greater (signed)
    JL  = 0x26,         // Jump if less (signed)
    JGE = 0x27,         // Jump if greater or equal (signed)
    JLE = 0x28,         // Jump if less or equal (signed)
    MOD = 0x29,         // Modulo (remainder) reg1, reg2
    CPUID = 0x2A, RDTSC = 0x2B, SYSCALL = 0x2C, SYSENTER = 0x2D, ENTER = 0x2E, REP = 0x2F,

    MUL = 0x10,         // Multiply reg1, reg2
    DIV = 0x11,         // Divide reg1, reg2
    INC = 0x12,         // Increment reg
    DEC = 0x13,         // Decrement reg
    AND = 0x14,         // Bitwise AND reg1, reg2
    OR  = 0x15,         // Bitwise OR reg1, reg2
    XOR = 0x16,         // Bitwise XOR reg1, reg2
    NOT = 0x17,         // Bitwise NOT reg
    SHL = 0x18,         // Shift Left reg, imm
    SHR = 0x19,         // Shift Right reg, imm
    CALL = 0x1A,        // Call subroutine
    RET  = 0x1B,        // Return from subroutine
    PUSH_ARG = 0x1C,    // Push argument onto stack
    POP_ARG  = 0x1D,    // Pop argument from stack
    PUSH_FLAG = 0x1E,   // Push flags onto stack
    POP_FLAG  = 0x1F,   // Pop flags from stack

    LEA = 0x20,         // Load Effective Address - load address into register
    SWAP = 0x21,        // Swap - swap values between register and memory

    IN = 0x30,          // Input from port/device to register
    OUT = 0x31,         // Output from register to port/device
    INB = 0x32,         // Input byte from port/device to register
    OUTB = 0x33,        // Output byte from register to port/device
    INW = 0x34,         // Input word from port/device to register
    OUTW = 0x35,        // Output word from register to port/device
    INL = 0x36,         // Input long from port/device to register
    OUTL = 0x37,        // Output long from register to port/device
    INSTR = 0x38,       // Input instruction from port/device to register
    OUTSTR = 0x39,      // Output string from register to port/device
    CMOVO = 0x3A, CMOVNO = 0x3B, CMOVC = 0x3C, CMOVNC = 0x3D, CMOVZ = 0x3E, CMOVNZ = 0x3F,

    DB = 0x40,          // Define byte
    ADC = 0x44, SBB = 0x45, IMUL = 0x46, IDIV = 0x47, SAL = 0x48, SAR = 0x49,
    CLC = 0x4A, STC = 0x4B, CMC = 0x4C, CLD = 0x4D, STD = 0x4E, LAHF = 0x4F,
    LOADR = 0x41,       // Load value from memory to reg (indirect addressing - addr in register)
    DEBUG = 0x42,       // Debug directive (print, break, dump, etc.)
    STORER = 0x43,      // Store value from reg to memory (indirect addressing - addr in register)

    // Extended 64-bit Register Operations (0x50-0x6F range)
    ADD64 = 0x50,       // 64-bit Add reg1, reg2
    SUB64 = 0x51,       // 64-bit Subtract reg1, reg2
    MOV64 = 0x52,       // 64-bit Move reg1, reg2 (reg1 = reg2)
    LOAD_IMM64 = 0x53,  // Load 64-bit immediate value into reg
    MUL64 = 0x54,       // 64-bit Multiply reg1, reg2
    DIV64 = 0x55,       // 64-bit Divide reg1, reg2
    AND64 = 0x56,       // 64-bit Bitwise AND reg1, reg2
    OR64 = 0x57,        // 64-bit Bitwise OR reg1, reg2
    XOR64 = 0x58,       // 64-bit Bitwise XOR reg1, reg2
    NOT64 = 0x59,       // 64-bit Bitwise NOT reg
    SHL64 = 0x5A,       // 64-bit Shift Left reg, imm
    SHR64 = 0x5B,       // 64-bit Shift Right reg, imm
    CMP64 = 0x5C,       // 64-bit Compare reg1, reg2
    INC64 = 0x5D,       // 64-bit Increment reg
    DEC64 = 0x5E,       // 64-bit Decrement reg
    MOD64 = 0x5F,       // 64-bit Modulo (remainder) reg1, reg2

    // Extended Register Set Operations (0x60-0x6F range)
    MOVEX = 0x60,       // Move between extended registers (R8-R15)
    ADDEX = 0x61,       // Add with extended registers
    SUBEX = 0x62,       // Subtract with extended registers
    MULEX = 0x63,       // Multiply with extended registers
    DIVEX = 0x64,       // Divide with extended registers
    CMPEX = 0x65,       // Compare with extended registers
    LOADEX = 0x66,      // Load from memory to extended register
    STOREX = 0x67,      // Store from extended register to memory
    PUSHEX = 0x68,      // Push extended register onto stack
    POPEX = 0x69,       // Pop from stack to extended register
    CMOVS = 0x6A, CMOVNS = 0x6B, CMOVG = 0x6C, CMOVGE = 0x6D, CMOVL = 0x6E, CMOVLE = 0x6F,

    // CPU Mode Control Operations (0x70-0x7F range)
    MODE32 = 0x70,      // Switch to 32-bit mode
    MODE64 = 0x71,      // Switch to 64-bit mode
    MODECMP = 0x72,     // Compare current mode with operand
    MODEFLAG = 0x73,    // Set mode flag in RFLAGS register
    SAHF = 0x74, CBW = 0x75, CWDE = 0x76, CWD = 0x77, CDQ = 0x78, ROL = 0x79, ROR = 0x7A, LOOP = 0x7B, LOOPE = 0x7C, LOOPNE = 0x7D, RCL = 0x7E, RCR = 0x7F,

    // SIMD Operations (0x80-0x9F range)
    MOVAPS = 0x80,      // Move Aligned Packed Single
    MOVUPS = 0x81,      // Move Unaligned Packed Single
    ADDPS = 0x82,       // Add Packed Single
    SUBPS = 0x83,       // Subtract Packed Single
    MULPS = 0x84,       // Multiply Packed Single
    DIVPS = 0x85,       // Divide Packed Single
    SQRTPS = 0x86,      // Square Root Packed Single
    MAXPS = 0x87,       // Maximum Packed Single
    MINPS = 0x88,       // Minimum Packed Single
    ANDPS = 0x89,       // Bitwise AND Packed Single
    ORPS = 0x8A,        // Bitwise OR Packed Single
    XORPS = 0x8B,       // Bitwise XOR Packed Single
    CMPPS = 0x8C,       // Compare Packed Single

    // Packed Double Operations
    MOVAPD = 0x8D,      // Move Aligned Packed Double
    MOVUPD = 0x8E,      // Move Unaligned Packed Double
    ADDPD = 0x8F,       // Add Packed Double
    SUBPD = 0x90,       // Subtract Packed Double
    MULPD = 0x91,       // Multiply Packed Double
    DIVPD = 0x92,       // Divide Packed Double
    SQRTPD = 0x93,      // Square Root Packed Double
    MAXPD = 0x94,       // Maximum Packed Double
    MINPD = 0x95,       // Minimum Packed Double
    ANDPD = 0x96,       // Bitwise AND Packed Double
    ORPD = 0x97,        // Bitwise OR Packed Double
    XORPD = 0x98,       // Bitwise XOR Packed Double
    CMPPD = 0x99,       // Compare Packed Double
    MOVSB = 0x9A, MOVSW = 0x9B, MOVSD = 0x9C, STOSB = 0x9D, STOSW = 0x9E, STOSD = 0x9F,

    // FPU Operations (0xA0-0xBF range)
    FLD = 0xA0,         // Load floating point value
    FST = 0xA1,         // Store floating point value
    FSTP = 0xA2,        // Store floating point value and pop
    FILD = 0xA3,        // Load integer as floating point
    FIST = 0xA4,        // Store floating point as integer
    FISTP = 0xA5,       // Store floating point as integer and pop
    FADD = 0xA6,        // Floating point add
    FSUB = 0xA7,        // Floating point subtract
    FMUL = 0xA8,        // Floating point multiply
    FDIV = 0xA9,        // Floating point divide
    FSIN = 0xAA,        // Floating point sine
    FCOS = 0xAB,        // Floating point cosine
    FTAN = 0xAC,        // Floating point tangent
    FSQRT = 0xAD,       // Floating point square root
    FABS = 0xAE,        // Floating point absolute value
    FCHS = 0xAF,        // Floating point change sign

    // FPU Control Operations
    FINIT = 0xB0,       // Initialize FPU
    FCLEX = 0xB1,       // Clear exceptions
    FSTCW = 0xB2,       // Store control word
    FLDCW = 0xB3,       // Load control word
    FSTSW = 0xB4,       // Store status word
    FCOMPP = 0xB5,      // Compare and pop twice
    FUCOMPP = 0xB6,     // Unordered compare and pop twice
    LODSB = 0xB7, LODSW = 0xB8, LODSD = 0xB9, BT = 0xBA, BTS = 0xBB, BTR = 0xBC, BTC = 0xBD, CMPXCHG = 0xBE, XADD = 0xBF,

    // AVX Operations (0xC0-0xDF range)
    VADDPS = 0xC0,      // AVX Add Packed Single
    VSUBPS = 0xC1,      // AVX Subtract Packed Single
    VMULPS = 0xC2,      // AVX Multiply Packed Single
    VDIVPS = 0xC3,      // AVX Divide Packed Single
    VSQRTPS = 0xC4,     // AVX Square Root Packed Single
    VMAXPS = 0xC5,      // AVX Maximum Packed Single
    VMINPS = 0xC6,      // AVX Minimum Packed Single
    VANDPS = 0xC7,      // AVX Bitwise AND Packed Single
    VORPS = 0xC8,       // AVX Bitwise OR Packed Single
    VXORPS = 0xC9,      // AVX Bitwise XOR Packed Single

    // AVX Packed Double Operations
    VADDPD = 0xCA,      // AVX Add Packed Double
    VSUBPD = 0xCB,      // AVX Subtract Packed Double
    VMULPD = 0xCC,      // AVX Multiply Packed Double
    INT = 0xCD,         // Software interrupt (syscall)
    VDIVPD = 0xCE,      // AVX Divide Packed Double (moved from 0xCD)
    IRET = 0xCF,        // Interrupt return
    VMINPD = 0xD0,      // AVX Minimum Packed Double
    VANDPD = 0xD1,      // AVX Bitwise AND Packed Double
    VORPD = 0xD2,       // AVX Bitwise OR Packed Double
    VXORPD = 0xD3,      // AVX Bitwise XOR Packed Double
    VMAXPD = 0xDC,      // AVX Maximum Packed Double
    VSQRTPD = 0xDD,     // AVX Square Root Packed Double

    // SIMD Vector Operations (0xD4-0xDB range)
    VADD = 0xD4,        // Vector Add (R0-R3 + R4-R7 → R0-R3)
    VMUL = 0xD5,        // Vector Multiply (R0-R3 * R4-R7 → R0-R3)  
    VDOT = 0xD6,        // Vector Dot Product (R0-R3 • R4-R7 → R0)
    VMAX = 0xD7,        // Vector Maximum (max(R0-R3) → R0)
    VBROADCAST = 0xD8,  // Vector Broadcast (R0 → R4-R7)
    VCMPGT = 0xD9,      // Vector Compare Greater Than (R0-R3 > R4-R7 → R0-R3)
    PACKB = 0xDA,       // Pack Bytes (R0-R3 → R4 as 32-bit)
    UNPACKB = 0xDB,     // Unpack Bytes (R4 → R0-R3)

    // Native image support (0xDE-0xDF — free slots; no-ops on the VM)
    LEA_RODATA = 0xDE,  // reg ← address of rodata blob at imm32 (native only; VM: reg=0)
    WIDE = 0xDF,        // Prefix: next LOAD/STORE/SWAP accesses a 4-byte LE dword

    // MMX Operations (0xE0-0xEF range)
    MOVQ = 0xE0,        // Move Quadword
    PADDB = 0xE1,       // Add Packed Bytes
    PADDW = 0xE2,       // Add Packed Words
    PADDD = 0xE3,       // Add Packed Doublewords
    PSUBB = 0xE4,       // Subtract Packed Bytes
    PSUBW = 0xE5,       // Subtract Packed Words
    PSUBD = 0xE6,       // Subtract Packed Doublewords
    PCMPEQB = 0xE7,     // Compare Packed Bytes for Equality
    PCMPEQW = 0xE8,     // Compare Packed Words for Equality
    PCMPEQD = 0xE9,     // Compare Packed Doublewords for Equality
    EMMS = 0xEA,        // Empty MMX State

    // Interrupt control
    CLI = 0xFA,         // Clear interrupt flag
    STI = 0xFB,         // Set interrupt flag

    SETZ = 0xEB, SETNZ = 0xEC, SETC = 0xED, SETNC = 0xEE, SETO = 0xEF, SETNO = 0xF0, SETS = 0xF1, SETNS = 0xF2, SETG = 0xF3, SETGE = 0xF4, SETL = 0xF5, SETLE = 0xF6, XCHG = 0xF7, BSWAP = 0xF8, MOVSX = 0xF9, MOVZX = 0xFC, CMOVA = 0xFD, CMOVBE = 0xFE,
    HALT = 0xFF         // Halt execution
};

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

    // ── Addressing model ─────────────────────────────────────────────
    // All VM memory addresses are 64-bit (uint64_t) end to end. The memory
    // map for a program with size N bytes:
    //   [0 .. code_end)        bytecode + data, entry at address 0
    //   [0x10000 .. heap_top)  heap (bump allocator; SYS_ALLOC, arrays,
    //                          struct literals). Heap base stays 0x10000.
    //   [N-4 .. N)             stack top — RSP/RBP start at N and grow down.
    // Addresses come from bytecode operands (read_address_from_program,
    // 4 or 8 bytes per CPU mode) or registers; both are 64-bit. The only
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

    // Branch Prediction Support
    BranchPrediction::BranchPredictor& get_branch_predictor() { return branch_predictor; }
    const BranchPrediction::BranchPredictor& get_branch_predictor() const { return branch_predictor; }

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

    // SC-005: raw ioctl is gated behind --allow-ioctl in ALL modes (not just
    // sandbox), and the dangerous request family is always denied.
    void set_allow_ioctl(bool v) { allow_ioctl_ = v; }
    bool allow_ioctl() const { return allow_ioctl_; }

    uint64_t get_executed_instructions() const { return executed_instructions_; }
    void reset_executed_instructions() { executed_instructions_ = 0; }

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

    // Branch Prediction Unit
    BranchPrediction::BranchPredictor branch_predictor;

    // Interrupt Controller
    DemiEngine_Interrupts::InterruptController interrupt_controller_;

    // Timer device for periodic interrupts
    std::shared_ptr<vhw::TimerDevice> timer_device_;
    vhw::GfxDevice* gfx_device_ = nullptr;  // not owned; registered in init.cpp
    bool allow_ioctl_ = false;  // SC-005: raw ioctl gate (all modes)

    // Heap bump allocator pointer (64-bit; starts after code+stack at 0x10000)
    uint64_t heap_ptr_ = 0x10000;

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