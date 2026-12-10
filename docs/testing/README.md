# Testing Documentation

This directory contains all testing-related documentation for DemiEngine, including test framework design, test writing guides, and testing status reports.

## Contents

### Core Testing Documents

- **[TEST_FRAMEWORK_DESIGN.md](TEST_FRAMEWORK_DESIGN.md)** - Complete test framework architecture and design
- **[TEST_QUICK_REFERENCE.md](TEST_QUICK_REFERENCE.md)** - Quick guide for running and writing tests
- **[TEST_FLAGS.md](TEST_FLAGS.md)** - CPU flags testing documentation and examples

### Status & Implementation

- **[TEST_FRAMEWORK_STATUS.md](TEST_FRAMEWORK_STATUS.md)** - Current testing status and coverage

### Historical Test Status Reports

The point-in-time status reports, enhancement summaries, and implementation
notes (TEST_EXECUTION_COMPLETE, TEST_SUITE_SUMMARY, TEST_STATUS_SUMMARY,
TEST_ENHANCEMENT_SUMMARY, TEST_FLAG_IMPLEMENTATION, VALIDATION_TEST_RESULTS,
NEGATIVE_TEST_IMPLEMENTATION, OPCODE_VERIFICATION_REPORT) live in
[../archive/testing/](../archive/testing/).

## Current Test Status

The suite grows continuously. Run the runners for live counts; both target 0 failures:

```bash
./bin/demi-engine-debug -t    # unit tests
./bin/demi-engine-debug -at   # assembly tests
```

## Quick Start

### Running Tests

```bash
# Filter output (applies to both -ut and -at)
./bin/demi-engine-debug -t --test-filter fails     # show only failing tests

# Run unit tests
./bin/demi-engine-debug -t

# Run assembly tests
./bin/demi-engine-debug -at

# Run tests quietly (just results)
./bin/demi-engine-debug -atq
```

### Writing Tests

See [TEST_FRAMEWORK_DESIGN.md](TEST_FRAMEWORK_DESIGN.md) for detailed information on writing unit tests, assembly tests, and integration tests.

## Test Categories

### 1. Unit Tests (C++)

Located in `src/test/`

- CPU operations and register management
- Arithmetic instructions
- Memory operations
- Control flow
- Device I/O
- Assembler functionality

### 2. Assembly Tests (In-code)

Embedded in assembly files under `tests/` (naming: `*.test.asm`)

- Real assembly program execution
- Multi-instruction workflows
- Error handling validation

## Related Documentation

- **Test Examples**: `tests/`
- **Contributing Guide**: `/CONTRIBUTING.md`
- **Codebase Testing Module**: `/docs/codebase/modules/testing.md`

## Test Framework Features

- ✅ Rich assertion system (registers, memory, flags, devices)
- ✅ Component testing (CPU, devices, opcodes, assembler)
- ✅ Integration testing (complete program execution)
- ✅ Clear error reporting with context
- ✅ Test organization by category
- ✅ Easy test extension via macros
