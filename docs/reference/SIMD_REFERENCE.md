# SIMD (Single Instruction, Multiple Data) Reference

## Overview

DemiEngine provides foundational SIMD capabilities for parallel data processing. SIMD operations allow you to perform the same operation on multiple data elements simultaneously, significantly improving performance for data-parallel workloads.

## SIMD Register Architecture

### XMM Registers

- **XMM0 through XMM15**: 128-bit SIMD registers
- Each register can hold:
  - 4 × 32-bit floats
  - 2 × 64-bit doubles
  - 16 × 8-bit integers
  - 8 × 16-bit integers
  - 4 × 32-bit integers
  - 2 × 64-bit integers

### Register Naming

```
Register Ranges (Internal Enumeration):
  0-15      : General Purpose Registers (RAX, RCX, ..., R15)
  16-21     : Segment Registers (CS, DS, ...)
  22-30     : Control Registers (CR0-CR8)
  31-46     : Debug Registers (DR0-DR15)
  47-49     : Special (RIP, RFLAGS, MSW)
  50-81     : XMM Registers (XMM0-XMM15)
              Stored as pairs of 64-bit values (Low, High)
              XMM0 = 50 (Low), 51 (High)
              ...
              XMM15 = 80 (Low), 81 (High)
  82-97     : FPU Stack Registers (ST0-ST7)
              Stored as pairs (Value, Metadata)
```

## SIMD Instruction Set

All eight vector instructions take **no operands**. They operate on the
general-purpose register banks: VADD, VMUL, VDOT, VMAX, VCMPGT, PACKB and
UNPACKB read R0-R3 and R4-R7 and write R0-R3 (VDOT and VMAX write R0);
VBROADCAST copies R0 to R4-R7. The assembler rejects operand forms such as
`VADD XMM0, XMM1`.

### Vector Arithmetic

#### VADD - Vector Addition

```assembly
VADD                        ; element-wise addition (implicit registers)
```

**Description**: Adds corresponding elements from R0-R3 and R4-R7, storing
the result in R0-R3.

**Format**:

- Opcode: `0xD4`
- Format: `VADD` (no operands — uses R0-R3 and R4-R7)

**Example**:

```assembly
; Add two vectors of 32-bit integers
; R0-R3 = [1, 2, 3, 4]
; R4-R7 = [5, 6, 7, 8]
VADD
; Result: R0-R3 = [6, 8, 10, 12]
```

**Assembly Test Example**:

```assembly
.test "vector addition" {
    .description "Test parallel addition of vector elements using VADD"
    .author "DemiEngine Team"
    .category "SIMD"
    .tag "vector", "addition"

    ; Set up first vector in R0-R3: [1, 2, 3, 4]
    LOAD_IMM R0, 1
    LOAD_IMM R1, 2
    LOAD_IMM R2, 3
    LOAD_IMM R3, 4

    ; Set up second vector in R4-R7: [5, 6, 7, 8]
    LOAD_IMM R4, 5
    LOAD_IMM R5, 6
    LOAD_IMM R6, 7
    LOAD_IMM R7, 8

    ; Perform vector addition
    VADD

    ; Verify results: R0-R3 should be [6, 8, 10, 12]
    .assert_reg R0, 6
    .assert_reg R1, 8
    .assert_reg R2, 10
    .assert_reg R3, 12
}
```

#### VMUL - Vector Multiplication

```assembly
VMUL                        ; element-wise multiplication (implicit registers)
```

**Description**: Multiplies corresponding elements from R0-R3 and R4-R7,
storing the result in R0-R3.

**Format**:

- Opcode: `0xD5`
- Format: `VMUL` (no operands — uses R0-R3 and R4-R7)

**Example**:

```assembly
; Multiply two vectors
; R0-R3 = [2, 3, 4, 5]
; R4-R7 = [10, 10, 10, 10]
VMUL
; Result: R0-R3 = [20, 30, 40, 50]
```

**Assembly Test Example**:

