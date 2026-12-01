# DemiEngine API Reference

This document provides detailed API documentation for all classes, functions, and interfaces in the DemiEngine codebase.

## Table of Contents

- [CPU Class](#cpu-class)
- [Device System](#device-system)
- [Device Manager](#device-manager)
- [Individual Devices](#individual-devices)
- [Debug Interface](#debug-interface)
- [Utility Functions](#utility-functions)
- [Error Handling](#error-handling)

## CPU Class

### `class CPU`

**File**: `src/engine/cpu.hpp`, `src/engine/cpu.cpp`

The core CPU emulation class implementing the DemiEngine 32-bit architecture.

#### Constructor

```cpp
/**
 * @brief Construct a new CPU with specified memory size
 * @param memory_size Size of memory in bytes (0 = default)
 */
CPU(size_t memory_size = 0);
```

#### Core Execution Methods

```cpp
/**
 * @brief Reset CPU to initial state
 * Clears all registers, resets PC to 0, initializes stack pointer
 */
void reset();

/**
 * @brief Execute a single instruction
 * Fetches instruction at PC, decodes and executes it, updates PC
 * @param program The program bytecode
 * @return true if execution should continue, false if halted or error
 */
bool step(const std::vector<uint8_t>& program);

/**
 * @brief Run CPU until HALT instruction or error
 * Continuously calls step() until halted flag is set
 * @param program The program bytecode
 */
void run(const std::vector<uint8_t>& program);

/**
 * @brief Execute program with options
 * @param program The program bytecode
 * @param entry_address Starting address (default 0)
 * @param max_steps Maximum instructions to execute (0 = infinite)
 */
void execute(const std::vector<uint8_t>& program, uint32_t entry_address = 0, size_t max_steps = 0);
```

#### Register Access

```cpp
/**
 * @brief Get 64-bit value of specified register
 * @param reg Register identifier
 * @return 64-bit register value
 */
uint64_t get_register_64(Register reg) const;

/**
 * @brief Set 64-bit value of specified register
 * @param reg Register identifier
 * @param value 64-bit value to store
 */
void set_register_64(Register reg, uint64_t value);

/**
 * @brief Get the 32-bit legacy view of a register (synced from the 64-bit value)
 */
uint32_t get_register(Register reg) const;

/**
 * @brief Set the 32-bit legacy view of a register
 */
void set_register(Register reg, uint32_t value);

/**
 * @brief Get current program counter value
 * @return 32-bit PC address
 */
uint32_t get_pc() const { return pc; }

/**
 * @brief Set program counter to specified address
 * @param address 32-bit target address
 */
void set_pc(uint32_t address) { pc = address; }

/**
 * @brief Get current stack pointer value
 * @return 32-bit SP address
 */
uint32_t get_sp() const { return sp; }

/**
 * @brief Get current frame pointer value
 * @return 32-bit FP address
 */
uint32_t get_fp() const { return fp; }

/**
 * @brief Get current CPU flags
 * @return 32-bit flags register
 */
uint32_t get_flags() const { return flags; }
```

#### Memory Operations

```cpp
/**
 * @brief Read 32-bit value from memory
 * @param addr 32-bit memory address
 * @return 32-bit value at address
 */
uint32_t read_mem32(uint32_t addr) const;

/**
 * @brief Write 32-bit value to memory
 * @param addr 32-bit memory address
 * @param value 32-bit value to write
 */
void write_mem32(uint32_t addr, uint32_t value);

/**
 * @brief Get raw memory buffer
 * @return Reference to memory vector
 */
std::vector<uint8_t>& get_memory();
```

#### I/O Operations

```cpp
/**
 * @brief Read byte from port
 * @param port Port number
 * @return Byte value
 */
uint8_t read_port(uint8_t port);

/**
 * @brief Write byte to port
 * @param port Port number
 * @param value Byte value
 */
void write_port(uint8_t port, uint8_t value);

/**
 * @brief Read string from port
 * @param port Port number
 * @param maxLength Maximum length to read
 * @return String value
 */
std::string read_port_string(uint8_t port, uint8_t maxLength = 255);

/**
 * @brief Write string to port
 * @param port Port number
 * @param str String to write
 */
void write_port_string(uint8_t port, const std::string& str);
```

#### Register Enumeration

```cpp
// See src/engine/cpu_registers.hpp for full list
enum class Register : uint8_t {
    RAX = 0, RCX = 1, RDX = 2, RBX = 3,
    RSP = 4, RBP = 5, RSI = 6, RDI = 7,
    // ... Extended registers R8-R15 ...
    // ... Segment, Control, Debug registers ...
    // ... XMM, FPU registers ...
};
```

## Device System

### `class Device`

**File**: `src/engine/device.hpp`

Abstract base class for all I/O devices, both virtual and real. All I/O is
single-byte and bounded — the interface has no buffer parameters.

#### Pure Virtual Methods

```cpp
namespace vhw {

class Device {
public:
    virtual ~Device() = default;

    // Read a single byte from the device. Always bounded.
    virtual uint8_t read() = 0;

    // Write a value to the device
    virtual void write(uint8_t value) = 0;

    // Get the name of this device
    virtual std::string getName() const = 0;

    // Check if this device is a real hardware device
    virtual bool isRealDevice() const = 0;

    // Reset the device to its initial state
    virtual void reset() = 0;
};

// Virtual-only devices
class VirtualDevice : public Device { /* isRealDevice() -> false */ };

// Real hardware devices add connect/disconnect lifecycle
class RealDevice : public Device {
public:
    virtual bool connect() = 0;
    virtual void disconnect() = 0;
    virtual bool isConnected() const = 0;
};

}
```

There are no word/dword/string variants in the interface; string and
multi-byte transfers are built by devices themselves (for example the
console device implements `INSTR`/`OUTSTR` semantics internally).
## Device Manager

### `class DeviceManager`

**File**: `src/engine/device_manager.hpp`, `src/engine/device_manager.cpp`

Central manager for all devices connected to the virtual computer.

#### Device Registration

```cpp
// Singleton access
static DeviceManager& instance();

/**
 * @brief Register a device at a specific port
 * @param port The port number to register the device at
 * @param device Shared pointer to the device
 * @throws std::runtime_error if a device is already registered at the port
 */
void registerDevice(uint8_t port, std::shared_ptr<Device> device);

/**
 * @brief Unregister a device from a port
 * @param port The port to unregister the device from
 * @return true if a device was unregistered, false if no device was at the port
 */
bool unregisterDevice(uint8_t port);

/**
 * @brief Get a device at a specific port
 * @param port The port to get the device from
 * @return The device at the port, or nullptr if no device is registered
 */
std::shared_ptr<Device> getDevice(uint8_t port) const;
```

#### I/O Operations

```cpp
/**
 * @brief Read a value from a device at a specific port
 * @param port The port to read from
 * @return The value read from the device, or 0 if no device is registered
 */
uint8_t readPort(uint8_t port);

/**
 * @brief Write a value to a device at a specific port
 * @param port The port to write to
 * @param value The value to write
 */
void writePort(uint8_t port, uint8_t value);

/**
 * @brief Write string to device port
 * @param port 8-bit port number
 * @param str String to write
 */
void write_string(uint8_t port, const std::string& str);
```

#### Management

```cpp
/**
 * @brief Update all registered devices
 * Calls update() on each device to allow periodic processing
 */
void update_all();

/**
 * @brief Get map of all registered devices
 * @return Const reference to device map (port -> device)
 */
const std::map<uint8_t, std::unique_ptr<Device>>& get_devices() const;
```

## Individual Devices

### ConsoleDevice

**File**: `src/engine/devices/console_device.hpp`

Text-based console I/O on port 1. `read()` pops one byte from the input
buffer (0 when empty); `write()` prints the byte as a character to stdout.
String input (`INSTR`) and output (`OUTSTR`) are built on the byte interface
by the engine.

```cpp
class ConsoleDevice : public VirtualDevice {
public:
    static constexpr uint8_t DEFAULT_PORT = 0x01;

    uint8_t read() override;             // pop input buffer, 0 if empty
    void write(uint8_t value) override;  // print char to stdout
    std::string getName() const override;
    void reset() override;
    // Buffer management for INSTR: input payload is pushed into the queue
};
```

### FileDevice

**File**: `src/engine/devices/file_device.hpp`

Disk-backed storage on port 4 (`virtual_storage/vhd.dat` by default). Reads
return bytes at the current position (0 past EOF); writes append. The buffer
is flushed back to disk on destruction when dirty. The constructor validates
the path for security before opening.

```cpp
class FileDevice : public VirtualDevice {
public:
    static constexpr uint8_t DEFAULT_PORT = 0x04;

    explicit FileDevice(const std::string& filepath);
    uint8_t read() override;
    void write(uint8_t value) override;
    std::string getName() const override;
};
```

### CounterDevice

**File**: `src/engine/devices/counter_device.hpp`

Cycle-counter device on port 2 for testing and timing. `read()` returns the
current count; `write()` sets it.

```cpp
class CounterDevice : public VirtualDevice {
public:
    uint8_t read() override;
    void write(uint8_t value) override;
    std::string getName() const override;
};
```

### SerialPortDevice

**File**: `src/engine/devices/serial_port_device.hpp`

Real Unix serial-port device (a `RealDevice` subclass with
connect/disconnect lifecycle and path validation).

### RAM disk / Timer

**Files**: `ramdisk_device.hpp` (ports 5/6, 8 KB data + control),
`timer_device.hpp` (port 8, wired to the interrupt controller).

## Debug Interface

A GUI debugger is not part of the current build. The interactive interface is
the step debugger, launched from the CLI:

```bash
./bin/demi-engine-debug -A program.asm -ds
```

Programmatic debugging uses `DebugHandler` and `ErrorHandler` singletons (see
`docs/codebase/modules/debug.md`) plus the per-instruction `print_state`
tracing compiled into the CPU under `DEMI_DEBUG_MODE`.

## Utility Functions

### Hex Program Loading

**File**: `src/main.cpp`

```cpp
/**
 * @brief Load hex program from file into CPU memory
 * @param filename Path to hex program file
 * @param cpu CPU instance to load program into
 * @return true if successful, false on error
 */
bool load_hex_program(const std::string& filename, CPU& cpu);

/**
 * @brief Parse hex string into byte value
 * @param hex_str Two-character hex string (e.g., "FF")
 * @return Byte value (0-255)
 * @throws std::invalid_argument if invalid hex
 */
uint8_t parse_hex_byte(const std::string& hex_str);
```

### Command Line Parsing

CLI flags are registered through an `ArgParser` in `src/main.cpp` and stored
in `Config` (`src/config.hpp`) — an aggregate of `inline static` fields such
as `program_file`, `assembly_file`, `sandbox_enabled`, `allow_read/write/
exec/ioctl`, `vfs_container`, memory size, debug settings, and test/benchmark
options. Run `./bin/demi-engine-debug --help` for the complete, current list.

## Error Handling

### Exception Types

```cpp
// src/engine/cpu.hpp
class CPUException : public std::runtime_error {
public:
    explicit CPUException(const std::string& msg);
    // Raised for invalid opcodes, memory bounds violations, division by
    // zero, stack over/underflow, and unhandled exceptions (THROW).
};
```

Runtime failures are normally reported through `ErrorHandler::instance()`
with structured codes (see `docs/reference/ERROR_CODES.md`) before the
exception propagates.

## Constants

### Memory Layout

```cpp
// src/config.hpp
constexpr size_t DEMI_DEFAULT_MEMORY_SIZE = 1024 * 1024;          // 1 MB default
constexpr size_t DEMI_MAX_MEMORY_SIZE = 4ULL * 1024 * 1024 * 1024; // 4 GB max
```

### CPU Flags

```cpp
// src/engine/cpu_flags.hpp
FLAG_ZERO, FLAG_SIGN, FLAG_CARRY, FLAG_OVERFLOW
// plus auxiliary/parity/interrupt/direction in the extended flag word
```

### Instruction Opcodes

Opcodes live in the `Opcode` enum in `src/assembler/opcodes.hpp`
(256 defined values). Dispatch status per opcode is documented in
`docs/reference/OPCODE_STATUS.md`.

This API reference covers the main public interfaces of the DemiEngine
codebase. When a signature here drifts from the header, trust the header and
update this file.
