# Floating Point Unit (FPU) Reference

## Overview

Demi includes a full-featured Floating Point Unit (FPU) based on the x87 architecture, supporting both 32-bit (float) and 64-bit (double) precision floating-point operations.

For an end-to-end, self-checking example that exercises every currently native-compiled
x87 opcode, see `examples/x86/features/fpu_showcase.asm`.

## FPU Register Stack

The FPU uses a stack-based register architecture:

- **ST(0)** through **ST(7)**: 8 floating-point registers organized as a stack
- **ST(0)**: Top of stack (TOS) - primary register for operations
- Operations typically work with ST(0) and either another stack register or memory

## Data Types

- **32-bit Float**: Single precision (float)
- **64-bit Double**: Double precision (double)
- **Integer Support**: Can load/store integers and convert to floating-point

## Instruction Set

The assembler exposes each FPU mnemonic with a single operand that is either
an integer immediate, a decimal float literal (e.g. `3.5`, assembled as a
double immediate load), or a label/address (assembled as a memory operand).
No-operand stack forms such as `FSQRT` are also accepted. A leading-dot form
(`.5`) is not a literal — a `.` starts a directive. The examples below use the
assembler-level syntax; the underlying opcode format bytes are documented
after each section.

### Arithmetic Operations

#### FADD - Floating Point Addition

```assembly
FADD <source>       ; ST(0) = ST(0) + source
```

**Operand Types**:

- **Memory Address**: Adds value at address to ST(0).
- **Immediate Value**: Adds immediate value to ST(0).

**Example**:

```assembly
FLD radius          ; Load float from memory
FADD 3              ; Add immediate 3
FADD width          ; Add value at memory address of width
```

#### FSUB - Floating Point Subtraction

```assembly
FSUB <source>       ; ST(0) = ST(0) - source
```

**Example**:

```assembly
FLD a
FSUB b              ; Subtract value at address b
FSUB 2              ; Subtract immediate 2
```

#### FMUL - Floating Point Multiplication

```assembly
FMUL <source>       ; ST(0) = ST(0) * source
```

**Example**:

```assembly
FLD x
FMUL y              ; Multiply by value at address y
FMUL 2              ; Multiply by immediate 2
```

#### FDIV - Floating Point Division

```assembly
FDIV <source>       ; ST(0) = ST(0) / source
```

**Example**:

```assembly
FLD total
FDIV 4              ; Divide by immediate 4
FDIV count          ; Divide by value at address count
```

### Transcendental Functions

#### FSIN - Sine

```assembly
FSIN                ; ST(0) = sin(ST(0))
```

**Example**:

```assembly
FLD 0               ; Load 0
FSIN                ; Result = 0
```

#### FCOS - Cosine

```assembly
FCOS                ; ST(0) = cos(ST(0))
```

**Example**:

```assembly
FLD 0               ; Load 0
FCOS                ; Result = 1
```

#### FTAN - Tangent

```assembly
FTAN                ; ST(0) = tan(ST(0))
```

**Note**:

- On x87 hardware, tangent is implemented via `FPTAN`, which also pushes an extra `1.0`
	onto the FPU stack. Demi's native codegen compensates for that so the observable VM
	behavior matches the showcase expectations.

#### FSQRT - Square Root

```assembly
FSQRT               ; ST(0) = sqrt(ST(0))
```

**Example**:

```assembly
FLD 16
FSQRT               ; Result = 4
```

### Sign and Absolute Value

#### FABS - Absolute Value

```assembly
FABS                ; ST(0) = |ST(0)|
```

**Example**:

```assembly
FLD 5
FCHS                ; Result = -5
FABS                ; Result = 5
```

#### FCHS - Change Sign

```assembly
FCHS                ; ST(0) = -ST(0)
```

**Example**:

```assembly
FLD 3
FCHS                ; Result = -3
```

### Load and Store Operations

#### FLD - Load Floating Point

```assembly
FLD <source>        ; Push source onto FPU stack
```

**Operand Types** (format byte chosen by the assembler):

- **Immediate**: `FLD 21` — assembles format `0x02` (64-bit double immediate)
- **Float literal**: `FLD 3.5` — assembles format `0x02` with the literal's
  IEEE-754 double bits (no truncation to integer)
