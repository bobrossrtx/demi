#include "mulex.hpp"
#include "../cpu.hpp"
#include "../cpu_flags.hpp"
#include "../../debug/debug_handler.hpp"
#include <fmt/core.h>

void handle_mulex(CPU& cpu, const std::vector<uint8_t>& program, bool& running) {
    uint32_t pc = cpu.get_pc();

    if (pc + 2 < program.size()) {
        uint8_t reg1 = program[pc + 1];
        uint8_t reg2 = program[pc + 2];

        Logging::DebugHandler::instance().report(Logging::DebugCategory::CPU_EXECUTION,
            fmt::format("[PC=0x{:04X}] [MULEX] Multiplying extended registers {} and {}",
            pc, reg1, reg2), Logging::DebugLevel::DETAIL);

        uint64_t value1 = cpu.get_register_64(static_cast<Register>(reg1));
        uint64_t value2 = cpu.get_register_64(static_cast<Register>(reg2));

#if defined(__GNUC__) || defined(__clang__)
        #pragma GCC diagnostic push
        #pragma GCC diagnostic ignored "-Wpedantic"
        __extension__ unsigned __int128 result128 = static_cast<unsigned __int128>(value1) *
                                      static_cast<unsigned __int128>(value2);
        uint64_t result = static_cast<uint64_t>(result128);
        bool overflow = (result128 >> 64) != 0;
        #pragma GCC diagnostic pop
#else
        uint64_t result = value1 * value2;
        bool overflow = value1 != 0 && result / value1 != value2;
#endif

        uint32_t flags = cpu.get_flags();
        flags &= ~(FLAG_ZERO | FLAG_SIGN | FLAG_CARRY | FLAG_OVERFLOW);
        if (result == 0) flags |= FLAG_ZERO;
        if (result >> 63) flags |= FLAG_SIGN;
        if (overflow) {
            flags |= FLAG_CARRY;
            flags |= FLAG_OVERFLOW;
        }
        cpu.set_flags(flags);

        cpu.set_register_64(static_cast<Register>(reg1), result);

        Logging::DebugHandler::instance().report(Logging::DebugCategory::CPU_EXECUTION,
            fmt::format("[PC=0x{:04X}] [MULEX] Result: 0x{:016X} = 0x{:016X} * 0x{:016X}",
            pc, result, value1, value2), Logging::DebugLevel::DETAIL);

        cpu.set_pc(pc + 3); // Advance past opcode and two register operands
    } else {
        running = false;
    }

    cpu.print_state("MULEX");
}
