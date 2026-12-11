#pragma once
// ---------------------------------------------------------------------------
// src/isa/opcodes.hpp - the single source of truth for the Demi VM ISA.
//
// Every opcode byte value in the toolchain derives from DEMI_OPCODE_TABLE:
//   - demi::isa::Opcode (the enum generated below)
//   - the assembler's mnemonic bindings (assembler.cpp binds
//     mnemonics to demi::isa::Opcode values)
//   - the IR generator's emitted bytes (ir_generator.cpp uses
//     demi::isa::Opcode instead of its former private OP_* enum)
//
// Adding an opcode: add one X(NAME, value) row. The duplicate-value guard
// below fails the build if two names share a byte, and the enum defines
// all 256 byte values, so the assembler/dispatcher tables can never name
// a value the engine does not know (or vice versa).
//
// Layering: this header includes nothing from the toolchain. Engine,
// assembler, codegen and language include it; it never includes them back.
// ---------------------------------------------------------------------------

#include <cstdint>
#include <array>
#include <vector>
#include <string>

namespace demi {
namespace isa {

// One row per opcode byte value: X(NAME, VALUE).
#define DEMI_OPCODE_TABLE(X) \
    /* 0x00-0x0F */ \
    X(NOP, 0x00)  /* No operation */ \
    X(LOAD_IMM, 0x01)  /* Load immediate value into reg */ \
    X(ADD, 0x02)  /* Add reg1, reg2 */ \
    X(SUB, 0x03)  /* Subtract reg1, reg2 */ \
    X(MOV, 0x04)  /* Move reg1, reg2 (reg1 = reg2) */ \
    X(JMP, 0x05)  /* Jump to address */ \
    X(LOAD, 0x06)  /* Load value from memory to reg */ \
    X(STORE, 0x07)  /* Store value from reg to memory */ \
    X(PUSH, 0x08)  /* Push reg onto stack */ \
    X(POP, 0x09)  /* Pop value from stack to reg */ \
    X(CMP, 0x0A)  /* Compare reg1, reg2 */ \
    X(JZ, 0x0B)  /* Jump if zero flag set */ \
    X(JNZ, 0x0C)  /* Jump if zero flag not set */ \
    X(JS, 0x0D)  /* Jump if sign flag set */ \
    X(JNS, 0x0E)  /* Jump if sign flag not set */ \
    X(JC, 0x0F)  /* Jump if carry flag set */ \
    /* 0x20-0x2F */ \
    X(JNC, 0x22)  /* Jump if carry flag not set */ \
    X(JO, 0x23)  /* Jump if overflow flag set */ \
    X(JNO, 0x24)  /* Jump if overflow flag not set */ \
    X(JG, 0x25)  /* Jump if greater (signed) */ \
    X(JL, 0x26)  /* Jump if less (signed) */ \
    X(JGE, 0x27)  /* Jump if greater or equal (signed) */ \
    X(JLE, 0x28)  /* Jump if less or equal (signed) */ \
    X(MOD, 0x29)  /* Modulo (remainder) reg1, reg2 */ \
    X(CPUID, 0x2A) \
    X(RDTSC, 0x2B) \
    X(SYSCALL, 0x2C) \
    X(SYSENTER, 0x2D) \
    X(ENTER, 0x2E) \
    X(REP, 0x2F) \
    /* 0x10-0x1F */ \
    X(MUL, 0x10)  /* Multiply reg1, reg2 */ \
    X(DIV, 0x11)  /* Divide reg1, reg2 */ \
    X(INC, 0x12)  /* Increment reg */ \
    X(DEC, 0x13)  /* Decrement reg */ \
    X(AND, 0x14)  /* Bitwise AND reg1, reg2 */ \
    X(OR, 0x15)  /* Bitwise OR reg1, reg2 */ \
    X(XOR, 0x16)  /* Bitwise XOR reg1, reg2 */ \
    X(NOT, 0x17)  /* Bitwise NOT reg */ \
    X(SHL, 0x18)  /* Shift Left reg, imm */ \
    X(SHR, 0x19)  /* Shift Right reg, imm */ \
    X(CALL, 0x1A)  /* Call subroutine */ \
    X(RET, 0x1B)  /* Return from subroutine */ \
    X(PUSH_ARG, 0x1C)  /* Push argument onto stack */ \
    X(POP_ARG, 0x1D)  /* Pop argument from stack */ \
    X(PUSH_FLAG, 0x1E)  /* Push flags onto stack */ \
    X(POP_FLAG, 0x1F)  /* Pop flags from stack */ \
    /* 0x20-0x2F */ \
    X(LEA, 0x20)  /* Load Effective Address - load address into register */ \
    X(SWAP, 0x21)  /* Swap - swap values between register and memory */ \
    /* 0x30-0x3F */ \
    X(IN, 0x30)  /* Input from port/device to register */ \
    X(OUT, 0x31)  /* Output from register to port/device */ \
    X(INB, 0x32)  /* Input byte from port/device to register */ \
    X(OUTB, 0x33)  /* Output byte from register to port/device */ \
    X(INW, 0x34)  /* Input word from port/device to register */ \
    X(OUTW, 0x35)  /* Output word from register to port/device */ \
    X(INL, 0x36)  /* Input long from port/device to register */ \
    X(OUTL, 0x37)  /* Output long from register to port/device */ \
    X(INSTR, 0x38)  /* Input instruction from port/device to register */ \
    X(OUTSTR, 0x39)  /* Output string from register to port/device */ \
    X(CMOVO, 0x3A) \
    X(CMOVNO, 0x3B) \
    X(CMOVC, 0x3C) \
    X(CMOVNC, 0x3D) \
    X(CMOVZ, 0x3E) \
    X(CMOVNZ, 0x3F) \
    /* 0x40-0x4F */ \
    X(DB, 0x40)  /* Define byte */ \
    X(ADC, 0x44) \
    X(SBB, 0x45) \
    X(IMUL, 0x46) \
    X(IDIV, 0x47) \
    X(SAL, 0x48) \
    X(SAR, 0x49) \
    X(CLC, 0x4A) \
    X(STC, 0x4B) \
    X(CMC, 0x4C) \
    X(CLD, 0x4D) \
    X(STD, 0x4E) \
    X(LAHF, 0x4F) \
    X(LOADR, 0x41)  /* Load value from memory to reg (indirect addressing - addr in register) */ \
    X(DEBUG, 0x42)  /* Debug directive (print, break, dump, etc.) */ \
    X(STORER, 0x43)  /* Store value from reg to memory (indirect addressing - addr in register) */ \
    /* 0x50-0x5F */ \
    X(ADD64, 0x50)  /* 64-bit Add reg1, reg2 */ \
    X(SUB64, 0x51)  /* 64-bit Subtract reg1, reg2 */ \
    X(MOV64, 0x52)  /* 64-bit Move reg1, reg2 (reg1 = reg2) */ \
    X(LOAD_IMM64, 0x53)  /* Load 64-bit immediate value into reg */ \
    X(MUL64, 0x54)  /* 64-bit Multiply reg1, reg2 */ \
    X(DIV64, 0x55)  /* 64-bit Divide reg1, reg2 */ \
    X(AND64, 0x56)  /* 64-bit Bitwise AND reg1, reg2 */ \
    X(OR64, 0x57)  /* 64-bit Bitwise OR reg1, reg2 */ \
    X(XOR64, 0x58)  /* 64-bit Bitwise XOR reg1, reg2 */ \
    X(NOT64, 0x59)  /* 64-bit Bitwise NOT reg */ \
    X(SHL64, 0x5A)  /* 64-bit Shift Left reg, imm */ \
    X(SHR64, 0x5B)  /* 64-bit Shift Right reg, imm */ \
    X(CMP64, 0x5C)  /* 64-bit Compare reg1, reg2 */ \
    X(INC64, 0x5D)  /* 64-bit Increment reg */ \
    X(DEC64, 0x5E)  /* 64-bit Decrement reg */ \
    X(MOD64, 0x5F)  /* 64-bit Modulo (remainder) reg1, reg2 */ \
    /* 0x60-0x6F */ \
    X(MOVEX, 0x60)  /* Move between extended registers (R8-R15) */ \
    X(ADDEX, 0x61)  /* Add with extended registers */ \
    X(SUBEX, 0x62)  /* Subtract with extended registers */ \
    X(MULEX, 0x63)  /* Multiply with extended registers */ \
    X(DIVEX, 0x64)  /* Divide with extended registers */ \
    X(CMPEX, 0x65)  /* Compare with extended registers */ \
    X(LOADEX, 0x66)  /* Load from memory to extended register */ \
    X(STOREX, 0x67)  /* Store from extended register to memory */ \
    X(PUSHEX, 0x68)  /* Push extended register onto stack */ \
    X(POPEX, 0x69)  /* Pop from stack to extended register */ \
    X(CMOVS, 0x6A) \
    X(CMOVNS, 0x6B) \
    X(CMOVG, 0x6C) \
    X(CMOVGE, 0x6D) \
    X(CMOVL, 0x6E) \
    X(CMOVLE, 0x6F) \
    /* 0x70-0x7F */ \
    X(MODE32, 0x70)  /* Switch to 32-bit mode */ \
    X(MODE64, 0x71)  /* Switch to 64-bit mode */ \
    X(MODECMP, 0x72)  /* Compare current mode with operand */ \
    X(MODEFLAG, 0x73)  /* Set mode flag in RFLAGS register */ \
    X(SAHF, 0x74) \
    X(CBW, 0x75) \
    X(CWDE, 0x76) \
    X(CWD, 0x77) \
    X(CDQ, 0x78) \
    X(ROL, 0x79) \
    X(ROR, 0x7A) \
    X(LOOP, 0x7B) \
    X(LOOPE, 0x7C) \
    X(LOOPNE, 0x7D) \
    X(RCL, 0x7E) \
    X(RCR, 0x7F) \
    /* 0x80-0x8F */ \
    X(MOVAPS, 0x80)  /* Move Aligned Packed Single */ \
    X(MOVUPS, 0x81)  /* Move Unaligned Packed Single */ \
    X(ADDPS, 0x82)  /* Add Packed Single */ \
    X(SUBPS, 0x83)  /* Subtract Packed Single */ \
    X(MULPS, 0x84)  /* Multiply Packed Single */ \
    X(DIVPS, 0x85)  /* Divide Packed Single */ \
    X(SQRTPS, 0x86)  /* Square Root Packed Single */ \
    X(MAXPS, 0x87)  /* Maximum Packed Single */ \
    X(MINPS, 0x88)  /* Minimum Packed Single */ \
    X(ANDPS, 0x89)  /* Bitwise AND Packed Single */ \
    X(ORPS, 0x8A)  /* Bitwise OR Packed Single */ \
    X(XORPS, 0x8B)  /* Bitwise XOR Packed Single */ \
    X(CMPPS, 0x8C)  /* Compare Packed Single */ \
    X(MOVAPD, 0x8D)  /* Move Aligned Packed Double */ \
    X(MOVUPD, 0x8E)  /* Move Unaligned Packed Double */ \
    X(ADDPD, 0x8F)  /* Add Packed Double */ \
    /* 0x90-0x9F */ \
    X(SUBPD, 0x90)  /* Subtract Packed Double */ \
    X(MULPD, 0x91)  /* Multiply Packed Double */ \
    X(DIVPD, 0x92)  /* Divide Packed Double */ \
    X(SQRTPD, 0x93)  /* Square Root Packed Double */ \
    X(MAXPD, 0x94)  /* Maximum Packed Double */ \
    X(MINPD, 0x95)  /* Minimum Packed Double */ \
    X(ANDPD, 0x96)  /* Bitwise AND Packed Double */ \
    X(ORPD, 0x97)  /* Bitwise OR Packed Double */ \
    X(XORPD, 0x98)  /* Bitwise XOR Packed Double */ \
    X(CMPPD, 0x99)  /* Compare Packed Double */ \
    X(MOVSB, 0x9A) \
    X(MOVSW, 0x9B) \
    X(MOVSD, 0x9C) \
    X(STOSB, 0x9D) \
    X(STOSW, 0x9E) \
    X(STOSD, 0x9F) \
    /* 0xA0-0xAF */ \
    X(FLD, 0xA0)  /* Load floating point value */ \
    X(FST, 0xA1)  /* Store floating point value */ \
    X(FSTP, 0xA2)  /* Store floating point value and pop */ \
    X(FILD, 0xA3)  /* Load integer as floating point */ \
    X(FIST, 0xA4)  /* Store floating point as integer */ \
    X(FISTP, 0xA5)  /* Store floating point as integer and pop */ \
    X(FADD, 0xA6)  /* Floating point add */ \
    X(FSUB, 0xA7)  /* Floating point subtract */ \
    X(FMUL, 0xA8)  /* Floating point multiply */ \
    X(FDIV, 0xA9)  /* Floating point divide */ \
    X(FSIN, 0xAA)  /* Floating point sine */ \
    X(FCOS, 0xAB)  /* Floating point cosine */ \
    X(FTAN, 0xAC)  /* Floating point tangent */ \
    X(FSQRT, 0xAD)  /* Floating point square root */ \
    X(FABS, 0xAE)  /* Floating point absolute value */ \
    X(FCHS, 0xAF)  /* Floating point change sign */ \
    /* 0xB0-0xBF */ \
    X(FINIT, 0xB0)  /* Initialize FPU */ \
    X(FCLEX, 0xB1)  /* Clear exceptions */ \
    X(FSTCW, 0xB2)  /* Store control word */ \
    X(FLDCW, 0xB3)  /* Load control word */ \
    X(FSTSW, 0xB4)  /* Store status word */ \
    X(FCOMPP, 0xB5)  /* Compare and pop twice */ \
    X(FUCOMPP, 0xB6)  /* Unordered compare and pop twice */ \
    X(LODSB, 0xB7) \
    X(LODSW, 0xB8) \
    X(LODSD, 0xB9) \
    X(BT, 0xBA) \
    X(BTS, 0xBB) \
    X(BTR, 0xBC) \
    X(BTC, 0xBD) \
    X(CMPXCHG, 0xBE) \
    X(XADD, 0xBF) \
    /* 0xC0-0xCF */ \
    X(VADDPS, 0xC0)  /* AVX Add Packed Single */ \
    X(VSUBPS, 0xC1)  /* AVX Subtract Packed Single */ \
    X(VMULPS, 0xC2)  /* AVX Multiply Packed Single */ \
    X(VDIVPS, 0xC3)  /* AVX Divide Packed Single */ \
    X(VSQRTPS, 0xC4)  /* AVX Square Root Packed Single */ \
    X(VMAXPS, 0xC5)  /* AVX Maximum Packed Single */ \
    X(VMINPS, 0xC6)  /* AVX Minimum Packed Single */ \
    X(VANDPS, 0xC7)  /* AVX Bitwise AND Packed Single */ \
    X(VORPS, 0xC8)  /* AVX Bitwise OR Packed Single */ \
    X(VXORPS, 0xC9)  /* AVX Bitwise XOR Packed Single */ \
    X(VADDPD, 0xCA)  /* AVX Add Packed Double */ \
    X(VSUBPD, 0xCB)  /* AVX Subtract Packed Double */ \
    X(VMULPD, 0xCC)  /* AVX Multiply Packed Double */ \
    X(INT, 0xCD)  /* Software interrupt (syscall) */ \
    X(VDIVPD, 0xCE)  /* AVX Divide Packed Double (moved from 0xCD) */ \
    X(IRET, 0xCF)  /* Interrupt return */ \
    /* 0xD0-0xDF */ \
    X(VMINPD, 0xD0)  /* AVX Minimum Packed Double */ \
    X(VANDPD, 0xD1)  /* AVX Bitwise AND Packed Double */ \
    X(VORPD, 0xD2)  /* AVX Bitwise OR Packed Double */ \
    X(VXORPD, 0xD3)  /* AVX Bitwise XOR Packed Double */ \
    X(VMAXPD, 0xDC)  /* AVX Maximum Packed Double */ \
    X(VSQRTPD, 0xDD)  /* AVX Square Root Packed Double */ \
    X(VADD, 0xD4)  /* Vector Add (R0-R3 + R4-R7 → R0-R3) */ \
    X(VMUL, 0xD5)  /* Vector Multiply (R0-R3 * R4-R7 → R0-R3) */ \
    X(VDOT, 0xD6)  /* Vector Dot Product (R0-R3 • R4-R7 → R0) */ \
    X(VMAX, 0xD7)  /* Vector Maximum (max(R0-R3) → R0) */ \
    X(VBROADCAST, 0xD8)  /* Vector Broadcast (R0 → R4-R7) */ \
    X(VCMPGT, 0xD9)  /* Vector Compare Greater Than (R0-R3 > R4-R7 → R0-R3) */ \
    X(PACKB, 0xDA)  /* Pack Bytes (R0-R3 → R4 as 32-bit) */ \
    X(UNPACKB, 0xDB)  /* Unpack Bytes (R4 → R0-R3) */ \
    X(LEA_RODATA, 0xDE)  /* reg ← address of rodata blob at imm32 (native only; VM: reg=0) */ \
    X(WIDE, 0xDF)  /* Prefix: next LOAD/STORE/SWAP accesses a 4-byte LE dword */ \
    /* 0xE0-0xEF */ \
    X(MOVQ, 0xE0)  /* Move Quadword */ \
    X(PADDB, 0xE1)  /* Add Packed Bytes */ \
    X(PADDW, 0xE2)  /* Add Packed Words */ \
    X(PADDD, 0xE3)  /* Add Packed Doublewords */ \
    X(PSUBB, 0xE4)  /* Subtract Packed Bytes */ \
    X(PSUBW, 0xE5)  /* Subtract Packed Words */ \
    X(PSUBD, 0xE6)  /* Subtract Packed Doublewords */ \
    X(PCMPEQB, 0xE7)  /* Compare Packed Bytes for Equality */ \
    X(PCMPEQW, 0xE8)  /* Compare Packed Words for Equality */ \
    X(PCMPEQD, 0xE9)  /* Compare Packed Doublewords for Equality */ \
    X(EMMS, 0xEA)  /* Empty MMX State */ \
    /* 0xF0-0xFF */ \
    X(CLI, 0xFA)  /* Clear interrupt flag */ \
    X(STI, 0xFB)  /* Set interrupt flag */ \
    /* 0xE0-0xEF */ \
    X(SETZ, 0xEB) \
    X(SETNZ, 0xEC) \
    X(SETC, 0xED) \
    X(SETNC, 0xEE) \
    X(SETO, 0xEF) \
    /* 0xF0-0xFF */ \
    X(SETNO, 0xF0) \
    X(SETS, 0xF1) \
    X(SETNS, 0xF2) \
    X(SETG, 0xF3) \
    X(SETGE, 0xF4) \
    X(SETL, 0xF5) \
    X(SETLE, 0xF6) \
    X(XCHG, 0xF7) \
    X(BSWAP, 0xF8) \
    X(MOVSX, 0xF9) \
    X(MOVZX, 0xFC) \
    X(CMOVA, 0xFD) \
    X(CMOVBE, 0xFE) \
    X(HALT, 0xFF)  /* Halt execution */ \

// end of DEMI_OPCODE_TABLE

// The canonical enum. Consumers qualify entries as demi::isa::Opcode::NAME.
#define DEMI_ISA_ENUM_ROW(name, value) name = value,
enum class Opcode : uint8_t {
    DEMI_OPCODE_TABLE(DEMI_ISA_ENUM_ROW)
};
#undef DEMI_ISA_ENUM_ROW

// Every byte value must be assigned exactly once. A typo that reuses a
// value fails the build here instead of silently misassembling programs.
#define DEMI_ISA_VALUE_ROW(name, value) value,
constexpr std::array<uint8_t, 256> k_opcode_values = {
    DEMI_OPCODE_TABLE(DEMI_ISA_VALUE_ROW)
};
#undef DEMI_ISA_VALUE_ROW

constexpr bool opcode_table_has_no_duplicate_values() {
    for (std::size_t i = 0; i < k_opcode_values.size(); ++i)
        for (std::size_t j = i + 1; j < k_opcode_values.size(); ++j)
            if (k_opcode_values[i] == k_opcode_values[j]) return false;
    return true;
}
static_assert(opcode_table_has_no_duplicate_values(),
              "duplicate opcode byte value in DEMI_OPCODE_TABLE");

// Bytecode artifact format version. Bump when opcode numbering changes
// meaning (renumber, repurpose, or remove an encoding); adding a brand-new
// opcode to a formerly-unassigned byte value does NOT require a bump.
// Persisted .hex artifacts embed this in their header (see main.cpp's
// load_program_file / hex writers); the loader rejects mismatches instead
// of misinterpreting the stream.
constexpr uint8_t k_isa_version = 1;

// Bytecode container format
// -------------------------
// Persisted bytecode (.hex artifacts) carries an 8-byte header so a file
// outliving the toolchain that wrote it is identified and version-checked
// instead of misinterpreted as instructions:
//
//   offset  size  field
//   0       4     magic  'D','B','C','1' (Demi Bytecode Container, rev 1)
//   4       1     format version (k_isa_version at write time)
//   5       1     flags (bit 0 set = payload needs the VM's 64-bit mode)
//   6       4     payload size, little-endian u32
//   10..          payload (raw bytecode; entry point is payload byte 0)
//
// A file whose first byte is not 'D' is a legacy raw image (pre-container);
// unpack_bytecode passes it through unchanged so old artifacts keep loading.

inline constexpr char k_bytecode_magic[4] = {'D', 'B', 'C', '1'};
constexpr size_t k_bytecode_header_size = 10;
constexpr uint8_t k_bytecode_flag_64bit = 0x01;

// Wrap raw bytecode in the container header. Returns header + payload.
inline std::vector<uint8_t> pack_bytecode(const std::vector<uint8_t>& payload,
                                          bool needs_64bit) {
    std::vector<uint8_t> out;
    out.reserve(payload.size() + k_bytecode_header_size);
    for (char c : k_bytecode_magic) out.push_back(static_cast<uint8_t>(c));
    out.push_back(k_isa_version);
    out.push_back(needs_64bit ? k_bytecode_flag_64bit : 0);
    const uint32_t size = static_cast<uint32_t>(payload.size());
    out.push_back(static_cast<uint8_t>(size & 0xFF));
    out.push_back(static_cast<uint8_t>((size >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>((size >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((size >> 24) & 0xFF));
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
}

// Validate and strip the container header. Legacy raw images (no magic)
// pass through untouched; container files are checked for magic, version,
// declared size, and trailing-byte consistency. On a version mismatch or
// truncated payload, returns false and sets `error`.
//
// When `info` is non-null it reports the container's mode flag (byte 5:
// bit 0 set = payload needs the VM's 64-bit mode) and whether a container
// was present at all. The CLI loader feeds this into VM mode selection
// (G2): explicit -x86/-x64 override, container flag next, 64-bit default.
struct UnpackInfo {
    bool had_container = false;
    bool needs_64bit = false;
};

inline bool unpack_bytecode(std::vector<uint8_t>& image, std::string* error = nullptr,
                            UnpackInfo* info = nullptr) {
    if (info) *info = UnpackInfo{};
    auto fail = [&](const std::string& msg) {
        if (error) *error = msg;
        return false;
    };
    if (image.size() < 4 ||
        image[0] != static_cast<uint8_t>(k_bytecode_magic[0]) ||
        image[1] != static_cast<uint8_t>(k_bytecode_magic[1]) ||
        image[2] != static_cast<uint8_t>(k_bytecode_magic[2]) ||
        image[3] != static_cast<uint8_t>(k_bytecode_magic[3])) {
        return true;  // legacy raw image: nothing to strip
    }
    if (info) info->had_container = true;
    if (image.size() < k_bytecode_header_size) {
        return fail("bytecode container truncated: " + std::to_string(image.size()) +
                    " bytes, header needs " + std::to_string(k_bytecode_header_size));
    }
    const uint8_t version = image[4];
    if (version != k_isa_version) {
        return fail("bytecode container version " + std::to_string(version) +
                    " not supported by this engine (expects " +
                    std::to_string(k_isa_version) +
                    "); re-assemble from source");
    }
    if (info) info->needs_64bit = (image[5] & k_bytecode_flag_64bit) != 0;
    const uint32_t payload_size = static_cast<uint32_t>(image[6]) |
                                  (static_cast<uint32_t>(image[7]) << 8) |
                                  (static_cast<uint32_t>(image[8]) << 16) |
                                  (static_cast<uint32_t>(image[9]) << 24);
    const size_t available = image.size() - k_bytecode_header_size;
    if (payload_size != available) {
        return fail("bytecode container size mismatch: header declares " +
                    std::to_string(payload_size) + " payload bytes, file holds " +
                    std::to_string(available));
    }
    image.erase(image.begin(), image.begin() + k_bytecode_header_size);
    return true;
}

} // namespace isa
} // namespace demi