- **Memory**: `FLD addr` — assembles format `0x01` (64-bit double from memory)

The VM also implements format `0x00` (32-bit float from memory) and `0x03`
(copy ST(i)); these are reachable from hand-encoded bytecode and the native
compiler but the assembler does not emit them.

**Constant mnemonics**: `FLDZ`, `FLD1`, and `FLDPI` push 0.0, 1.0, and π.
The ISA table has no spare opcode byte (256 entries, no duplicates), so they
lower to the FLD immediate form — `0xA0 0x02` followed by the constant's
double bits — and execute through the same VM and native paths as `FLD <imm>`.

**Examples**:

```assembly
FLD 21              ; Load immediate 21.0
FLD 3.5             ; Load immediate 3.5 (float literal)
FLDPI               ; Load pi (lowers to FLD imm)
FLD stored_double   ; Load 64-bit double from memory
```

#### FST - Store Floating Point

```assembly
FST <dest>          ; Store ST(0) to destination (keep on stack)
```

**Operand Types**:

- Memory address: `FST result` — store as 64-bit double

**Examples**:

```assembly
FST stored_double   ; Store as 64-bit double to memory
```

#### FSTP - Store and Pop

```assembly
FSTP <dest>         ; Store ST(0) to destination and pop
```

**Example**:

```assembly
FSTP result         ; Store double and remove from stack
```

### Integer Operations

#### FILD - Integer Load

```assembly
FILD <source>       ; Load integer and convert to float
```

**Example**:

```assembly
FILD 42             ; Load immediate integer, convert to float
FILD int_value      ; Load 32-bit integer from memory
```

#### FIST - Integer Store

```assembly
FIST <dest>         ; Convert ST(0) to integer and store
```

**Example**:

```assembly
FIST int_out        ; Round to integer and store to memory
```

Conversion truncates toward zero (C-cast semantics): `2.5` stores as `2`,
`-2.5` as `-2`. The native compiler matches this by switching the x87
rounding control to truncate around the `FIST/FISTP` and restoring the
guest's control word afterwards (x87 would otherwise round to nearest).

#### FISTP - Integer Store and Pop

```assembly
FISTP <dest>        ; Convert, store, and pop
```

### Comparison Operations

#### FCOMPP - Compare and Pop Twice

```assembly
FCOMPP              ; Compare ST(0) with ST(1), pop both
```

**Sets FPU status flags based on comparison**:

- ST(0) > ST(1): C3=0, C2=0, C0=0
- ST(0) < ST(1): C3=0, C2=0, C0=1
- ST(0) = ST(1): C3=1, C2=0, C0=0

#### FUCOMPP - Unordered Compare and Pop Twice

```assembly
FUCOMPP             ; Unordered compare ST(0) with ST(1), pop both
```

Similar to FCOMPP but handles NaN differently.

### Control and Status

#### FINIT - Initialize FPU

```assembly
FINIT               ; Reset FPU to initial state
```

Resets:

- Control word to default
- Status word to 0
- Tag word to empty
- Clears exceptions

#### FCLEX - Clear Exceptions

```assembly
FCLEX               ; Clear exception flags
```

#### FLDCW - Load Control Word

```assembly
FLDCW <address>     ; Load FPU control word from memory
```

**Example**:

```assembly
FLDCW custom_cw     ; Load control word from address
```

#### FSTCW - Store Control Word

```assembly
FSTCW <address>     ; Store FPU control word to memory
```

**Example**:

```assembly
FSTCW saved_cw      ; Store control word to address
```

#### FSTSW - Store Status Word

```assembly
FSTSW <dest>        ; Store FPU status word
```

**Destinations**:

- Memory: `FSTSW status_word`
- Register: `FSTSW R0`

**Example**:

```assembly
FSTSW status_word   ; Store status to memory
FSTSW R0            ; Store status to R0
```

## Complete FPU Opcode List

**Note**: The FPU opcodes are currently mapped to the 0xA0-0xB6 range in the implementation.

