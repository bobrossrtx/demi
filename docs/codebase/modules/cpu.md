# CPU Core System

**File:** `src/engine/cpu.hpp` and `src/engine/cpu.cpp`  
**Purpose:** Virtual CPU implementation with full instruction set architecture

## Overview

The CPU system provides a complete virtual processor with support for both 32-bit and 64-bit operations, comprehensive register architecture, and advanced debugging capabilities.

## Architecture

### CPU Modes

```cpp
enum class CPUMode : uint8_t {
    MODE_32BIT = 0,     // Legacy 32-bit compatibility mode
    MODE_64BIT = 1      // Extended 64-bit operations mode
};
```

### Register System

- **Standard Registers:** R0-R7, aliased to x86 names (R0=EAX/RAX, R1=ECX/RCX,
  R2=EDX/RDX, R3=EBX/RBX, R4=RSP, R5=RBP, R6=ESI, R7=EDI)
- **Extended Registers:** R8-R49 (additional computational registers)
- **XMM Registers:** XMM0-XMM15, stored as low/high 64-bit pairs (enum 50-81)
- **FPU Stack:** ST0-ST7 (enum 82-97)
- **Special Registers:** Stack Pointer (SP), Program Counter (PC),
  Flags Register (FLAGS)

The full enum (`Register::REGISTER_COUNT` in `src/engine/cpu_registers.hpp`)
defines 138 registers. Registers hold 64-bit values; 32-bit legacy views are
kept in sync (`sync_legacy_registers`).

### Flags Architecture

```cpp
struct CPUFlags {
    bool zero = false;        // Z flag - result was zero
    bool carry = false;       // C flag - arithmetic carry occurred
    bool overflow = false;    // O flag - arithmetic overflow
    bool sign = false;        // S flag - result was negative
    bool parity = false;      // P flag - result has even parity
    bool auxiliary = false;   // A flag - auxiliary carry for BCD
    bool interrupt = false;   // I flag - interrupt enable
    bool direction = false;   // D flag - string operation direction
};
```

## Instruction Set

### Arithmetic Operations

- `ADD`, `SUB`, `MUL`, `DIV` - Basic arithmetic
- `INC`, `DEC` - Increment/decrement operations
- `ADD64`, `SUB64`, `MUL64`, `DIV64` - 64-bit arithmetic

### Logic Operations

- `AND`, `OR`, `XOR`, `NOT` - Bitwise logic
- `SHL`, `SHR` - Bit shifting operations

### Memory Operations

- `LOAD_IMM` - Load immediate values
- `MOV` - Register-to-register transfers
- `LOAD`, `STORE` - Memory access operations
- `LEA` - Load effective address

### Control Flow

- `JMP` - Unconditional jump
- `JZ`, `JNZ` - Zero flag conditional jumps
- `JG`, `JL`, `JGE`, `JLE` - Comparison-based jumps
- `JS`, `JNS` - Sign flag jumps
- `JC`, `JNC` - Carry flag jumps
- `JO`, `JNO` - Overflow flag jumps

### Stack Operations

- `PUSH`, `POP` - Stack manipulation
- `PUSHF`, `POPF` - Flags register stack operations

### I/O Operations

- `IN`, `OUT` - Device communication
- Supports multiple device types via device manager

### System Operations

- `CMP` - Compare operations (sets flags)
- `NOP` - No operation
- `HALT` - Terminate execution
- `SWAP` - Register exchange operations

## Key Classes

### CPU Class

The real class lives in `src/engine/cpu.hpp` (1,000+ lines); the excerpt below
shows the shape, not the full interface:

```cpp
class CPU {
public:
    explicit CPU(size_t memory_size = 0);

    // Core execution
    void run(const std::vector<uint8_t>& program);
    void execute(const std::vector<uint8_t>& program, uint32_t entry = 0,
                 size_t max_steps = 0);
    bool is_running() const;
    void halt();

    // Register access (64-bit values; 32-bit legacy views synced)
    uint64_t get_register_64(Register reg) const;
    void set_register_64(Register reg, uint64_t value);
    uint32_t get_register(Register reg) const;
    void set_register(Register reg, uint32_t value);

    // Memory
    std::vector<uint8_t>& get_memory();
    bool validate_memory_write(uint64_t addr, size_t size) const;

    // Devices / sandbox / syscalls
    void set_sandbox_environment(SyscallDispatcher*, VirtualFileSystem*);
    // ... plus interrupt controller, fusion engine, syscall and hook wiring

private:
    std::vector<RegisterValue> registers_;   // REGISTER_COUNT (138) entries
    std::vector<uint8_t> memory;
    // pc/sp/fp, flags, interrupt controller, syscall/vfs state, ...
};
```

Memory is 1 MB by default (`DEMI_DEFAULT_MEMORY_SIZE`), expandable to 4 GB
(`DEMI_MAX_MEMORY_SIZE`) via `--memory` or the `.memory` directive.

## Memory Architecture

- **Total Memory:** 1 MB default (0x00000 - 0xFFFFF), up to 4 GB via `--memory`
- **Stack:** Grows downward from high memory
- **Heap:** VM heap starts at 0x10000 (used by the Demi language runtime)
- **Program:** Loaded starting at address 0x00000
- **Device I/O:** Port-mapped via the device manager (not memory-mapped)

## Instruction Encoding

### Standard Format

```
[OPCODE][REG1][REG2][IMMEDIATE/ADDRESS]
```

### Size Variants

- **1-byte immediate:** `LOAD_IMM R0, 42`
- **4-byte address:** `JMP 0x1000`
- **Register-only:** `ADD R0, R1`

## Error Handling

### Exception Types

- **Invalid Opcode:** Unknown instruction encountered
- **Register Out of Bounds:** Invalid register access
- **Memory Violation:** Address beyond memory limits
- **Division by Zero:** Arithmetic exceptions
- **Stack Overflow/Underflow:** Stack boundary violations

### Recovery Mechanisms

- Graceful halt on critical errors
- Detailed error logging with context
- State preservation for debugging

## Device Integration

The CPU integrates with the device manager to provide:

- **Console I/O:** Device ID 1 for text output
- **Future Expansion:** Graphics, storage, network devices
- **Memory-Mapped I/O:** Unified address space

## Extended Features

### 64-bit Mode Support

- Extended arithmetic operations
- Larger immediate values
- Enhanced addressing modes

### Debug Integration

- Real-time state monitoring (`print_state` per instruction in debug mode)
- Interactive step debugger (`--debug-step`)
- Instruction tracing (`--debug-verbose` / `--debug-level trace`)

### Performance Features

- Optimized instruction decode
- Efficient memory access patterns
- Minimal overhead execution

## Usage Examples

### Basic Execution

```cpp
CPU cpu(1024 * 1024);   // 1 MB

std::vector<uint8_t> program = {
    0x01, 0x00, 42, 0, 0, 0,  // LOAD_IMM R0, 42 (6-byte encoding)
    0xFF                      // HALT
};

cpu.run(program);
```

### State Inspection

```cpp
// Check register values
uint32_t value = cpu.get_register(Register::R0);

// Examine memory
uint8_t byte = cpu.get_memory()[0x100];
```

The CPU system forms the computational heart of DemiEngine, providing a full-featured virtual processor suitable for educational use, embedded simulation, and assembly language learning.