```assembly
.test "vector multiplication" {
    .description "Test parallel multiplication of vector elements using VMUL"
    .author "DemiEngine Team"
    .category "SIMD"
    .tag "vector", "multiplication"

    ; R0-R3 = [2, 3, 4, 5]
    LOAD_IMM R0, 2
    LOAD_IMM R1, 3
    LOAD_IMM R2, 4
    LOAD_IMM R3, 5

    ; R4-R7 = [10, 10, 10, 10]
    LOAD_IMM R4, 10
    LOAD_IMM R5, 10
    LOAD_IMM R6, 10
    LOAD_IMM R7, 10

    VMUL

    ; Verify: [20, 30, 40, 50]
    .assert_reg R0, 20
    .assert_reg R1, 30
    .assert_reg R2, 40
    .assert_reg R3, 50
}
```

#### VDOT - Vector Dot Product

```assembly
VDOT                        ; dot product (implicit registers)
```

**Description**: Computes the dot product of R0-R3 and R4-R7 and stores the
result in R0.

**Format**:

- Opcode: `0xD6`
- Format: `VDOT` (no operands)

**Example**:

```assembly
; Compute dot product
; R0-R3 = [1, 2, 3, 4]
; R4-R7 = [5, 6, 7, 8]
VDOT
; Result: R0 = 1*5 + 2*6 + 3*7 + 4*8 = 70
```

**Assembly Test Example**:

```assembly
.test "vector dot product" {
    .description "Test dot product of two vectors using VDOT"
    .author "DemiEngine Team"
    .category "SIMD"
    .tag "vector", "dot-product"

    ; R0-R3 = [1, 2, 3, 4]
    LOAD_IMM R0, 1
    LOAD_IMM R1, 2
    LOAD_IMM R2, 3
    LOAD_IMM R3, 4

    ; R4-R7 = [5, 6, 7, 8]
    LOAD_IMM R4, 5
    LOAD_IMM R5, 6
    LOAD_IMM R6, 7
    LOAD_IMM R7, 8

    VDOT

    ; Verify: 1*5 + 2*6 + 3*7 + 4*8 = 70
    .assert_reg R0, 70
}
```

### Vector Comparison

#### VCMPGT - Vector Compare Greater Than

```assembly
VCMPGT                      ; elem-wise greater-than (implicit registers)
```

**Description**: Compares elements of R0-R3 against R4-R7 and sets each
result element to all 1s (true) or all 0s (false) in R0-R3.

**Format**:

- Opcode: `0xD9`
- Format: `VCMPGT` (no operands)

**Example**:

```assembly
; Compare vectors
; R0-R3 = [5, 3, 8, 2]
; R4-R7 = [4, 6, 7, 2]
VCMPGT
; Result: R0-R3 = [-1, 0, -1, 0] (true, false, true, false)
```

### Vector Operations

#### VMAX - Vector Maximum

```assembly
VMAX                        ; maximum of a vector (implicit registers)
```

**Description**: Finds the maximum element within R0-R3 and stores it in R0.
Note: this is a horizontal reduction (single result), unlike the element-wise
behavior of VADD/VMUL.

**Format**:

- Opcode: `0xD7`
- Format: `VMAX` (no operands)

**Example**:

```assembly
; Find the maximum element
; R0-R3 = [1, 8, 3, 7]
VMAX
; Result: R0 = 8
```

**Assembly Test Example**:

```assembly
.test "vector max" {
    .description "Test finding maximum element in vector using VMAX"
    .author "DemiEngine Team"
    .category "SIMD"
    .tag "vector", "max"

    ; R0-R3 = [1, 8, 3, 7]
    LOAD_IMM R0, 1
    LOAD_IMM R1, 8
    LOAD_IMM R2, 3
    LOAD_IMM R3, 7

    VMAX

    ; Verify: max(1, 8, 3, 7) = 8
    .assert_reg R0, 8
}
```

#### VBROADCAST - Vector Broadcast

```assembly
VBROADCAST                  ; broadcast R0 to all elements (implicit registers)
```

