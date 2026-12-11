#pragma once
#include <cstdint>

#include "cpu.hpp"

// CPU Flag definitions
constexpr uint32_t FLAG_ZERO = 1 << 0;
constexpr uint32_t FLAG_SIGN = 1 << 1;
constexpr uint32_t FLAG_CARRY = 1 << 2;
constexpr uint32_t FLAG_OVERFLOW = 1 << 3;
constexpr uint32_t FLAG_DIRECTION = 1 << 4;
constexpr uint32_t FLAG_INTERRUPT = 1 << 5;

// ---------------------------------------------------------------------------
// Shared mode-aware flag setters (G3a).
//
// These encode the VM's exact arithmetic flag semantics -- the same rules
// the inlined hot path and the consolidated handlers have always applied --
// so that every execution path (hot dispatcher, fallback dispatcher,
// consolidated handlers, instruction fusion) leaves byte-identical flags.
// `result` is the UNMASKED arithmetic result; the helpers derive the
// operand width from the CPU's current mode.
// ---------------------------------------------------------------------------

// Z/S from the masked result; C on width overflow; O on signed overflow
// (operands same sign, result different). ADD family.
inline void set_add_flags(CPU& cpu, uint64_t val1, uint64_t val2, uint64_t result) {
    const uint64_t mask = cpu.get_operand_mask();
    const uint64_t masked = result & mask;
    const bool w32 = cpu.is_32bit_mode();

    uint32_t flags = cpu.get_flags();
    if (masked == 0) flags |= FLAG_ZERO; else flags &= ~FLAG_ZERO;

    const bool carry = w32 ? (result > 0xFFFFFFFF) : (result < val1);
    if (carry) flags |= FLAG_CARRY; else flags &= ~FLAG_CARRY;

    const uint64_t sign_bit = w32 ? 0x80000000ULL : 0x8000000000000000ULL;
    const bool s1 = (val1 & sign_bit) != 0;
    const bool s2 = (val2 & sign_bit) != 0;
    const bool sr = (masked & sign_bit) != 0;
    if ((s1 == s2) && (s1 != sr)) flags |= FLAG_OVERFLOW; else flags &= ~FLAG_OVERFLOW;

    if (sr) flags |= FLAG_SIGN; else flags &= ~FLAG_SIGN;
    cpu.set_flags(flags);
}

// Z/S from the masked result; C on borrow; O when operand signs differ and
// the result sign differs from the minuend. SUB family (SUB and CMP).
inline void set_sub_flags(CPU& cpu, uint64_t val1, uint64_t val2, uint64_t result) {
    const uint64_t mask = cpu.get_operand_mask();
    const uint64_t masked = result & mask;
    const bool w32 = cpu.is_32bit_mode();

    uint32_t flags = cpu.get_flags();
    if (masked == 0) flags |= FLAG_ZERO; else flags &= ~FLAG_ZERO;

    const bool borrow = w32 ? (static_cast<uint32_t>(val1) < static_cast<uint32_t>(val2))
                            : (val1 < val2);
    if (borrow) flags |= FLAG_CARRY; else flags &= ~FLAG_CARRY;

    const uint64_t sign_bit = w32 ? 0x80000000ULL : 0x8000000000000000ULL;
    const bool s1 = (val1 & sign_bit) != 0;
    const bool s2 = (val2 & sign_bit) != 0;
    const bool sr = (masked & sign_bit) != 0;
    if ((s1 != s2) && (s1 != sr)) flags |= FLAG_OVERFLOW; else flags &= ~FLAG_OVERFLOW;

    if (sr) flags |= FLAG_SIGN; else flags &= ~FLAG_SIGN;
    cpu.set_flags(flags);
}

// Bitwise logic (AND/OR/XOR): Z updated, C/O cleared, S left unchanged --
// matching the consolidated handlers' historical behavior.
inline void set_logic_flags(CPU& cpu, uint64_t masked_result) {
    uint32_t flags = cpu.get_flags();
    if (masked_result == 0) flags |= FLAG_ZERO; else flags &= ~FLAG_ZERO;
    flags &= ~FLAG_CARRY;
    flags &= ~FLAG_OVERFLOW;
    cpu.set_flags(flags);
}

// MUL: Z from the masked result, C/O set when the product exceeds the
// operand width (upper half non-zero), S left unchanged -- matching the
// consolidated handler.
inline void set_mul_flags(CPU& cpu, uint64_t result) {
    const uint64_t mask = cpu.get_operand_mask();
    const uint64_t masked = result & mask;
    const bool width_overflow = cpu.is_32bit_mode() ? (result > 0xFFFFFFFF)
                                                    : (result > 0xFFFFFFFFFFFFFFFFULL);

    uint32_t flags = cpu.get_flags();
    if (masked == 0) flags |= FLAG_ZERO; else flags &= ~FLAG_ZERO;
    if (width_overflow) {
        flags |= FLAG_CARRY;
        flags |= FLAG_OVERFLOW;
    } else {
        flags &= ~FLAG_CARRY;
        flags &= ~FLAG_OVERFLOW;
    }
    cpu.set_flags(flags);
}
