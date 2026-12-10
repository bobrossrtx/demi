# DemiEngine Usage Documentation

This section provides user guides for programming the DemiEngine virtual computer. Learn how to write programs, use the instruction set, and interact with devices.

## Table of Contents

- [Getting Started](#getting-started)
- [Hex Programming](#hex-programming)
  - [Program Format](#program-format)
  - [Writing Your First Program](#writing-your-first-program)
  - [Comments and Documentation](#comments-and-documentation)
- [Instruction Set Reference](#instruction-set-reference)
- [Device Programming](#device-programming)
- [Debugging and Testing](#debugging-and-testing)
- [Advanced Topics](#advanced-topics)
- [Assembly Language](#assembly-language)
- [DASM Cross-Assembler](DASM.md) - x86/x64 native output

## Getting Started

### Installation and Setup

1. **Build DemiEngine**:

   ```bash
   make
   ```

2. **Test the installation** (assembler mode, runs `tests/` programs):

   ```bash
   ./bin/demi-engine-debug -A examples/x64/syscalls/hello_world.asm
   ```

3. **Run a hex program** (hex files require the `-H` flag):

   ```bash
   ./bin/demi-engine-debug -H program.hex
   ```

4. **Enable debug output**:

   ```bash
   ./bin/demi-engine-debug -A program.asm -d
   ```

The default `make` target builds `bin/demi-engine-debug` (debug build). Build profiles: `make debug` (same), `make release` (produces `bin/demi-engine-release`), `make profile`, `make sanitize`.

### Command-Line Options

```
demi-engine Usage: demi-engine [options]

General Options:
  --help                -h      Shows help information
  --version             -V      Shows version information
  --verbose             -v      Verbose: informational messages + diagnostic excerpts/notes (repeat -vv, -vvv for more)
  -vv                           Verbose diagnostics: source excerpts, notes, suggestions
  -vvv                          More verbose: adds info-level diagnostics
  -vvvv                         Maximum verbosity: adds internal detail (offsets, tables)

Execution Options:
  --hex                 -H      Path to hex file (hex bytes, space or newline separated)
  --assembly            -A      Assembly mode: assemble and run .asm file
  --assembly-output     -ao     Output assembled bytecode to file (default: out.hex)
  --hex-out             -hxo    Output assembled bytecode to file as formatted hex bytes
  --compile             -o      Compile program into a standalone executable
  --assembly-target             Set assembler output target (demi-bytecode, x86-elf32, x86-elf64)
  --debug-info          -g      Include DWARF debug info in compiled binaries
  --listing             -l      Generate assembly listing file (.lst)
  -W                    -w      Enable assembler warnings (default: on)
  --Werror                      Treat warnings as errors
  --shared                      Generate shared library (.so) instead of executable
  --interactive         -i      Start interactive REPL (unavailable in v0.1.0)
  --entry-point         -e      Specify entry point symbol (default: _start)
  --architecture        -arch   Set CPU architecture (x86, x64, auto)
  --max-steps                   Set instruction budget for execution (0 = unlimited; default: 1000000000)
  -x86                          Force x86 (32-bit) mode
  -x64                          Force x64 (64-bit mode; also the default -- the VM runs
                                64-bit unless -x86 is given, or a DBC1 container flags
                                its payload 32-bit)

Debugging Options:
  --debug               -d      Enable debug mode
  --debug-level         -dl     Set debug level (trace, detail, info, important, critical, all).
                                Supports comma-separated values.
  --debug-verbose       -dv     Enable debug with verbose output (TRACE level)
  --debug-quiet         -dq     Enable debug with minimal output (IMPORTANT level)
  --hexdump                     Enable bytecode hex dump output after assembly
  --extended-registers  -er     Show extended register output (50 registers)
  --debug-file          -f      Debug file path
  --memdump             -m      Print memory dump after execution
  --debug-step          -ds     Run with step-through debugger

Testing Options:
  --test                -t      Run built-in unit tests, or test specific files if paths provided
  --unit-test           -ut     Run built-in unit tests only, specific test by name, or test file
  --assembly-test       -at     Run in-assembly tests only (supports files and folders)
  --assembly-test-quiet -atq    Run in-assembly tests in quiet mode (supports files and folders)
  --test-filter                 Filter test output (all|fails|success)
  --test-debug          -td     Enable verbose test debugging output
  --test-select         -ts     Run specific test(s) by name (comma-separated)
  --assembly-test-debug -atd    Enable verbose assembly test debugging output

Sandbox Options:
  --sandbox                     Enable sandbox mode (restricts file I/O, exec, network)
  --allow-read                  Allow host file reads when sandbox is enabled
  --allow-write                 Allow host file writes when sandbox is enabled
  --allow-exec                  Allow fork+execve when sandbox is enabled
  --allow-ioctl                 Allow raw ioctl in sandbox mode
  --vfs-container               Path to VFS container file (default: /tmp/demi_sandbox.vfs)

Benchmark Options:
  --benchmark           -b      Run benchmarks (optionally specific files/folders; default: benchmarks/)
  --benchmark-dem       -bd     Benchmark .dem programs (optionally specific files/folders; default: benchmarks/demi/)
  --benchmark-iterations        Timed iterations per benchmark (default 10)
  --benchmark-warmup            Untimed warmup iterations per benchmark (default 3)
  --benchmark-delay             Delay between benchmark tests in ms (default 1.0)
  --benchmark-measure           Measure mode: time|instructions (default time)
  --benchmark-filter            Only run benchmarks whose name contains this substring
  --benchmark-max               Maximum benchmarks to run in one invocation (default 50)
  --benchmark-compile           With -bd: also measure the compile pipeline per .dem benchmark

Examples:
  demi-engine -H program.hex                    # Run hex program
  demi-engine -A program.asm                    # Assemble and run .asm file
  demi-engine -t                                # Run built-in unit tests
  demi-engine -at tests/arithmetic.test.asm     # Run one assembly test file
  demi-engine -at tests/                        # Run all tests in a folder
  demi-engine -A program.asm --assembly-target x86-elf32 -o program.o   # Native x86-32 object
  demi-engine -A program.dem -o program         # Compile a .dem program to a native executable

  # Sandbox examples
  demi-engine --sandbox -A untrusted.asm            # Run in VFS jail
  demi-engine --sandbox --allow-write -A tool.asm   # + real file writes
  demi-engine --sandbox --allow-exec -A build.asm   # + process execution
  demi-engine --sandbox --allow-read --allow-write --allow-exec -A app.asm  # full access
```

## Hex Programming

DemiEngine programs are written in hexadecimal format with support for comments and labels. This section teaches you how to write effective hex programs.

### Program Format

Hex programs consist of:

- **Hexadecimal bytes**: The actual machine code
- **Comments**: Documentation starting with `#`
- **Whitespace**: Spaces and newlines for formatting

#### Basic Structure

```hex
# Program: Hello World
# Author: Your Name
# Description: Prints "Hello, World!" to console

# Load string address into R0 (string starts at address 0x0A,
# after the 10 bytes of instructions below)
01 00 0A 00 00 00    # LOAD_IMM R0, 0x0A

# Print string to console (encoding: opcode, register, port)
39 00 01            # OUTSTR R0, port 1

# Halt program
FF                  # HALT

# Data section (at address 0x0A)
48 65 6C 6C 6F 2C 20 57 6F 72 6C 64 21 00  # "Hello, World!\0"
```

### Writing Your First Program

Let's create a simple program that adds two numbers:

```hex
# Program: Simple Addition
# Adds 5 + 3 and stores result in R2

# Load first number (5) into R0
01 00 05 00 00 00    # LOAD_IMM R0, 5

# Load second number (3) into R1
01 01 03 00 00 00    # LOAD_IMM R1, 3

# Add R0 and R1, store in R2
02 02 00            # ADD R2, R0

# Add R1 to R2 (R2 = R0 + R1)
02 02 01            # ADD R2, R1

# Halt
FF                  # HALT
```

### Program Layout Guidelines

1. **Header Comments**: Always include program description, author, and purpose
2. **Section Organization**: Separate code and data clearly
3. **Instruction Comments**: Document complex operations
4. **Data Alignment**: Place data at known addresses for easy access

#### Recommended Memory Layout

```hex
# Code section starts at 0x0000
01 00 20 00 00 00    # LOAD_IMM R0, 0x20  (data address)
...
FF                  # HALT

# Data section starts at 0x20
48 65 6C 6C 6F 00    # "Hello\0"
```

### Comments and Documentation

Good commenting makes programs maintainable and educational:

```hex
# =================================
# Program: Stack Example
# Demonstrates push/pop operations
# =================================

# Initialize stack with values
01 00 0A 00 00 00    # LOAD_IMM R0, 10    ; First value
08 00               # PUSH R0             ; Push to stack

01 00 14 00 00 00    # LOAD_IMM R0, 20    ; Second value
08 00               # PUSH R0             ; Push to stack

# Pop values back
09 01               # POP R1              ; R1 = 20
09 02               # POP R2              ; R2 = 10

FF                  # HALT
```

#### Comment Styles

- `#` for line comments
- `;` for inline comments (after instruction)
- `# ===` for section dividers
- Indentation for code structure

## Instruction Set Reference

This section provides detailed information about each instruction in the DemiEngine architecture.

### Instruction Format

Instructions use variable-length encoding:

```
Single Byte:    [OPCODE]
Two Bytes:      [OPCODE] [REG/IMM]
Multi-Byte:     [OPCODE] [REG] [32-BIT-IMM]
```

### Register Encoding

Registers are encoded as single bytes:

- `0x00` = R0, `0x01` = R1, ..., `0x07` = R7 in legacy instructions
- x86-style names are aliases: R0 = EAX/RAX, R1 = ECX/RCX, R2 = EDX/RDX,
  R3 = EBX/RBX, R4 = RSP, R5 = RBP, R6 = ESI, R7 = EDI
- The full CPU has 138 registers; extended registers are accessed through the
  extended-register opcodes (MOVEX, ADDEX, LOADEX, ...) and x87/SSE opcodes

### Basic Operations

#### NOP (0x00)

**Format**: `00`
**Purpose**: No operation, consumes one CPU cycle
**Example**:

```hex
00    # NOP - do nothing
```

#### HALT (0xFF)

**Format**: `FF`
**Purpose**: Stop program execution
**Example**:

```hex
FF    # HALT - end program
```

#### LOAD_IMM (0x01)

**Format**: `01 <reg> <32-bit-value>`
**Purpose**: Load immediate 32-bit value into register
**Example**:

```hex
01 00 2A 00 00 00    # LOAD_IMM R0, 42
01 02 FF FF FF FF    # LOAD_IMM R2, 0xFFFFFFFF
```

#### MOV (0x04)

**Format**: `04 <dst_reg> <src_reg>`
**Purpose**: Copy value from source to destination register
**Example**:

```hex
04 01 00    # MOV R1, R0  (R1 = R0)
```

### Arithmetic Operations

#### ADD (0x02)

**Format**: `02 <dst_reg> <src_reg>`
**Purpose**: Add src_reg to dst_reg, store in dst_reg
**Flags**: Updates zero and sign flags
**Example**:

```hex
02 00 01    # ADD R0, R1  (R0 = R0 + R1)
```

#### SUB (0x03)

**Format**: `03 <dst_reg> <src_reg>`
**Purpose**: Subtract src_reg from dst_reg, store in dst_reg
**Flags**: Updates zero and sign flags
**Example**:

```hex
03 02 03    # SUB R2, R3  (R2 = R2 - R3)
```

#### MUL (0x10)

**Format**: `10 <dst_reg> <src_reg>`
**Purpose**: Multiply dst_reg by src_reg, store in dst_reg
**Example**:

```hex
10 00 01    # MUL R0, R1  (R0 = R0 * R1)
```

#### DIV (0x11)

**Format**: `11 <dst_reg> <src_reg>`
**Purpose**: Divide dst_reg by src_reg, store in dst_reg
**Note**: Division by zero halts program with error
**Example**:

```hex
11 05 06    # DIV R5, R6
```

#### INC (0x12)

**Format**: `12 <reg>`
**Purpose**: Increment register by 1
**Example**:

```hex
12 00    # INC R0
```

#### DEC (0x13)

**Format**: `13 <reg>`
**Purpose**: Decrement register by 1
**Example**:

```hex
13 07    # DEC R7
```

### Memory Operations

#### LOAD (0x06)

**Format**: `06 <dst_reg> <addr32>`
**Purpose**: Load one byte from memory at the 32-bit address into dst_reg (zero-extended)
**Example**:

```hex
06 01 10 00 00 00    # LOAD R1, 0x10  (R1 = memory[0x10])
```

For register-indirect loads (address held in a register), use `LOADR` (0x41):
`LOADR R1, R0` loads a byte from the address stored in R0. In assembly, the
mnemonic `LOAD R1, [R0]` assembles to `LOADR`.

#### STORE (0x07)

**Format**: `07 <src_reg> <addr32>`
**Purpose**: Store the low byte of src_reg to memory at the 32-bit address
**Example**:

```hex
07 01 10 00 00 00    # STORE R1, 0x10  (memory[0x10] = low byte of R1)
```

### Control Flow

#### JMP (0x05)

**Format**: `05 <32-bit-address>`
**Purpose**: Unconditional jump to address
**Example**:

```hex
05 10 00 00 00    # JMP 0x10  (jump to address 16)
```

#### CMP (0x0A)

**Format**: `0A <reg1> <reg2>`
**Purpose**: Compare two registers, set flags
**Flags**: Sets zero flag if equal, sign flag if reg1 < reg2
**Example**:

```hex
0A 00 01    # CMP R0, R1  (compare R0 with R1)
```

#### JZ (0x0B)

**Format**: `0B <32-bit-address>`
**Purpose**: Jump if zero flag is set (after CMP)
**Example**:

```hex
0A 00 01          # CMP R0, R1
0B 20 00 00 00    # JZ 0x20  (jump if R0 == R1)
```

#### JNZ (0x0C)

**Format**: `0C <32-bit-address>`
**Purpose**: Jump if zero flag is clear
**Example**:

```hex
0A 02 03          # CMP R2, R3
0C 30 00 00 00    # JNZ 0x30  (jump if R2 != R3)
```

### Stack Operations

The stack grows downward from high memory. The Stack Pointer (SP) always points to the top of the stack.

#### PUSH (0x08)

**Format**: `08 <reg>`
**Purpose**: Push register value onto stack
**Effect**: SP -= 4, memory[SP] = reg
**Example**:

```hex
08 00    # PUSH R0
```

#### POP (0x09)

**Format**: `09 <reg>`
**Purpose**: Pop value from stack into register
**Effect**: reg = memory[SP], SP += 4
**Example**:

```hex
09 01    # POP R1
```

#### CALL (0x1A)

**Format**: `1A <32-bit-address>`
**Purpose**: Call subroutine
**Effect**: Push PC+5 onto stack, jump to address
**Example**:

```hex
1A 50 00 00 00    # CALL 0x50
```

#### RET (0x1B)

**Format**: `1B`
**Purpose**: Return from subroutine
**Effect**: Pop return address from stack, jump to it
**Example**:

```hex
1B    # RET
```

### I/O Operations

DemiEngine uses port-based I/O to communicate with devices.

#### IN (0x30)

**Format**: `30 <dst_reg> <port>`
**Purpose**: Read byte from device port
**Example**:

```hex
30 00 01    # IN R0, 1
```

#### OUT (0x31)

**Format**: `31 <src_reg> <port>`
**Purpose**: Write byte from src_reg to device port
**Example**:

```hex
31 00 01    # OUT R0, 1
```

#### INB / OUTB (0x32 / 0x33)

**Purpose**: Byte I/O operations
**Example**:

```hex
32 00 02    # INB R0, 2
33 01 02    # OUTB R1, 2
```

#### INW / OUTW (0x34 / 0x35)

**Purpose**: 16-bit word I/O operations
**Example**:

```hex
34 00 02    # INW R0, 2
35 01 02    # OUTW R1, 2
```

#### INL / OUTL (0x36 / 0x37)

**Purpose**: 32-bit dword I/O operations
**Example**:

```hex
36 03 04    # INL R3, 4
37 03 04    # OUTL R3, 4
```

#### INSTR / OUTSTR (0x38 / 0x39)

**Purpose**: String I/O operations
**Example**:

```hex
38 00 01    # INSTR R0, 1
39 02 01    # OUTSTR R2, 1
```

### Bitwise Operations

#### AND (0x14)

**Format**: `14 <dst_reg> <src_reg>`
**Purpose**: Bitwise AND
**Example**:

```hex
14 00 01    # AND R0, R1
```

#### OR (0x15)

**Format**: `15 <dst_reg> <src_reg>`
**Purpose**: Bitwise OR
**Example**:

```hex
15 02 03    # OR R2, R3
```

#### XOR (0x16)

**Format**: `16 <dst_reg> <src_reg>`
**Purpose**: Bitwise XOR
**Example**:

```hex
16 04 05    # XOR R4, R5
```

#### NOT (0x17)

**Format**: `17 <reg>`
**Purpose**: Bitwise NOT
**Example**:

```hex
17 00    # NOT R0
```

#### SHL (0x18) / SHR (0x19)

**Format**: `18 <reg> <shift_amount>` or `19 <reg> <shift_amount>`
**Purpose**: Shift left/right by immediate amount
**Example**:

```hex
18 00 02    # SHL R0, 2
19 01 03    # SHR R1, 3
```

## Device Programming

DemiEngine's modular device system allows programs to interact with various virtual and real hardware components through port-mapped I/O.

### Available Devices

The devices registered by default (see `src/engine/init.cpp`) are:

| Port | Device | Purpose |
| ---- | ------ | ------- |
| 1    | Console | Text input/output |
| 2    | Counter | Cycle counter / timing |
| 3    | Serial port | Hardware serial device |
| 4    | File | Disk-backed storage (`virtual_storage/vhd.dat`) |
| 5, 6 | RAM disk | Data port and control port (8 KB) |
| 8    | Timer | Wired to the interrupt controller |

#### Console Device (Port 1)

**Purpose**: Text input/output for user interaction

**Operations**:

- `OUTSTR reg, 1`: Write null-terminated string (address in reg) to console
- `INSTR reg, 1`: Read a string from console; the register holds the maximum
  length on entry and receives the string length on return
- `OUT reg, 1`: Write one character (the low byte of the register)
- `IN reg, 1`: Read one character from the console input buffer (0 if empty)

Note: the assembler encodes I/O instructions as `mnemonic <reg>, <port>`, and
the byte layout is `opcode, register, port`.

**Example - Hello World**:

```hex
# Hello World using console device

# Load string address
01 00 20 00 00 00    # LOAD_IMM R0, 0x20

# Output string to console
39 00 01            # OUTSTR R0, port 1

# Halt
FF                  # HALT

# String data at address 0x20
48 65 6C 6C 6F 2C 20 57 6F 72 6C 64 21 0A 00
# "Hello, World!\n\0"
```

**Example - User Input**:

```hex
# Read user input and echo it back

# Allocate buffer at address 0x50
01 00 50 00 00 00    # LOAD_IMM R0, 0x50

# Read up to 255 bytes of input into the console buffer
38 00 01            # INSTR R0, 1

# Echo it back
39 00 01            # OUTSTR R0, 1

FF                  # HALT
```

#### File Device (Port 4)

The file device at port 4 is backed by a disk image
(`virtual_storage/vhd.dat`). For real host file access, use Linux syscalls via
`INT 0x80` instead; see [REAL_SYSCALLS.md](REAL_SYSCALLS.md).

#### Counter Device (Port 2)

**Purpose**: Cycle counter for testing and timing

**Operations**:

- `IN reg, 2`: Read the current counter value
- `OUT reg, 2`: Set the counter value

#### Timer Device (Port 8)

The timer device is wired to the CPU interrupt controller and can raise
timer interrupts.

### Device Communication Patterns

#### Polling Pattern

```hex
# Poll for device ready status
# Loop:
30 00 05            # IN R0, 5      (read status)
0A 00 01            # CMP R0, R1    (compare with ready value)
0B 10 00 00 00      # JZ 0x10       (jump if ready)
05 03 00 00 00      # JMP 0x03      (loop back)
# Ready:
# ... proceed with operation
```

#### String Processing

```hex
# Process null-terminated strings
01 00 30 00 00 00    # LOAD_IMM R0, 0x30  (string address)

# Loop through string (loop body starts at address 0x06)
06 01 30 00 00 00    # LOAD R1, 0x30+R0   — see note below
```

Since `LOAD` takes a fixed address, register-indirect string walking is done
with `LOADR`: load the address into a register, load the byte with
`LOADR R1, R0`, increment the address with `INC R0`, and use `CMP` plus a
conditional jump to loop until the null byte is reached.

## Debugging and Testing

### Debug Directives

DemiEngine defines 14 debug directives (`.print`, `.dump`, `.assert`,
`.memdump`, `.log`, and others). The assembler accepts them and the native
compiler skips them, but the VM no longer dispatches them as debug actions:
opcode 0x42 was repurposed for the exception family (THROW/TRY) used by the
Demi language, so a VM-mode program using these directives fails with
`THROW: invalid exception object address`. Avoid them in VM-mode programs;
use `--debug-step` or `-m` (memory dump) to inspect programs instead.

The directives are listed below for reference. Syntax is accepted by the
assembler today.

#### Output Directives

**1. `.print` - Print strings and register values**

```asm
.print "Hello, World!"      ; Print string literal
.print rax                  ; Print register value
```

**2. `.dump` - Display all CPU registers**

```asm
.dump                       ; Shows all registers, flags, PC, SP
```

Output: `[PC=0x004A] MODE=x86 R0=0x64 R1=0x2A ... FLAGS=0x00000000`

**3. `.memdump` - Hex dump with ASCII representation**

```asm
.memdump 0x100, 64         ; Dump 64 bytes starting at address 0x100
.memdump rsp, 32           ; Dump 32 bytes from stack pointer
```

Output: 16-byte wide hex dump with ASCII column

```
  0x00000100: 48 65 6C 6C 6F 20 57 6F  72 6C 64 00 00 00 00 00  |Hello World.....|
  0x00000110: AA BB CC DD EE FF 00 11  22 33 44 55 66 77 88 99  |........"3DUfw..|
```

#### Validation Directives

**4. `.assert` - Verify expected values**

```asm
load_imm64 rax, 42
.assert rax, 42             ; Passes if RAX = 42
.assert rbx, 100            ; Fails if RBX ≠ 100
```

Output: `ASSERTION PASSED at 0x56` or `ASSERTION FAILED at 0x56: expected 0x64, got 0x2a`

#### Memory Inspection

**5. `.dumpstack` - Display stack contents**

```asm
.dumpstack 8                ; Show top 8 stack entries
.dumpstack                  ; Show top 16 entries (default)
```

Output:

```
Stack dump (depth=8, SP=0x5678):
  [SP+0] 0x5678: 0x1234567890abcdef
  [SP+8] 0x5680: 0x0000000000000042
```

**6. `.watch` - Set memory watchpoint**

```asm
.watch 0x1000, 32          ; Watch 32 bytes at address 0x1000
```

Output: `WATCHPOINT set at 0x1000 (length 32)`

**7. `.unwatch` - Remove memory watchpoint**

```asm
.unwatch 0x1000            ; Remove watchpoint
```

Output: `WATCHPOINT removed at 0x1000`

**8. `.memset` - Fill memory with pattern**

```asm
.memset 0x500, 64, 0xAA    ; Fill 64 bytes at 0x500 with 0xAA
```

Output: `MEMSET: filled 64 bytes at 0x500 with 0xaa`

#### Execution Control

**9. `.checkpoint` - Mark execution points**

```asm
.checkpoint "Start of loop"
; ... code ...
.checkpoint "After computation"
```

Output: `CHECKPOINT: Start of loop at 0x120`

**10. `.step` - Single-step execution marker**

```asm
.step 5                    ; Mark next 5 instructions for stepping
```

Output: `STEP: executing 5 instruction(s) starting at 0x164`

**11. `.trace` - Instruction-level tracing**

```asm
.trace 1                   ; Enable instruction tracing
load_imm64 rax, 10
add64 rax, rbx
.trace 0                   ; Disable tracing
```

Displays detailed execution information for each instruction.

**12. `.break` - Execution breakpoint**

```asm
.break                     ; Pause execution (in debug mode)
```

Output: `BREAKPOINT at 0x100`

#### Register Inspection

**13. `.dumpreg` - Single register details**

```asm
.dumpreg rax               ; Show RAX in hex and decimal
.dumpreg rdx
```

Output: `RAX = 0x2a (42)`

#### Logging

**14. `.log` - Leveled logging messages**

```asm
.log 0, "DEBUG: Detailed info"     ; DEBUG level
.log 1, "INFO: Normal message"     ; INFO level
.log 2, "WARN: Warning message"    ; WARN level
.log 3, "ERROR: Error occurred"    ; ERROR level
```

Output:

```
[DEBUG] DEBUG: Detailed info
[INFO] INFO: Normal message
[WARN] WARN: Warning message
[ERROR] ERROR occurred
```

#### Complete Example

The reference document `docs/DEBUG_DIRECTIVES_IMPLEMENTATION.md` describes the
intended behavior of each directive.

```asm
.memory 1024

load_imm64 rax, 100
.print "Testing value:"
.print rax

.assert rax, 100            ; Validate
.checkpoint "Before computation"

add64 rax, rbx
.dumpreg rax                ; Inspect result

.log 1, "Computation complete"
.dump                       ; Final state
```

### Using the Step Debugger

The step debugger lets you walk through a program one instruction at a time.

**Enable step debugging**:

```bash
./bin/demi-engine-debug -A your_program.asm -ds
```

**Debugger commands** (at the `debug>` prompt): press Enter to step, `c` to
continue to completion, `r` to print registers, `q` to quit, `h` for help.

### Common Programming Patterns

#### Function Calls

```hex
# Main function (18 bytes, addresses 0x00-0x11)
01 00 0A 00 00 00    # LOAD_IMM R0, 10
01 01 05 00 00 00    # LOAD_IMM R1, 5
1A 20 00 00 00      # CALL 0x20  (add function)
FF                  # HALT
# Result now in R0

# Padding to address 0x20 (14 bytes of NOP)
00 00 00 00 00 00 00 00 00 00 00 00 00 00

# Add function at 0x20
02 00 01            # ADD R0, R1    (R0 = R0 + R1)
1B                  # RET
```

#### Array Processing

```hex
# Process array of 5 numbers (each 1 byte)
01 00 50 00 00 00    # LOAD_IMM R0, 0x50  (array address)
01 01 05 00 00 00    # LOAD_IMM R1, 5     (array length)
01 02 00 00 00 00    # LOAD_IMM R2, 0     (sum)
01 03 01 00 00 00    # LOAD_IMM R3, 1     (element stride)

# Loop (body starts at address 0x18)
41 05 00            # LOADR R5, R0      (load array element)
02 02 05            # ADD R2, R5        (add to sum)
02 00 03            # ADD R0, R3        (next element)
13 01               # DEC R1            (decrement counter)
0C 18 00 00 00      # JNZ 0x18          (loop if more elements)

FF                  # HALT

# Padding to address 0x50 (39 NOP bytes)
00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00

# Array data at 0x50
0A 14 1E 28 32      # 10, 20, 30, 40, 50
```

### Error Handling

Common errors and solutions:

#### Invalid Memory Access

```hex
# Bad: LOAD with an address from an uninitialized register (LOADR)
41 00 01            # LOADR R0, R1  # R1 not initialized!

# Good: initialize the address first
01 01 10 00 00 00    # LOAD_IMM R1, 0x10
41 00 01            # LOADR R0, R1
```

#### Stack Overflow

```hex
# Bad: infinite recursion
1A 00 00 00 00      # CALL 0x00  (calls itself)

# Good: proper base case
0A 00 01            # CMP R0, R1        (check condition)
0B 10 00 00 00      # JZ 0x10           (base case)
1A 00 00 00 00      # CALL 0x00         (recursive case)
1B                  # RET
```

#### Division by Zero

```hex
# Good: check before division
0A 01 02            # CMP R1, R2        (check if R1 == 0)
0B 10 00 00 00      # JZ 0x10           (handle zero case)
11 00 01            # DIV R0, R1        (safe division)
```

### Testing Strategies

#### Unit Testing Pattern

```hex
# Test addition function
01 00 05 00 00 00    # LOAD_IMM R0, 5
01 01 03 00 00 00    # LOAD_IMM R1, 3
1A 50 00 00 00      # CALL 0x50  (add function)
01 02 08 00 00 00    # LOAD_IMM R2, 8  (expected result)
0A 00 02            # CMP R0, R2
0B 30 00 00 00      # JZ 0x30  (passed)
# Test failed
FF                  # HALT

# Test passed (at 0x30)
# Continue with next test...
```

## Advanced Topics

### Memory Management

DemiEngine provides a flat memory model, but you can implement your own memory management:

#### Simple Heap Allocator

```hex
# Simple bump allocator
# R7 = heap pointer (starts at 0x1000)
01 07 00 10 00 00    # LOAD_IMM R7, 0x1000

# Allocate function (size in R0, returns address in R0)
04 01 07            # MOV R1, R7        (save current heap top)
02 07 00            # ADD R7, R0        (advance heap pointer)
04 00 01            # MOV R0, R1        (return old heap top)
1B                  # RET
```

#### Stack Frame Management

```hex
# Function prologue
08 06               # PUSH R6           (save old frame pointer)
04 06 07            # MOV R6, R7        (set new frame pointer)
# ... allocate local variables by adjusting SP

# Function epilogue
04 07 06            # MOV R7, R6        (restore stack pointer)
09 06               # POP R6            (restore frame pointer)
1B                  # RET
```

### Performance Optimization

#### Loop Unrolling

Since `LOAD` takes a fixed address, unrolling works best with the assembler's
symbolic labels and `LOADR` for pointer walking, or by loading from several
fixed addresses:

```hex
# Load 4 consecutive bytes from fixed addresses
06 01 50 00 00 00    # LOAD R1, 0x50     # Element 0
06 02 51 00 00 00    # LOAD R2, 0x51     # Element 1
06 03 52 00 00 00    # LOAD R3, 0x52     # Element 2
06 04 53 00 00 00    # LOAD R4, 0x53     # Element 3
```

#### Register Allocation

```hex
# Good: keep frequently used values in registers
01 00 64 00 00 00    # LOAD_IMM R0, 100  # loop counter
01 01 00 00 00 00    # LOAD_IMM R1, 0    # accumulator
01 02 04 00 00 00    # LOAD_IMM R2, 4    # constant stride

# Loop using only registers
02 01 03            # ADD R1, R3        # accumulate
02 03 02            # ADD R3, R2        # advance by stride
13 00               # DEC R0            # decrement counter
0C XX XX XX XX      # JNZ loop_start    # branch
```

## Assembly Language

The assembler implements the planned features: symbolic labels, mnemonics,
directives for data definition and layout, preprocessor directives
(`.define`, `.include`, `.ifdef`, and friends), and test directives
(`.test`, `.assert_reg`, and more). See the examples in `examples/x64/` and
`examples/x86/` for working programs.

```assembly
.data
    message: .string "Hello, World!"

.text
main:
    LOAD_IMM R0, message
    OUTSTR R0, 1
    HALT

.end
```

## Examples and Tutorials

### Complete Program Examples

Check the `examples/` directory for complete example programs organized by
target (`x86/`, `x64/`, `demi/`), and `tests/` for the assembly test suite:

- **examples/x64/syscalls/hello_world.asm**: INT 0x80 sys_write output
- **examples/x64/basic/simple_addition.asm**: Basic arithmetic
- **examples/x86/features/fpu_showcase.asm**: x87 FPU showcase
- **examples/demi/hello.dem**: Demi language hello world
- **tests/arithmetic.test.asm**: In-assembly test format

### Learning Path

1. **Start with basic arithmetic**: Add, subtract, load immediate values
2. **Learn memory operations**: Load from and store to memory
3. **Master control flow**: Jumps, comparisons, loops
4. **Practice stack operations**: Function calls and returns
5. **Explore device I/O**: Console, file, and other device interaction
6. **Advanced topics**: Memory management, optimization, complex algorithms

### Best Practices

1. **Plan your memory layout** before writing code
2. **Use consistent register allocation** within functions
3. **Comment extensively** - hex is hard to read
4. **Test incrementally** - build up complex programs step by step
5. **Use the debugger** - step through code to understand execution
6. **Handle edge cases** - check for division by zero, null pointers, etc.

## Reference Quick Guide

### Instruction Quick Reference

| Mnemonic | Opcode | Format            | Description              |
| -------- | ------ | ----------------- | ------------------------ |
| NOP      | 0x00   | `00`              | No operation             |
| LOAD_IMM | 0x01   | `01 reg imm32`    | Load immediate           |
| ADD      | 0x02   | `02 dst src`      | Add registers            |
| SUB      | 0x03   | `03 dst src`      | Subtract registers       |
| MOV      | 0x04   | `04 dst src`      | Move register            |
| JMP      | 0x05   | `05 addr32`       | Jump unconditional       |
| LOAD     | 0x06   | `06 reg addr32`   | Load byte from memory    |
| STORE    | 0x07   | `07 reg addr32`   | Store low byte to memory |
| PUSH     | 0x08   | `08 reg`          | Push to stack            |
| POP      | 0x09   | `09 reg`          | Pop from stack           |
| CMP      | 0x0A   | `0A r1 r2`        | Compare registers        |
| JZ       | 0x0B   | `0B addr32`       | Jump if zero             |
| JNZ      | 0x0C   | `0C addr32`       | Jump if not zero         |
| CALL     | 0x1A   | `1A addr32`       | Call function            |
| RET      | 0x1B   | `1B`              | Return                   |
| IN       | 0x30   | `30 reg port`     | Input from port          |
| OUT      | 0x31   | `31 reg port`     | Output to port           |
| OUTSTR   | 0x39   | `39 reg port`     | Output string            |
| HALT     | 0xFF   | `FF`              | Stop execution           |

### Device Port Map

| Port  | Device    | Purpose                     |
| ----- | --------- | --------------------------- |
| 1     | Console   | Text I/O                    |
| 2     | Counter   | Cycle counter               |
| 3     | Serial    | Hardware serial port        |
| 4     | File      | Disk-backed storage         |
| 5, 6  | RAM disk  | Data port and control port  |
| 8     | Timer     | Timer interrupts            |
| other | Available | For custom devices          |

This completes the usage documentation for DemiEngine programming.