**Description**: Copies the value in R0 to all of R4-R7.

**Format**:

- Opcode: `0xD8`
- Format: `VBROADCAST` (no operands)

**Example**:

```assembly
; Broadcast value 42 to all elements
LOAD_IMM R0, 42
VBROADCAST
; Result: R4-R7 = [42, 42, 42, 42]
```

**Assembly Test Example**:

```assembly
.test "vector broadcast" {
    .description "Test broadcasting scalar to vector using VBROADCAST"
    .author "DemiEngine Team"
    .category "SIMD"
    .tag "vector", "broadcast"

    ; Load scalar value
    LOAD_IMM R0, 42

    ; Broadcast to R4-R7
    VBROADCAST

    ; Verify all components are 42
    .assert_reg R4, 42
    .assert_reg R5, 42
    .assert_reg R6, 42
    .assert_reg R7, 42
}
```

### Data Manipulation

#### PACKB - Pack Bytes

```assembly
PACKB                       ; pack bytes with saturation
```

**Description**: Packs bytes from R0-R3 into R4 with saturation.

**Format**:

- Opcode: `0xDA`
- Format: `PACKB` (no operands)

**Example**:

```assembly
; Pack bytes
PACKB
```

**Assembly Test Example**:

```assembly
.test "packed byte operations" {
    .description "Test packing and unpacking bytes using PACKB and UNPACKB"
    .author "DemiEngine Team"
    .category "SIMD"
    .tag "packed", "bytes"

    ; Set up source data (low byte of each register)
    LOAD_IMM R0, 0x12
    LOAD_IMM R1, 0x34
    LOAD_IMM R2, 0x56
    LOAD_IMM R3, 0x78

    ; Pack the four low bytes into R4
    PACKB

    ; Unpack them back into R0-R3
    UNPACKB

    ; Verify round-trip
    .assert_reg R0, 0x12
    .assert_reg R1, 0x34
    .assert_reg R2, 0x56
    .assert_reg R3, 0x78
}
```

#### UNPACKB - Unpack Bytes

```assembly
UNPACKB                     ; unpack bytes
```

**Description**: Unpacks bytes from R4 into R0-R3.

**Format**:

- Opcode: `0xDB`
- Format: `UNPACKB` (no operands)

**Example**:

```assembly
; Unpack bytes
UNPACKB
```

## Complete SIMD Opcode List

**Note**: The SIMD opcodes are currently mapped to the 0xD4-0xDB range in the implementation.

| Opcode | Mnemonic   | Description                          |
| ------ | ---------- | ------------------------------------ |
| 0xD4   | VADD       | Vector addition (element-wise)       |
| 0xD5   | VMUL       | Vector multiplication (element-wise) |
| 0xD6   | VDOT       | Vector dot product                   |
| 0xD7   | VMAX       | Vector maximum (max of R0-R3 into R0) |
| 0xD8   | VBROADCAST | Broadcast scalar to vector           |
| 0xD9   | VCMPGT     | Vector compare greater than          |
| 0xDA   | PACKB      | Pack bytes with saturation           |
| 0xDB   | UNPACKB    | Unpack bytes                         |

## Register Access Patterns

### Direct Component Access

```assembly
; XMM registers are exposed as low/high 64-bit halves
LOAD_IMM64 XMM0,      0x400000003F800000   ; XMM0 low half
LOAD_IMM64 XMM0_HIGH, 0x4080000040400000   ; XMM0 high half
ADDPS XMM0, XMM1                           ; SSE packed float add
```

The custom vector instructions (VADD and friends) do not use XMM registers;
they operate on the general-purpose R0-R7 banks as described above.

### Register Index Mapping

```
XMM0:  50 (low half), 51 (high half)
XMM1:  52 (low half), 53 (high half)
...
XMM15: 80 (low half), 81 (high half)
```

## Programming Examples

### Vector Scaling

