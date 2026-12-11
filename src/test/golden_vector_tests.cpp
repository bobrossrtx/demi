#include "test_framework.hpp"
#include "../engine/cpu.hpp"
#include "../engine/cpu_flags.hpp"
#include "../engine/opcodes/instruction_fusion.hpp"

#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// Golden-vector differential harness (G3b).
//
// Each golden program is small and ends IMMEDIATELY after the operation
// under test, so the operation's flags and register effects survive to the
// compared final state (a later instruction would overwrite them and hide
// divergence). Programs run four times: {fusion off, fusion on} x {32-bit,
// 64-bit initial mode}. Within each mode the FULL final machine state --
// both register arrays, RFLAGS, PC, and the whole memory image -- must be
// byte-identical between the fused and unfused dispatch paths.
//
// Programs with fusable patterns additionally assert that the fusion
// engine actually fired on the fused run: a pattern that silently stops
// matching would otherwise make the test pass vacuously.
//
// Mode-neutral programs (fixed-width encodings only) must additionally
// produce identical state in both initial modes.
//
// The threaded dispatcher is compiled in the normal build; the fallback
// switch dispatcher replaces it in the sanitize build, where this same
// test binary exercises that dispatch path too.
// ---------------------------------------------------------------------------

namespace {

struct GoldenState {
    std::vector<uint64_t> regs64;
    std::vector<uint32_t> regs32;
    uint32_t flags = 0;
    uint32_t pc = 0;
    std::vector<uint8_t> memory;
};

// Which fusion patterns fired during a run, by FusionPattern value.
struct FusionTally {
    uint64_t counts[static_cast<int>(InstructionFusion::FusionPattern::LOAD_IMM_STORE) + 1] = {};
    bool fired(InstructionFusion::FusionPattern p) const {
        return counts[static_cast<int>(p)] > 0;
    }
};

GoldenState run_program(const std::vector<uint8_t>& program, bool fusion_on, bool mode64,
                        FusionTally* tally_out) {
    // Deterministic fusion state for the run; always restore enabled so
    // other test categories inherit the engine default.
    if (fusion_on) {
        InstructionFusion::g_fusion_engine.enable();
    } else {
        InstructionFusion::g_fusion_engine.disable();
    }
    InstructionFusion::g_fusion_engine.reset_stats();

    CPU cpu(64 * 1024);
    cpu.reset();
    cpu.set_cpu_mode(mode64 ? CPUMode::MODE_64BIT : CPUMode::MODE_32BIT);
    cpu.execute(program, 0, 200000);

    if (tally_out) {
        const auto& stats = InstructionFusion::g_fusion_engine.get_stats();
        for (int i = 0; i <= static_cast<int>(InstructionFusion::FusionPattern::LOAD_IMM_STORE); ++i) {
            tally_out->counts[i] = stats.pattern_counts[i];
        }
    }

    GoldenState s;
    s.regs64 = cpu.get_registers_64();
    s.regs32 = cpu.get_registers();
    s.flags = cpu.get_flags();
    s.pc = cpu.get_pc();
    s.memory = cpu.get_memory();
    InstructionFusion::g_fusion_engine.enable();
    InstructionFusion::g_fusion_engine.reset_stats();
    return s;
}

void require_identical(const GoldenState& a, const GoldenState& b, const std::string& what) {
    if (a.pc != b.pc) {
        throw AssertionFailure(what + ": PC diverged (0x" +
                               fmt::format("{:X} vs {:X}", a.pc, b.pc) + ")");
    }
    if (a.flags != b.flags) {
        throw AssertionFailure(what + ": flags diverged (0x" +
                               fmt::format("{:X} vs {:X}", a.flags, b.flags) + ")");
    }
    if (a.regs64 != b.regs64) {
        for (size_t i = 0; i < a.regs64.size(); ++i) {
            if (a.regs64[i] != b.regs64[i]) {
                throw AssertionFailure(what + ": R" + std::to_string(i) + " diverged (0x" +
                                       fmt::format("{:X} vs {:X}", a.regs64[i], b.regs64[i]) + ")");
            }
        }
        throw AssertionFailure(what + ": 64-bit register file diverged");
    }
    if (a.regs32 != b.regs32) {
        throw AssertionFailure(what + ": legacy register file diverged");
    }
    if (a.memory != b.memory) {
        for (size_t i = 0; i < a.memory.size(); ++i) {
            if (a.memory[i] != b.memory[i]) {
                throw AssertionFailure(what + ": memory diverged at 0x" +
                                       fmt::format("{:X} ({:02X} vs {:02X})", i, a.memory[i], b.memory[i]));
            }
        }
        throw AssertionFailure(what + ": memory diverged");
    }
}

struct GoldenProgram {
    const char* name;
    std::vector<uint8_t> code;
    bool mode_neutral = false;   // also require 32-bit state == 64-bit state
    InstructionFusion::FusionPattern expect_fusion = InstructionFusion::FusionPattern::NONE;  // must fire on the fused run
};

void check_program(const GoldenProgram& p) {
    FusionTally t32{}, t64{};
    const GoldenState off32 = run_program(p.code, false, false, nullptr);
    const GoldenState on32 = run_program(p.code, true, false, &t32);
    const GoldenState off64 = run_program(p.code, false, true, nullptr);
    const GoldenState on64 = run_program(p.code, true, true, &t64);

    const std::string n = p.name;
    require_identical(off32, on32, std::string(n) + " [32-bit, fusion on vs off]");
    require_identical(off64, on64, std::string(n) + " [64-bit, fusion on vs off]");
    if (p.expect_fusion != InstructionFusion::FusionPattern::NONE) {
        if (!t32.fired(p.expect_fusion)) {
            throw AssertionFailure(std::string(n) + ": pattern never fired (32-bit run) -- "
                                   "the golden check is vacuous");
        }
        if (!t64.fired(p.expect_fusion)) {
            throw AssertionFailure(std::string(n) + ": pattern never fired (64-bit run) -- "
                                   "the golden check is vacuous");
        }
    }
    if (p.mode_neutral) {
        require_identical(off32, off64, std::string(n) + " [32-bit vs 64-bit]");
        require_identical(on32, on64, std::string(n) + " [32-bit vs 64-bit, fused]");
    }
}

void append_imm32(std::vector<uint8_t>& v, uint32_t x) {
    v.push_back(static_cast<uint8_t>(x));
    v.push_back(static_cast<uint8_t>(x >> 8));
    v.push_back(static_cast<uint8_t>(x >> 16));
    v.push_back(static_cast<uint8_t>(x >> 24));
}

void emit_load_imm(std::vector<uint8_t>& v, uint8_t reg, uint32_t imm) {
    v.push_back(0x01);
    v.push_back(reg);
    append_imm32(v, imm);
}

// LOAD_IMM64 reg, imm64 (10 bytes, width-neutral)
void emit_load_imm64(std::vector<uint8_t>& v, uint8_t reg, uint64_t imm) {
    v.push_back(0x53);
    v.push_back(reg);
    for (int i = 0; i < 8; ++i) v.push_back(static_cast<uint8_t>(imm >> (8 * i)));
}

void emit_halt(std::vector<uint8_t>& v) { v.push_back(0xFF); }

// ---------------------------------------------------------------------------
// Golden programs.
// ---------------------------------------------------------------------------

// 32-bit ADD that carries: fused (LOAD_IMM+ADD) vs unfused must agree on
// CARRY/OVERFLOW/SIGN/ZERO -- the exact G3a divergence.
GoldenProgram add_carry_32() {
    std::vector<uint8_t> c;
    emit_load_imm(c, 1, 7);                 // second operand (fused path uses it)
    emit_load_imm(c, 0, 0xFFFFFFFE);
    c.push_back(0x02); c.push_back(0x00); c.push_back(0x01);  // R0 += R1 -> carry
    emit_halt(c);
    return {"add_carry_32", c, /*mode_neutral=*/false, InstructionFusion::FusionPattern::LOAD_IMM_ADD};
}

// 64-bit ADD that carries only in 64-bit width (LOAD_IMM64 is not a fusion
// trigger, so the ADD runs unfused; parity only).
GoldenProgram add_carry_64() {
    std::vector<uint8_t> c;
    emit_load_imm64(c, 1, 0xFFFFFFFFFFFFFFFFULL);
    emit_load_imm64(c, 0, 0xFFFFFFFFFFFFFFFFULL);
    c.push_back(0x02); c.push_back(0x00); c.push_back(0x01);  // R0 += R1 -> 64-bit carry
    emit_halt(c);
    return {"add_carry_64", c};
}

// Signed overflow on ADD (same-sign operands, opposite-sign result).
GoldenProgram add_overflow_signed() {
    std::vector<uint8_t> c;
    emit_load_imm(c, 1, 1);
    emit_load_imm(c, 0, 0x7FFFFFFF);
    c.push_back(0x02); c.push_back(0x00); c.push_back(0x01);  // R0 += R1 -> OF
    emit_halt(c);
    return {"add_overflow_signed", c, false, InstructionFusion::FusionPattern::LOAD_IMM_ADD};
}

// SUB borrow.
GoldenProgram sub_borrow() {
    std::vector<uint8_t> c;
    emit_load_imm(c, 1, 5);
    emit_load_imm(c, 0, 3);
    c.push_back(0x03); c.push_back(0x00); c.push_back(0x01);  // R0 -= R1 -> borrow
    emit_halt(c);
    return {"sub_borrow", c, false, InstructionFusion::FusionPattern::LOAD_IMM_SUB};
}

// MUL with a non-zero upper half: C/O set, S stale.
GoldenProgram mul_wide() {
    std::vector<uint8_t> c;
    emit_load_imm(c, 1, 0x10000);
    emit_load_imm(c, 0, 0x10000);
    c.push_back(0x10); c.push_back(0x00); c.push_back(0x01);  // R0 *= R1
    emit_halt(c);
    return {"mul_wide", c, false, InstructionFusion::FusionPattern::LOAD_IMM_MUL};
}

// AND clears C/O and leaves S stale: parity with the fused logic path.
GoldenProgram logic_flags() {
    std::vector<uint8_t> c;
    // Give S something non-zero to be left stale from: ADD of negatives.
    emit_load_imm(c, 2, 0x80000000);
    emit_load_imm(c, 3, 0x80000000);
    c.push_back(0x02); c.push_back(0x02); c.push_back(0x03);  // R2 += R3 (S set)
    emit_load_imm(c, 1, 0x0F0F);
    emit_load_imm(c, 0, 0xFF00);
    c.push_back(0x14); c.push_back(0x00); c.push_back(0x01);  // AND
    emit_halt(c);
    return {"logic_flags", c, false, InstructionFusion::FusionPattern::LOAD_IMM_AND};
}

// LOAD_IMM + CMP: the fused CMP must produce the full SUB flag set.
GoldenProgram load_imm_cmp() {
    std::vector<uint8_t> c;
    emit_load_imm(c, 1, 9);
    emit_load_imm(c, 0, 5);
    c.push_back(0x0A); c.push_back(0x00); c.push_back(0x01);  // CMP R0, R1 (borrow + sign)
    emit_halt(c);
    return {"load_imm_cmp", c, /*mode_neutral=*/true, InstructionFusion::FusionPattern::LOAD_IMM_CMP};
}

// CMP + conditional branch: the branch decision AND the flag side effects.
// The CMP's dest must not be LOAD_IMM-fed, or the LOAD_IMM+CMP pattern
// consumes the compare before the CMP+Jcc pattern can match.
GoldenProgram cmp_branch_taken() {
    std::vector<uint8_t> c;
    emit_load_imm(c, 1, 5);
    emit_load_imm(c, 2, 5);
    c.push_back(0x04); c.push_back(0x00); c.push_back(0x02);  // MOV R0, R2
    c.push_back(0x0A); c.push_back(0x00); c.push_back(0x01);  // CMP R0, R1 (equal)
    c.push_back(0x0B); append_imm32(c, 30);                   // JZ 30 (taken)
    emit_load_imm(c, 3, 111);                                 // skipped when taken
    emit_halt(c);                                             // halt at 29
    emit_halt(c);                                             // halt at 30 (jump target)
    return {"cmp_branch_taken", c, /*mode_neutral=*/true, InstructionFusion::FusionPattern::CMP_JZ};
}

// INC + CMP: the fused CMP must overwrite every flag INC touches.
GoldenProgram inc_dec_cmp() {
    std::vector<uint8_t> c;
    emit_load_imm(c, 1, 3);
    emit_load_imm(c, 0, 0xFFFFFFFF);        // INC overflows 32 bits
    c.push_back(0x12); c.push_back(0x00);   // INC R0
    c.push_back(0x0A); c.push_back(0x00); c.push_back(0x01);  // CMP R0, R1
    emit_halt(c);
    return {"inc_dec_cmp", c, false, InstructionFusion::FusionPattern::INC_CMP};
}

// ADD + STORE: the fused store must keep the ADD flag set AND write memory.
// R0's initial value comes from LOAD_IMM64 so the LOAD_IMM+ADD pattern
// cannot consume the ADD before the ADD+STORE pattern matches.
GoldenProgram add_store() {
    std::vector<uint8_t> c;
    c.push_back(0x70);                      // MODE32: 6-byte STORE form
    emit_load_imm(c, 1, 7);
    emit_load_imm64(c, 0, 0xFFFFFFFE);
    c.push_back(0x02); c.push_back(0x00); c.push_back(0x01);  // R0 += R1 (carry)
    c.push_back(0x07); c.push_back(0x00); append_imm32(c, 0x0300);  // STORE R0 -> [0x300]
    emit_halt(c);
    return {"add_store", c, false, InstructionFusion::FusionPattern::ADD_STORE};
}

// LOAD + ADD and MOV + ADD fusion patterns. The NOP after the STORE gives
// the LOAD its own dispatch cycle: a successful fusion skips the fusion
// attempt for the immediately following instruction.
GoldenProgram load_mov_arith() {
    std::vector<uint8_t> c;
    c.push_back(0x70);                      // MODE32: 6-byte LOAD form
    emit_load_imm(c, 1, 3);
    emit_load_imm(c, 2, 0x40);
    c.push_back(0x07); c.push_back(0x02); append_imm32(c, 0x0300);  // STORE R2 -> [0x300]
    c.push_back(0x00);                                              // NOP (fusion needs a cycle)
    c.push_back(0x06); c.push_back(0x03); append_imm32(c, 0x0300);  // LOAD R3 <- [0x300]
    c.push_back(0x02); c.push_back(0x03); c.push_back(0x01);        // R3 += R1 (fused LOAD+ADD)
    c.push_back(0x00);                                              // NOP (same reason)
    c.push_back(0x04); c.push_back(0x04); c.push_back(0x03);        // MOV R4, R3
    c.push_back(0x02); c.push_back(0x04); c.push_back(0x01);        // R4 += R1 (fused MOV+ADD)
    emit_halt(c);
    return {"load_mov_arith", c, false, InstructionFusion::FusionPattern::LOAD_ADD};
}

// WIDE-prefixed LOADR/STORER with fusion deferred (the WIDE latch gates
// fusion): state parity between fused-enabled and disabled engines.
GoldenProgram wide_memory() {
    std::vector<uint8_t> c;
    c.push_back(0x70);                      // MODE32
    emit_load_imm(c, 5, 0x0400);
    emit_load_imm(c, 4, 0x01020304);
    c.push_back(0xDF); c.push_back(0x43); c.push_back(0x05); c.push_back(0x04);  // WIDE STORER [R5], R4
    c.push_back(0xDF); c.push_back(0x41); c.push_back(0x06); c.push_back(0x05);  // WIDE LOADR R6, [R5]
    emit_halt(c);
    return {"wide_memory", c};
}

// G2 mode-coverage pin: memory ops in 64-bit mode WITHOUT a MODE32 pin.
// Addresses are imm32 in every mode, so this program must produce the same
// final state whether the VM starts in 32-bit or 64-bit mode -- the exact
// property the old mode-dependent 8-byte address read broke.
GoldenProgram memory_in_64bit_mode() {
    std::vector<uint8_t> c;
    emit_load_imm(c, 1, 0x0200);            // buffer address
    emit_load_imm(c, 2, 0x40);
    c.push_back(0x07); c.push_back(0x02); append_imm32(c, 0x0300);  // STORE R2 -> [0x300]
    c.push_back(0x06); c.push_back(0x03); append_imm32(c, 0x0300);  // LOAD R3 <- [0x300]
    c.push_back(0x02); c.push_back(0x03); c.push_back(0x01);        // R3 += R1
    emit_load_imm(c, 4, 0x01020304);
    emit_load_imm(c, 5, 0x0400);
    c.push_back(0xDF); c.push_back(0x43); c.push_back(0x05); c.push_back(0x04);  // WIDE STORER [R5], R4
    c.push_back(0xDF); c.push_back(0x41); c.push_back(0x06); c.push_back(0x05);  // WIDE LOADR R6, [R5]
    emit_halt(c);
    return {"memory_in_64bit_mode", c, /*mode_neutral=*/true};
}

// CALL/RET with a return value: stack memory is part of the comparison.
GoldenProgram call_ret() {
    std::vector<uint8_t> c;
    emit_load_imm(c, 0, 6);
    c.push_back(0x1A); append_imm32(c, 30);   // CALL square
    emit_load_imm(c, 1, 10);
    c.push_back(0x1A); append_imm32(c, 30);   // CALL square
    emit_halt(c);                             // halt at 20
    while (c.size() < 30) c.push_back(0x00);  // NOP pad
    c.push_back(0x10); c.push_back(0x00); c.push_back(0x00);  // MUL R0, R0
    c.push_back(0x1B);                        // RET
    return {"call_ret", c, /*mode_neutral=*/true};
}

// Exception family: TRY_PUSH a landing pad, THROW unwinds into it, the pad
// GETOBJs the object and TRY_POPs. Marker registers prove the skipped code
// stayed skipped.
GoldenProgram exceptions() {
    std::vector<uint8_t> c;
    c.push_back(0x42); c.push_back(0x01); append_imm32(c, 40);  // TRY_PUSH pad@40
    emit_load_imm(c, 0, 111);                                   // exception object
    c.push_back(0x42); c.push_back(0x00); c.push_back(0x00);    // THROW R0
    emit_load_imm(c, 1, 222);                                   // must stay skipped
    emit_halt(c);                                               // must stay skipped
    while (c.size() < 40) c.push_back(0x00);                    // NOP pad to 40
    c.push_back(0x42); c.push_back(0x03); c.push_back(0x02);    // GETOBJ R2
    c.push_back(0x42); c.push_back(0x02);                       // TRY_POP
    emit_halt(c);
    return {"exceptions", c, /*mode_neutral=*/true};
}

TEST_CASE(golden_vector_add_carry_32, "golden_vector") { check_program(add_carry_32()); }
TEST_CASE(golden_vector_add_carry_64, "golden_vector") { check_program(add_carry_64()); }
TEST_CASE(golden_vector_add_overflow_signed, "golden_vector") { check_program(add_overflow_signed()); }
TEST_CASE(golden_vector_sub_borrow, "golden_vector") { check_program(sub_borrow()); }
TEST_CASE(golden_vector_mul_wide, "golden_vector") { check_program(mul_wide()); }
TEST_CASE(golden_vector_logic_flags, "golden_vector") { check_program(logic_flags()); }
TEST_CASE(golden_vector_load_imm_cmp, "golden_vector") { check_program(load_imm_cmp()); }
TEST_CASE(golden_vector_cmp_branch_taken, "golden_vector") { check_program(cmp_branch_taken()); }
TEST_CASE(golden_vector_inc_dec_cmp, "golden_vector") { check_program(inc_dec_cmp()); }
TEST_CASE(golden_vector_add_store, "golden_vector") { check_program(add_store()); }
TEST_CASE(golden_vector_load_mov_arith, "golden_vector") { check_program(load_mov_arith()); }
TEST_CASE(golden_vector_wide_memory, "golden_vector") { check_program(wide_memory()); }
TEST_CASE(golden_vector_memory_in_64bit_mode, "golden_vector") { check_program(memory_in_64bit_mode()); }
TEST_CASE(golden_vector_call_ret, "golden_vector") { check_program(call_ret()); }
TEST_CASE(golden_vector_exceptions, "golden_vector") { check_program(exceptions()); }

// One sweep over every program: a single gate for dispatch changes.
TEST_CASE(golden_vector_all_programs, "golden_vector") {
    for (const GoldenProgram& p :
         {add_carry_32(), add_carry_64(), add_overflow_signed(), sub_borrow(),
          mul_wide(), logic_flags(), load_imm_cmp(), cmp_branch_taken(),
          inc_dec_cmp(), add_store(), load_mov_arith(), wide_memory(),
          memory_in_64bit_mode(), call_ret(), exceptions()}) {
        check_program(p);
    }
}

}  // namespace
