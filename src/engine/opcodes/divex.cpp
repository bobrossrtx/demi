#include "divex.hpp"
#include "../cpu.hpp"
#include "../cpu_flags.hpp"
#include "../../debug/debug_handler.hpp"
#include "../../debug/error_handler.hpp"
#include <fmt/core.h>

void handle_divex(CPU& cpu, const std::vector<uint8_t>& program, bool& running) {
    uint32_t pc = cpu.get_pc();

    if (pc + 2 < program.size()) {
        uint8_t reg1 = program[pc + 1];
        uint8_t reg2 = program[pc + 2];

        Logging::DebugHandler::instance().report(Logging::DebugCategory::CPU_EXECUTION,
            fmt::format("[PC=0x{:04X}] [DIVEX] Dividing extended registers {} and {}",
            pc, reg1, reg2), Logging::DebugLevel::DETAIL);

        uint64_t value1 = cpu.get_register_64(static_cast<Register>(reg1));
        uint64_t value2 = cpu.get_register_64(static_cast<Register>(reg2));

        if (value2 == 0) {
            std::string context = fmt::format("R{} = {}, R{} = 0", reg1, value1, reg2);
            std::string message = "Division by zero: attempted to divide by register with value 0";
            Logging::ErrorHandler::instance().report_runtime(
                Logging::ErrorCode::CPU_DIVISION_BY_ZERO, message, cpu.get_pc(), context);
            // Raise exception vector 0x00 so a guest-installed IVT handler can
            // run; matches handle_div/handle_div64 behavior.
            cpu.get_interrupt_controller().trigger_exception(
                DemiEngine_Interrupts::CPUException::DIVIDE_BY_ZERO);
            cpu.set_pc(pc + 3);
            throw CPUException(message);
        }

        uint64_t quotient = value1 / value2;
        uint64_t remainder = value1 % value2;
        cpu.set_register_64(static_cast<Register>(reg1), quotient);
        // Remainder in R2 (RDX), matching x86 DIV behavior
        cpu.set_register_64(static_cast<Register>(2), remainder);

        uint32_t flags = cpu.get_flags();
        flags &= ~(FLAG_ZERO | FLAG_SIGN | FLAG_CARRY | FLAG_OVERFLOW);
        if (quotient == 0) flags |= FLAG_ZERO;
        if (static_cast<int64_t>(quotient) < 0) flags |= FLAG_SIGN;
        cpu.set_flags(flags);

        Logging::DebugHandler::instance().report(Logging::DebugCategory::CPU_REGISTERS,
            fmt::format("[PC=0x{:04X}] [DIVEX] R{}: {} / {} = {} (remainder in RDX: {})",
            pc, reg1, value1, value2, quotient, remainder), Logging::DebugLevel::DETAIL);

        cpu.set_pc(pc + 3);
    } else {
        running = false;
    }

    cpu.print_state("DIVEX");
}
