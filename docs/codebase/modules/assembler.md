# Assembly Language System

**Files:** `src/assembler/` directory  
**Purpose:** Complete assembly language toolchain for DemiEngine

## Overview

The assembly system provides a complete toolchain for converting human-readable assembly language into executable bytecode. It consists of four main components working in sequence: Lexer → Parser → Assembler → Bytecode Generator.

## Architecture

### Pipeline Flow

```
Source Code (.asm) → Lexer → Tokens → Parser → AST → Assembler → Bytecode
```

## Components

### 1. Lexer (`lexer.hpp`, `lexer.cpp`)

**Purpose:** Converts raw assembly text into structured tokens

#### Token Types

```cpp
enum class TokenType {
    IDENTIFIER,     // Labels, mnemonics, symbols
    REGISTER,       // R0, R1, R2, etc.
    IMMEDIATE,      // Numeric values
    LABEL_DEF,      // Labels ending with ':'
    NEWLINE,        // Line separators
    EOF_TOKEN,      // End of file
    COMMENT,        // ; comment text
    COMMA,          // Argument separator
    STRING,         // Quoted strings
    DIRECTIVE       // Assembly directives
};
```

#### Key Features

- **Tokenization:** Breaks source into meaningful units
- **Comment Handling:** Strips `;` and `#` comments automatically
- **Number Parsing:** Supports decimal, hex (0x), binary (0b), octal, and char literals
- **Register Recognition:** x86-style names (EAX/RAX, R8-R15, XMM0-15, ST0-7) and numeric R0-R7
- **Error Recovery:** Continues parsing after lexical errors

#### Usage Example

```cpp
Lexer lexer("LOAD_IMM R0, 42\nADD R0, R1");
while (lexer.has_next()) {
    Token token = lexer.next_token();
    // Process token
}
```

### 2. Parser (`parser.hpp`, `parser.cpp`)

**Purpose:** Converts token stream into Abstract Syntax Tree (AST)

#### AST Node Types

```cpp
struct Instruction {
    std::string mnemonic;           // e.g., "ADD", "LOAD_IMM"
    std::vector<Operand> operands;  // Instruction arguments
    uint32_t line_number;           // Source line for errors
};

struct Label {
    std::string name;               // Label identifier
    uint32_t line_number;           // Definition location
};

struct Program {
    std::vector<Instruction> instructions;
    std::vector<Label> labels;
    std::vector<std::string> errors;
};
```

#### Parsing Features

- **Two-Pass Design:** Symbol collection and instruction parsing
- **Error Recovery:** Continues after syntax errors
- **Label Resolution:** Forward and backward label references
- **Operand Validation:** Type checking for instruction arguments

#### Grammar Support

```
program     := (instruction | label | directive)*
instruction := MNEMONIC operand_list?
operand_list := operand (',' operand)*
operand     := register | immediate | identifier
register    := 'R' [0-9]+
immediate   := number
label       := IDENTIFIER ':'
```

### 3. Assembler Engine (`assembler.hpp`, `assembler.cpp`)

**Purpose:** Converts AST into executable bytecode

#### Symbol Management

```cpp
struct Symbol {
    std::string name;    // Symbol identifier
    uint32_t address;    // Memory location
    bool defined;        // Definition status
};
```

#### Two-Pass Assembly

**Pass 1: Symbol Collection**

- Scans all labels and calculates addresses
- Builds symbol table
- Determines instruction sizes

**Pass 2: Code Generation**

- Resolves all symbol references
- Generates final bytecode
- Handles forward references

#### Instruction Encoding

The lexer's mnemonic table (`src/assembler/lexer.cpp`, ~259 mnemonics) maps
names to token types; the lowering pass assigns opcode bytes and operand
encodings. VM-bytecode encoding follows `docs/reference/QUICK_REFERENCE.md`
(opcodes, register bytes, 32-bit little-endian immediates).

#### Bytecode Generation

- **Immediate Values:** 4-byte little-endian for LOAD_IMM; 8-byte for LOAD_IMM64
- **Register Encoding:** single byte, R0-R7 map to 0x00-0x07 in legacy encodings
- **Address Resolution:** Labels converted to memory addresses (two-pass)
- **Size Calculation:** Accurate instruction size for jumps

### 4. Front-end Entry Points