```assembly
; Scale a vector by a constant
; vector = [1, 2, 3, 4] * 10

; Load vector into R0-R3
LOAD_IMM R0, 1
LOAD_IMM R1, 2
LOAD_IMM R2, 3
LOAD_IMM R3, 4

; Create scaling vector in R4-R7
LOAD_IMM R4, 10
LOAD_IMM R5, 10
LOAD_IMM R6, 10
LOAD_IMM R7, 10

; Multiply
VMUL
; Result: R0-R3 = [10, 20, 30, 40]
```

### Vector Normalization (Simplified)

```assembly
; Normalize a 4D vector
; 1. Compute dot product (magnitude squared)
; 2. Take square root (requires FPU)
; 3. Broadcast reciprocal
; 4. Multiply vector by reciprocal

; Load vector [3, 4, 0, 0] into R0-R3
LOAD_IMM R0, 3
LOAD_IMM R1, 4
LOAD_IMM R2, 0
LOAD_IMM R3, 0

; Copy into R4-R7
LOAD_IMM R4, 3
LOAD_IMM R5, 4
LOAD_IMM R6, 0
LOAD_IMM R7, 0

; Compute magnitude squared
VDOT
; Result: R0 = 9 + 16 = 25

; (Normalization would continue with FPU sqrt and division)
```

### Parallel Comparison

```assembly
; Find which elements are greater than threshold

; Load data into R0-R3
LOAD_IMM R0, 5
LOAD_IMM R1, 3
LOAD_IMM R2, 8
LOAD_IMM R3, 2

; Load threshold into R4-R7
LOAD_IMM R4, 4
LOAD_IMM R5, 4
LOAD_IMM R6, 4
LOAD_IMM R7, 4

; Compare
VCMPGT
; Result: R0-R3 = [-1, 0, -1, 0]
; (true for elements > 4)
```

## Performance Considerations

### Benefits of SIMD

1. **Parallelism**: Process 4 elements simultaneously
2. **Memory Efficiency**: Single instruction for multiple data
3. **Cache Friendly**: Contiguous data access patterns
4. **Throughput**: Higher operations per cycle

### Best Practices

1. **Align Data**: Ensure data is properly aligned for best performance
2. **Batch Operations**: Process data in chunks of 4 (XMM width)
3. **Minimize Transfers**: Keep data in XMM registers when possible
4. **Use Broadcasts**: Efficient for scalar-vector operations

### Common Use Cases

- Graphics processing (colors, vertices, normals)
- Physics simulations (particles, forces)
- Signal processing (filters, transforms)
- Machine learning (matrix operations)
- Audio processing (samples, mixing)
- Image processing (pixels, filters)

## Test Coverage

DemiEngine includes comprehensive SIMD testing:

- 7 SIMD tests in `tests/simd.test.asm`
  (`./bin/demi-engine-debug -at tests/simd.test.asm`)
- All vector operations tested
- Dot product validated
- Broadcasting tested
- Packing/unpacking verified
- SSE packed-float operations tested with bit patterns

See `tests/simd.test.asm` for complete examples and test cases.

## Integration with FPU

Vector and FPU operations can be combined: compute a dot product with VDOT,
move the result through memory, and use the FPU for further math.

```assembly
; magnitude² = x² + y² = 25, then sqrt via FPU

; Vector in R0-R3
LOAD_IMM R0, 3
LOAD_IMM R1, 4
LOAD_IMM R2, 0
LOAD_IMM R3, 0

; Copy into R4-R7
LOAD_IMM R4, 3
LOAD_IMM R5, 4
LOAD_IMM R6, 0
LOAD_IMM R7, 0

; Dot product with itself
VDOT                     ; R0 = 25

; Transfer to FPU for sqrt
STORE R0, temp_addr
FLD temp_addr
FSQRT
FST result_addr
```

## Future SIMD Extensions

Planned enhancements:

- More vector sizes (256-bit, 512-bit)
- Additional comparison operations
- Shuffle and permute instructions
- Horizontal operations
- Conversion operations (int ↔ float)
- Masked operations
