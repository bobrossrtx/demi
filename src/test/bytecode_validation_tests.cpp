#include "test_framework.hpp"
#include "../isa/encoding.hpp"
#include "../engine/cpu_registers.hpp"
#include "../assembler/demi_assembler.hpp"

#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// G1 load-time bytecode validator tests.
//
// Each malformed class the validator rejects corresponds to a way the
// release-mode dispatcher would otherwise read out of bounds or fault at
// runtime. The fuzz cases mutate valid seeds and only assert the property
// that matters for untrusted input: validation terminates with a verdict
// and never crashes.
// ---------------------------------------------------------------------------

namespace {

using demi::isa::ValidationOptions;
using demi::isa::validate_bytecode;

// Append a little-endian imm32.
void append_imm32(std::vector<uint8_t>& v, uint32_t x) {
    v.push_back(static_cast<uint8_t>(x));
    v.push_back(static_cast<uint8_t>(x >> 8));
    v.push_back(static_cast<uint8_t>(x >> 16));
    v.push_back(static_cast<uint8_t>(x >> 24));
}

void expect_valid(const std::vector<uint8_t>& image, const ValidationOptions& opts,
                  const std::string& label) {
    std::string err;
    if (!validate_bytecode(image, opts, &err)) {
        throw AssertionFailure(label + ": expected valid, got: " + err);
    }
}

void expect_invalid(const std::vector<uint8_t>& image, const ValidationOptions& opts,
                    const std::string& label) {
    std::string err;
    if (validate_bytecode(image, opts, &err)) {
        throw AssertionFailure(label + ": expected rejection, but it validated");
    }
    if (err.empty()) {
        throw AssertionFailure(label + ": rejection without an error message");
    }
}

// LOAD_IMM R0, 42; HALT
std::vector<uint8_t> minimal_valid() {
    return {0x01, 0x00, 0x2A, 0x00, 0x00, 0x00, 0xFF};
}

// The isa/ layer restates the engine's register count (it must not include
// engine headers); pin the two together so a register-file change cannot
// silently desync the validator's bounds.
TEST_CASE(bytecode_validator_register_bound_matches_cpu, "bytecode_validation") {
    ctx.assert_eq(static_cast<size_t>(DemiEngine_Registers::TOTAL_REGISTERS),
                  demi::isa::k_bytecode_register_count,
                  "k_bytecode_register_count must equal TOTAL_REGISTERS");
}

TEST_CASE(bytecode_validator_accepts_valid_families, "bytecode_validation") {
    // Layout: NOP | LOAD_IMM | ADD | JMP->halt | data | CALL->sub | HALT
    //         | INC R1; RET
    std::vector<uint8_t> img;
    img.push_back(0x00);                                    // NOP (0)
    img.push_back(0x01); img.push_back(0x01); append_imm32(img, 7);  // LOAD_IMM R1, 7
    img.push_back(0x02); img.push_back(0x01); img.push_back(0x00);   // ADD R1, R0
    size_t jmp_pos = img.size();                            // 10
    img.push_back(0x05); append_imm32(img, 0);              // JMP (target patched)
    img.push_back('H'); img.push_back('i'); img.push_back('!');      // data
    size_t call_pos = img.size();                           // 18
    img.push_back(0x1A); append_imm32(img, 0);              // CALL (target patched)
    img.push_back(0xFF);                                    // HALT at 23 (return site)
    img.push_back(0x12); img.push_back(0x01);               // INC R1 at 24
    img.push_back(0x1B);                                    // RET at 26
    img[jmp_pos + 1] = static_cast<uint8_t>(call_pos + 5);  // JMP -> HALT
    img[call_pos + 1] = static_cast<uint8_t>(call_pos + 6); // CALL -> INC
    expect_valid(img, {}, "valid families");
}

TEST_CASE(bytecode_validator_accepts_all_modes_and_prefixes, "bytecode_validation") {
    // 32-bit mode: LOAD R0, [imm32] is 6 bytes.
    std::vector<uint8_t> img32 = {0x06, 0x00};
    append_imm32(img32, 0x100);
    img32.push_back(0xFF);
    expect_valid(img32, {}, "LOAD 32-bit");

    // MODE64 then LOAD: the VM reads a 10-byte form; image provides it.
    std::vector<uint8_t> img64 = {0x71, 0x06, 0x00};
    for (int i = 0; i < 8; ++i) img64.push_back(0x00);
    img64.push_back(0xFF);
    expect_valid(img64, {}, "MODE64 + 10-byte LOAD");

    // Starting in 64-bit mode via the validation options.
    std::vector<uint8_t> img64b = {0x06, 0x00};
    for (int i = 0; i < 8; ++i) img64b.push_back(0x00);
    img64b.push_back(0xFF);
    ValidationOptions opt64;
    opt64.initial_64bit = true;
    expect_valid(img64b, opt64, "initial 64-bit LOAD");

    // WIDE + LOADR (the IR generator's local-access idiom).
    std::vector<uint8_t> wide = {0xDF, 0x41, 0x00, 0x05, 0xFF};
    expect_valid(wide, {}, "WIDE + LOADR");
}

TEST_CASE(bytecode_validator_rejects_truncated_operands, "bytecode_validation") {
    expect_invalid({0x01, 0x00, 0x2A, 0x00}, {}, "truncated LOAD_IMM");
    expect_invalid({0x05, 0x00, 0x00}, {}, "truncated JMP");
    expect_invalid({0x53, 0x00, 0x01, 0x02}, {}, "truncated LOAD_IMM64");
    expect_invalid({0x66, 0x00, 0x01, 0x02}, {}, "truncated LOADEX");
    expect_invalid({0x40, 0x10, 200, 0x01}, {}, "DB data past image end");
    // 64-bit mode reads 10 bytes for LOAD; 6 present -> truncated there.
    std::vector<uint8_t> short64 = {0x06, 0x00, 0x01, 0x02, 0x03, 0x04, 0xFF};
    ValidationOptions opt64;
    opt64.initial_64bit = true;
    expect_invalid(short64, opt64, "LOAD truncated in 64-bit mode");
}

TEST_CASE(bytecode_validator_rejects_out_of_range_registers, "bytecode_validation") {
    expect_invalid({0x01, 0xFF, 0x2A, 0x00, 0x00, 0x00, 0xFF}, {}, "LOAD_IMM reg 255");
    // 137 is the last valid index (MEMORY_BOTTOM); 138 is the first OOB one.
    expect_invalid({0x02, 0x8A, 0x00, 0xFF}, {}, "ADD reg 138");
    expect_invalid({0x08, 0x8A, 0xFF}, {}, "PUSH reg 138");
    expect_invalid({0x66, 0x8A, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08},
                   {}, "LOADEX reg 138 (raw vector index)");
    expect_invalid({0x42, 0x00, 0x8A, 0xFF}, {}, "THROW reg 138");
}

TEST_CASE(bytecode_validator_rejects_out_of_image_targets, "bytecode_validation") {
    expect_invalid({0x05, 0xFF, 0x00, 0x00, 0x00}, {}, "JMP past end");
    expect_invalid({0x1A, 0x10, 0x00, 0x00, 0x00, 0xFF}, {}, "CALL past end");
    // TRY_PUSH landing pad outside the image.
    expect_invalid({0x42, 0x01, 0xFF, 0x00, 0x00, 0x00, 0xFF}, {}, "TRY_PUSH pad past end");
}

TEST_CASE(bytecode_validator_rejects_unroutable_opcodes, "bytecode_validation") {
    // These assemble but no dispatch case routes to a handler; executing
    // them always raises CPUException.
    for (uint8_t op : {0x2E, 0x73, 0xC0, 0xCC, 0xD0, 0xDD, 0xE0, 0xEA}) {
        expect_invalid({op, 0xFF}, {}, "unroutable opcode");
    }
    // DEBUG sub-ops the exception family does not know.
    expect_invalid({0x42, 0x04, 0xFF}, {}, "unknown exception sub-op");
}

TEST_CASE(bytecode_validator_ignores_unreachable_bytes, "bytecode_validation") {
    // Data after HALT is never dispatched.
    expect_valid({0xFF, 0xC0, 0xE0, 0x66, 0x67}, {}, "data after HALT");
    // Data jumped over is never decoded.
    std::vector<uint8_t> img = {0x05};
    append_imm32(img, 8);          // JMP to 8
    img.push_back(0xC0);           // unreachable AVX byte
    img.push_back(0x01); img.push_back(0x00);
    append_imm32(img, 0x2A);       // LOAD_IMM R0, 42 at offset 8
    img.push_back(0xFF);
    expect_valid(img, {}, "data jumped over");
}

TEST_CASE(bytecode_validator_rejects_degenerate_images, "bytecode_validation") {
    expect_invalid({}, {}, "empty image");
    ValidationOptions bad_entry;
    bad_entry.entry = 10;
    expect_invalid(minimal_valid(), bad_entry, "entry outside image");
}

TEST_CASE(bytecode_validator_rep_and_fpu_variants, "bytecode_validation") {
    // REP + MOVSB consumes both bytes.
    expect_valid({0x2F, 0x9A, 0xFF}, {}, "REP MOVSB");
    // REP alone: 1 byte, next byte decodes independently.
    expect_valid({0x2F, 0xFF}, {}, "REP then HALT");
    // FLD mem form (6 bytes in 32-bit), imm form (10), ST(i) form (3).
    std::vector<uint8_t> fld_mem = {0xA0, 0x00, 0x00, 0x10, 0x00, 0x00, 0xFF};
    expect_valid(fld_mem, {}, "FLD mem");
    std::vector<uint8_t> fld_imm = {0xA0, 0x02, 0x00, 0x00, 0x00, 0x00,
                                    0x00, 0x00, 0x00, 0x00, 0xFF};
    expect_valid(fld_imm, {}, "FLD imm");
    expect_valid({0xA0, 0x03, 0x05, 0xFF}, {}, "FLD ST(5)");
    // Unknown FLD variant halts the VM; the trailing byte is never decoded.
    expect_valid({0xA0, 0x77, 0xC0}, {}, "FLD unknown variant halts");
    // FSTSW register form is 2 bytes; unknown variant halts without advancing.
    expect_valid({0xB4, 0x01, 0xFF}, {}, "FSTSW AX");
    expect_valid({0xB4, 0x77, 0xC0}, {}, "FSTSW unknown variant halts");
}

TEST_CASE(bytecode_validator_fuzz_mutated_payloads, "bytecode_validation") {
    // Seeds: a realistic .dem-compiled payload plus hand-built images that
    // together cover every encoding family.
    Assembler::DemiAssembler assembler;
    std::vector<uint8_t> dem_seed;
    {
        // Same shape as examples/demi/hello.dem: a real IR-generated image
        // with immediates, calls, WIDE-prefixed frame access and strings.
        const char* src =
            "#include Console = <stdlib.io>;\n"
            "pub fn main() -> i32 {\n"
            "    let x: i32 = 3;\n"
            "    let y: i32 = x * 7;\n"
            "    Console.print_i32(y);\n"
            "    return 0;\n"
            "}\n";
        auto bytes = assembler.assemble_string(src);
        if (!assembler.has_errors() && !bytes.empty()) dem_seed = bytes;
    }
    std::vector<std::vector<uint8_t>> seeds;
    seeds.push_back(minimal_valid());
    if (!dem_seed.empty()) seeds.push_back(dem_seed);
    seeds.push_back({0x71, 0x06, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                     0x00, 0x00, 0x2C, 0xFF});               // MODE64 + LOAD + SYSCALL
    seeds.push_back({0xDF, 0x41, 0x00, 0x05, 0x2F, 0x9A, 0xFF});
    seeds.push_back({0x1A, 0x07, 0x00, 0x00, 0x00, 0x42, 0x01,
                     0x0B, 0x00, 0x00, 0x00, 0xFF, 0x1B});   // CALL + TRY_PUSH + RET

    // Deterministic LCG so failures are reproducible.
    uint64_t rng = 0x9E3779B97F4A7C15ull;
    auto next = [&rng]() {
        rng = rng * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<uint32_t>(rng >> 33);
    };

    const uint32_t kIters = 20000;
    for (const auto& seed : seeds) {
        for (uint32_t i = 0; i < kIters; ++i) {
            std::vector<uint8_t> mutated = seed;
            const uint32_t kind = next() % 4;
            if (mutated.empty()) continue;
            switch (kind) {
                case 0:  // flip a byte
                    mutated[next() % mutated.size()] = static_cast<uint8_t>(next());
                    break;
                case 1:  // truncate
                    mutated.resize(1 + next() % mutated.size());
                    break;
                case 2:  // grow with garbage
                    mutated.push_back(static_cast<uint8_t>(next()));
                    break;
                case 3: {  // corrupt a register byte or target byte in-place
                    size_t pos = next() % mutated.size();
                    mutated[pos] = static_cast<uint8_t>(0x80 + (next() % 0x80));
                    break;
                }
            }
            ValidationOptions opts;
            opts.entry = (next() % 8 == 0) ? static_cast<uint32_t>(next() % 64) : 0;
            opts.initial_64bit = (next() % 2) == 1;
            std::string err;
            // The only contract: a verdict, no crash, no hang.
            validate_bytecode(mutated, opts, &err);
        }
    }
}

}  // namespace
