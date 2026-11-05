# DemiEngine Troubleshooting Guide

This guide helps you diagnose and fix common issues when using DemiEngine. For detailed error code references, see [Error Handling Implementation](../development/ERROR_HANDLING_IMPLEMENTATION.md).

## Table of Contents

- [Error Messages & Codes](#error-messages--codes)
- [Program Errors](#program-errors)
- [Build Issues](#build-issues)
- [Runtime Problems](#runtime-problems)
- [Debug Tips](#debug-tips)
- [Performance Issues](#performance-issues)
- [Common Mistakes](#common-mistakes)

## Error Messages & Codes

DemiEngine uses structured error codes for precise error identification:

### Error Code Format

```
[ERROR:0x200] [CPU] [CRITICAL] Division by zero at PC=0x1234
Context: R0=5, R1=0, SP=0x7FF8, FLAGS=0x0002
```

### Common Error Codes

- **0x200-0x299**: Runtime/CPU errors
- **0x100-0x199**: Assembly errors
- **0x001-0x099**: Parse errors
- **0x400-0x499**: I/O errors
- **0x500-0x599**: Test framework errors

See [Error Code Reference](../development/ERROR_HANDLING_IMPLEMENTATION.md) for complete list.

## Program Errors

### Invalid Instruction Error (0x208)

**Symptom**: Program halts with "Invalid opcode" error

**Error Message**:

```
[ERROR:0x208] [CPU] [CRITICAL] Invalid opcode 0xFE at PC=0x0012
Context: R0=0x05, R1=0x03, SP=0x7FF8, FLAGS=0x0000
```

**Causes**:

1. Incorrect opcode in hex program
2. Jumping to data section or uninitialized memory
3. Corrupted program file

**Solutions**:

```hex
# Bad: Invalid opcode
FE                  # Invalid opcode (not defined)

# Good: Valid opcode
FF                  # HALT (valid)
```

### Memory Access Violation (0x202)

**Symptom**: "Memory access violation" error

**Error Message**:

```
[ERROR:0x202] [CPU] [ERROR] Memory access violation
Context: Attempted read at 0x8000 (available: 0x0000-0x7FFF)
PC=0x0456, instruction: LOAD R0, [R1]
```

**Causes**:

1. Accessing memory outside allocated range
2. Uninitialized address registers
3. Stack overflow

**Solutions**:

```hex
# Bad: Uninitialized register
06 00 01            # LOAD R0, [R1]  ; R1 not initialized!

# Good: Initialize first
01 01 10 00 00 00    # LOAD_IMM R1, 0x10
06 00 01            # LOAD R0, [R1]   ; Now safe
```

**Prevention**:

- Always initialize address registers before use
- Check array bounds before access
- Monitor stack pointer in recursive functions

### Stack Overflow/Underflow

**Symptom**: Stack-related errors or unexpected behavior

**Causes**:

1. Infinite recursion
2. Too many PUSH without POP
3. POP from empty stack

**Solutions**:

```hex
# Bad: Infinite recursion
my_function:
1A 00 00 00 00      # CALL 0x00  ; Calls itself!

# Good: Base case
my_function:
0A 00 01            # CMP R0, R1        ; Check condition
0B 10 00 00 00      # JZ 0x10           ; Exit condition
1A 00 00 00 00      # CALL my_function  ; Recursive call
1B                  # RET
```

### Division by Zero (0x200)

**Symptom**: Program halts on DIV instruction

**Error Message**:

```
[ERROR:0x200] [CPU] [CRITICAL] Division by zero at PC=0x0042
Context: R0=10, R1=0 (divisor), SP=0x7FF6, FLAGS=0x0000
```

**Solution**:

```hex
# Good: Check before division
0A 01 02            # CMP R1, R2        ; Check if divisor is 0
0B 20 00 00 00      # JZ 0x20           ; Handle zero case
11 00 01            # DIV R0, R1        ; Safe division
```

## Build Issues

### Compilation Errors

**Missing Dependencies**:

```bash
# Install required packages on Ubuntu/Debian (fmt is vendored in extern/fmt)
sudo apt update
sudo apt install g++ make

# Run `make prereqs` to clone the vendored dependencies if extern/fmt is missing
```

**C++17 Support**:

```bash
# Ensure compiler supports C++17
g++ --version

# If too old, update compiler or use newer version
# Example for Ubuntu:
sudo apt install g++-9
```

### Linking Errors

**Missing Libraries**:

```bash
# fmt is built from extern/fmt as part of the normal build; if linking fails,
# verify the submodule/clone exists and rerun make
ls extern/fmt/src/format.cc
```

### Build Configuration Issues

**Wrong Architecture**:

```bash
# Clean and rebuild for correct architecture
make clean
make

# For debug build
make debug
```

## Runtime Problems

### Program Won't Start

**File Not Found**:

```bash
# Check file path and permissions
ls -la tests/arithmetic.test.asm
./bin/demi-engine-debug -A tests/arithmetic.test.asm

# Hex files need the -H flag
./bin/demi-engine-debug -H program.hex
```

**Permission Issues**:

```bash
# Make executable
chmod +x bin/demi-engine

# Check file permissions
ls -la bin/demi-engine
```

### Device Communication Problems

**Console Not Responding**:

1. Check if console device is registered at port 1
2. Verify OUTSTR/INSTR instructions are correct
3. Ensure strings are null-terminated

**File Device Issues**:

1. Check file permissions and paths
2. Verify file exists and is readable
3. Check if file device is properly initialized

## Debug Tips

### Using Debug Levels

DemiEngine provides structured debug output with categories and levels (see
[Debug Categories](../development/ERROR_HANDLING_IMPLEMENTATION.md)):

**Enable Debug Output**:

```bash
# Enable all debug output
./bin/demi-engine-debug -A program.asm -d

# Trace-level (most verbose)
./bin/demi-engine-debug -A program.asm -dv

# Select levels explicitly (comma-separated)
./bin/demi-engine-debug -A program.asm -dl info,critical
```

**Debug Output Format**:

```
[INFO] CPU_EXECUTION: Entry address: 0x0
[DETAIL] IO_DEVICE   :  Output to port 1 (Virtual Console): 65
[IMPORTANT] CPU_EXECUTION: Assembly program completed successfully.
```

### Using the Step Debugger

**Enable Step-by-Step Execution**:

```bash
./bin/demi-engine-debug -A program.asm -ds
```

At the `debug>` prompt: Enter steps one instruction, `r` prints registers,
`c` runs to completion, `q` quits.

### Manual Debugging

**Add Debug Output**:

```hex
# Add debug prints at key points
01 00 XX 00 00 00    # LOAD_IMM R0, debug_message_addr
39 00 01            # OUTSTR R0, port 1
```

**Register Dumps**:

```hex
# Output register values for debugging
02 00 01            # ADD R0, R1    ; R1 = ASCII '0'
31 00 01            # OUT R0, port 1 ; Print R0 as digit
```

### Trace Execution

**Program Counter Tracking**:

- Use the step debugger (`-ds`) to step through instructions
- Note PC values at each step
- Compare with expected execution flow

**Memory Monitoring**:

- Use `--memdump` (`-m`) to print a memory dump after execution
- Use `--hexdump` to dump assembled bytecode after assembly
- Monitor the stack pointer in the register output

## Performance Issues

### Slow Execution

**Infinite Loops**:

```hex
# Bad: No exit condition
05 00 00 00 00      # JMP 0x00  ; Infinite loop!

# Good: Proper loop control
01 00 0A 00 00 00    # LOAD_IMM R0, 10   ; Counter
loop_start:          ; body starts at address 0x06
13 00               # DEC R0            ; Decrement
0C 06 00 00 00      # JNZ 0x06          ; Continue if not zero
```

**Inefficient Algorithms**:

- Use better algorithms for sorting, searching
- Minimize memory access in tight loops
- Cache frequently used values in registers

### Memory Usage

**Large Programs**:

- Increase memory size if needed
- Optimize data structures
- Remove unused code and data

## Common Mistakes

### Hex Format Errors

**Invalid Hex Characters**:

```hex
# Bad: Invalid characters
01 0G 10 00 00 00    # 'G' is not valid hex

# Good: Valid hex only
01 06 10 00 00 00    # All characters 0-9, A-F
```

**Missing Bytes**:

```hex
# Bad: Incomplete instruction
01 00               # LOAD_IMM needs 6 bytes total

# Good: Complete instruction
01 00 10 00 00 00    # LOAD_IMM R0, 0x10
```

### Register Usage

**Register Corruption**:

```hex
# Bad: Overwriting important values
01 00 10 00 00 00    # LOAD_IMM R0, 16
# ... later in code ...
01 00 05 00 00 00    # LOAD_IMM R0, 5  ; Overwrites previous value!

# Good: Use different registers or save/restore
01 00 10 00 00 00    # LOAD_IMM R0, 16
08 00               # PUSH R0          ; Save value
01 00 05 00 00 00    # LOAD_IMM R0, 5   ; Temporary use
# ... use R0 ...
09 00               # POP R0           ; Restore value
```

### Control Flow

**Missing Return Statements**:

```hex
# Bad: Function falls through
my_function:
02 00 01            # ADD R0, R1
# Missing RET!

# Good: Always return
my_function:
02 00 01            # ADD R0, R1
1B                  # RET
```

**Wrong Jump Addresses**:

```hex
# Calculate addresses carefully
# Use comments to mark target addresses

# Address 0x10:
target_address:
01 00 05 00 00 00    # LOAD_IMM R0, 5

# Jump to address 0x10
05 10 00 00 00      # JMP target_address
```

### String Handling

**Missing Null Terminators**:

```hex
# Bad: String without null terminator
48 65 6C 6C 6F      # "Hello" - missing \0

# Good: Null-terminated string
48 65 6C 6C 6F 00    # "Hello\0"
```

**Buffer Overflows**:

```hex
# Allocate sufficient buffer space for strings
# Check string lengths before copying
# Always null-terminate strings
```

## Getting Help

### Debug Information

When reporting issues, include:

1. Complete program that reproduces the issue
2. Error messages (exact text)
3. Platform and compiler information
4. Steps to reproduce

### Log Analysis

**Enable Detailed Logging**:

```bash
# Build the debug binary (default target)
make

# Run with debug output, capturing to a file
./bin/demi-engine-debug -A program.asm -d 2>&1 | tee debug.log
```

### Community Resources

- Check example programs in `examples/` and the test suite in `tests/`
- Review documentation in `docs/`, especially [Error Handling Implementation](../development/ERROR_HANDLING_IMPLEMENTATION.md)
- Use the step debugger (`-ds`) for step-by-step inspection
- Start with simple programs and build complexity gradually
- Reference [Quick Reference](../reference/QUICK_REFERENCE.md) for common commands and error codes

### Error Code Quick Reference

Common error codes to remember:

- **0x200**: Division by zero
- **0x202**: Memory access violation
- **0x208**: Invalid opcode
- **0x100-0x199**: Assembly/parse errors
- **0x400-0x499**: I/O device errors

Remember: Most issues stem from incorrect hex formatting, uninitialized registers, or logic errors in program flow. The step debugger with structured error messages is your best tool for understanding what's happening during execution.