The CLI drives assembly through `DemiAssembler` (`src/assembler/demi_assembler.hpp/cpp`),
which wraps the pipeline, applies preprocessor directives, and reports
diagnostics. `-A file.asm` assembles and runs; `-ao out.hex` writes the
bytecode; `--assembly-target x86-elf32|x86-elf64` selects a native backend
instead of VM bytecode.

## Instruction Support

### Complete Instruction Set

- ✅ **Arithmetic:** ADD, SUB, MUL, DIV, INC, DEC
- ✅ **Logic:** AND, OR, XOR, NOT, SHL, SHR
- ✅ **Memory:** LOAD_IMM, MOV, LOAD, STORE, LEA
- ✅ **Control:** JMP, JZ, JNZ, JG, JL, JGE, JLE, JS, JNS, JC, JNC, JO, JNO
- ✅ **Stack:** PUSH, POP, PUSHF, POPF
- ✅ **I/O:** IN, OUT
- ✅ **System:** CMP, NOP, HALT, SWAP
- ✅ **Extended:** 64-bit variants (ADD64, SUB64, MUL64, DIV64)

### Addressing Modes

- **Register Direct:** `ADD R0, R1`
- **Immediate:** `LOAD_IMM R0, 42`
- **Label/Symbol:** `JMP main_loop`
- **Memory Direct:** `LOAD R0, 0x1000`

## Error Handling

### Error Types

- **Lexical Errors:** Invalid characters, malformed numbers
- **Syntax Errors:** Invalid instruction format, missing operands
- **Semantic Errors:** Undefined labels, invalid registers
- **Assembly Errors:** Address out of range, symbol conflicts

### Error Reporting

```cpp
class AssemblerEngine {
    const std::vector<std::string>& get_errors() const;
    bool has_errors() const;
};
```

Errors include:

- Line number references
- Descriptive error messages
- Context information
- Recovery suggestions

## Assembly Language Syntax

### Basic Format

```assembly
; Comments start with semicolon
label_name:              ; Label definition
    LOAD_IMM R0, 42     ; Load immediate value
    ADD R0, R1          ; Add registers
    JMP label_name      ; Jump to label
    HALT                ; Terminate program
```

### Register Naming

- Numeric: `R0`-`R7` (legacy encodings)
- x86 aliases: `EAX`/`RAX`, `ECX`/`RCX`, ..., `EDI`/`RDI` (R0-R7), `R8`-`R15`
- Segment (x86 target): `ES`, `CS`, `SS`, `DS`, `FS`, `GS`
- SIMD: `XMM0`-`XMM15`, FPU stack: `ST0`-`ST7`
- Case sensitive (must be uppercase)

### Number Formats

- Decimal: `42`, `123`
- Hexadecimal: `0x2A`, `0xFF`
- Binary: `0b101010`

### String Literals

```assembly
; Character output
LOAD_IMM R0, 'H'        ; ASCII character
OUT R0, 1               ; Output to console port 1
```

## Integration Points

### Main Application

`main.cpp` parses CLI flags, then either runs the assembled bytecode on the
VM (`-A`), writes it to a file (`-ao`/`-hxo`), or hands it to the native
codegen pipeline (`-o`).

### Build System

The assembler compiles into the main DemiEngine executable and is available via the `-A` flag:

```bash
./bin/demi-engine-debug -A program.asm
```

## Usage Examples

### Simple Program

```assembly
; hello_world.asm
main:
    LOAD_IMM R0, 72     ; 'H'
    OUT R0, 1
    LOAD_IMM R0, 101    ; 'e'
    OUT R0, 1
    HALT
```

### With Control Flow

```assembly
; counting_loop.asm
start:
    LOAD_IMM R0, 1      ; Counter
    LOAD_IMM R1, 5      ; Limit

loop:
    OUT R0, 1           ; Output counter
    INC R0              ; Increment
    CMP R0, R1          ; Compare with limit
    JLE loop            ; Continue if less or equal
    HALT
```

### Error Handling Example

```assembly
; This will generate errors:
invalid_instruction R0, R1    ; Unknown mnemonic
ADD R99, R0                   ; Invalid register
JMP undefined_label           ; Undefined symbol
```

The assembly system provides a complete, robust toolchain for DemiEngine development, supporting educational use cases while maintaining professional-grade error handling and debugging capabilities.
