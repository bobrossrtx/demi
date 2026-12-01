# Debug and Logging System

**Files:** `src/debug/debug_handler.hpp/cpp`, `src/debug/error_handler.hpp/cpp`, `src/debug/logger.hpp/cpp`, `src/debug/debug_config.hpp/cpp`, `src/debug/hexdumper.hpp`  
**Purpose:** Structured debug logging, error reporting, and the interactive step debugger

## Overview

The debug system has three layers: `DebugHandler` (categorized, leveled debug
output), `ErrorHandler` (structured error codes with runtime context), and the
step-through debugger (`--debug-step`). A GUI debugger was removed from the
project; the step debugger is the supported interactive interface.

## Logging Framework

### DebugHandler Class

```cpp
namespace Logging {
    enum class DebugLevel { TRACE, DETAIL, INFO, IMPORTANT, CRITICAL };
    enum class DebugCategory { CPU_EXECUTION, CPU_REGISTERS, CPU_DISPATCHER,
                               MEM_ACCESS, IO_DEVICE, IO_FILE, /* ... */ };

    class DebugHandler {
    public:
        static DebugHandler& instance();

        void report(DebugCategory category, const std::string& message,
                    DebugLevel level);
        bool debug_enabled() const;
        // level filtering, file sink, etc.
    };
}
```

### Usage Examples

```cpp
using namespace Logging;

DebugHandler::instance().report(
    DebugCategory::CPU_EXECUTION,
    "Starting DemiEngine execution",
    DebugLevel::INFO);

DebugHandler::instance().report(
    DebugCategory::CPU_DISPATCHER,
    fmt::format("Invalid opcode: 0x{:02X}", opcode),
    DebugLevel::CRITICAL);
```

### Log Output Format

```
[INFO] CPU_EXECUTION: Entry address: 0x0
[DETAIL] IO_DEVICE   :  Output to port 1 (Virtual Console): 65
[IMPORTANT] CPU_EXECUTION: Assembly program completed successfully.
```

## Step Debugger

The GUI debugger was removed from the project. The supported interactive
interface is the step debugger:

```bash
./bin/demi-engine-debug -A program.asm -ds
```

At the `debug>` prompt: press Enter to step one instruction, `c` to run to
completion, `r` to print registers, `q` to quit, `h` for help. See
`src/step_debug.cpp`.

## Error Tracking and Debugging

`ErrorHandler` records runtime failures with stable error codes and context:

```cpp
ErrorHandler::instance().report_runtime(
    Logging::ErrorCode::CPU_MEMORY_OUT_OF_BOUNDS,
    fmt::format("Memory write out of bounds at address=0x{:X}", addr),
    get_pc(),
    "Memory bounds violation (write)");
```

Error-code ranges (`0xE0xx` lexer … `0xE9xx` warnings for the language
front end; `0x2xx` CPU runtime) are documented in
[ERROR_CODES.md](../../reference/ERROR_CODES.md).

## Memory Inspection

- `--hexdump` prints assembled bytecode after assembly
- `--memdump` (`-m`) prints a memory dump after execution
- `src/debug/hexdumper.hpp` renders 16-byte-wide hex + ASCII columns

## Debug vs Release Builds

- Debug build (`make`, `bin/demi-engine-debug`): `-DDEMI_DEBUG_MODE
  -DVM_DEBUG_BOUNDS -DVM_DEBUG_LOGGING -DVM_FULL_VALIDATION` — bounds checks
  and debug logging active.
- Release build (`make release`): `-DVM_RELEASE -DVM_NO_BOUNDS_CHECK
  -DVM_NO_DEBUG_LOG` — checks and logging compiled out.
- The embedding C API enforces memory-bounds validation unconditionally,
  regardless of build type.

## Enabling Debug Output

```bash
./bin/demi-engine-debug -A program.asm -d        # debug mode
./bin/demi-engine-debug -A program.asm -dv       # TRACE level
./bin/demi-engine-debug -A program.asm -dl info,critical   # select levels
./bin/demi-engine-debug -A program.asm -f debug.log        # log to file
```

The debug system provides structured, filterable introspection for engine
development, with the step debugger as the interactive front end.