| Opcode | Mnemonic | Description                     |
| ------ | -------- | ------------------------------- |
| 0xA0   | FLD      | Load floating point value       |
| 0xA1   | FST      | Store floating point value      |
| 0xA2   | FSTP     | Store and pop                   |
| 0xA3   | FILD     | Integer load                    |
| 0xA4   | FIST     | Integer store                   |
| 0xA5   | FISTP    | Integer store and pop           |
| 0xA6   | FADD     | Floating point addition         |
| 0xA7   | FSUB     | Floating point subtraction      |
| 0xA8   | FMUL     | Floating point multiplication   |
| 0xA9   | FDIV     | Floating point division         |
| 0xAA   | FSIN     | Sine                            |
| 0xAB   | FCOS     | Cosine                          |
| 0xAC   | FTAN     | Tangent                         |
| 0xAD   | FSQRT    | Square root                     |
| 0xAE   | FABS     | Absolute value                  |
| 0xAF   | FCHS     | Change sign                     |
| 0xB0   | FINIT    | Initialize FPU                  |
| 0xB1   | FCLEX    | Clear exceptions                |
| 0xB2   | FSTCW    | Store control word              |
| 0xB3   | FLDCW    | Load control word               |
| 0xB4   | FSTSW    | Store status word               |
| 0xB5   | FCOMPP   | Compare and pop twice           |
| 0xB6   | FUCOMPP  | Unordered compare and pop twice |

## Programming Examples

### Basic Arithmetic

```assembly
; Calculate (a + b) * c
FINIT
FLD a               ; Load a (double from memory)
FADD b              ; Add b
FMUL c              ; Multiply by c
FSTP result         ; Store result
```

### Temperature Conversion (Celsius to Fahrenheit)

```assembly
; F = C * scale + 32, where scale = 1.8 is stored in memory
FINIT
FLD celsius         ; Load Celsius
FMUL scale          ; Multiply by 1.8 (from memory)
FADD 32             ; Add 32
FSTP fahrenheit     ; Store Fahrenheit
```

Integer immediates assemble as double immediates, so constants like 32 work
inline. Fractional constants such as 1.8 must come from memory; the assembler
does not parse float literals.

### Circle Area Calculation

```assembly
; Area = π * r² — square by loading r twice and using the vector of FLD/FMUL
FINIT
FLD radius          ; ST(0) = r
FST r_copy          ; save r
FMUL r_copy         ; ST(0) = r²
FMUL pi             ; ST(0) = π * r²
FSTP area           ; Store area
```

### Distance Formula

```assembly
; distance = sqrt((x2-x1)² + (y2-y1)²)
FINIT
FLD x2
FSUB x1             ; dx
FST dx_sq           ; save dx (as starting value for squaring)
FMUL dx_sq          ; dx²  (ST(0) = dx * dx)
FSTP dx_sq          ; store dx²
FLD y2
FSUB y1             ; dy
FST dy_sq
FMUL dy_sq          ; dy²
FSTP dy_sq
FLD dx_sq
FADD dy_sq          ; dx² + dy²
FSQRT               ; distance
FSTP distance
```

## FPU Status Word

**Bit Layout**:

```
15 14 13 12 11 10  9  8  7  6  5  4  3  2  1  0
 B C3 ST ST ST C2 C1 C0 ES SF PE UE OE ZE DE IE
```

**Flags**:

- **B**: Busy flag
- **C3, C2, C1, C0**: Condition codes
- **ST**: Stack top pointer (3 bits)
- **ES**: Exception summary
- **SF**: Stack fault
- **PE**: Precision exception
- **UE**: Underflow exception
- **OE**: Overflow exception
- **ZE**: Divide-by-zero exception
- **DE**: Denormalized operand exception
- **IE**: Invalid operation exception

## Best Practices

1. **Always initialize**: Use `FINIT` at program start
2. **Check for errors**: Read status word with `FSTSW` after operations
3. **Manage stack**: Balance pushes/pops to avoid stack overflow/underflow
4. **Use appropriate precision**: 32-bit for speed, 64-bit for accuracy
5. **Handle exceptions**: Check and clear exception flags as needed

## Test Coverage

Demi includes comprehensive FPU testing:

- 7 FPU tests in `tests/fpu.test.asm` (run `./bin/demi-engine-debug -at tests/fpu.test.asm`)
- All arithmetic operations tested
- Transcendental functions verified
- Load/store operations validated
- Integer conversion tested
- 100% FPU instruction coverage

See `tests/fpu.test.asm` for complete examples and test cases.
