#include "pushex.hpp"
#include "../cpu.hpp"
#include "../cpu_flags.hpp"
#include "../../debug/debug_handler.hpp"
#include <fmt/core.h>

void handle_pushex(CPU& cpu, const std::vector<uint8_t>& program, bool& running) {
    uint32_t pc = cpu.get_pc();

    if (pc + 1 < program.size()) {
        uint8_t reg = program[pc + 1];

        Logging::DebugHandler::instance().report(Logging::DebugCategory::CPU_STACK,
            fmt::format("[PC=0x{:04X}] [PUSHEX] Pushing R{} onto the stack",
            pc, static_cast<int>(reg)), Logging::DebugLevel::DETAIL);

        // Always validated: stack_limit_ is the user-configurable overflow
        // threshold (set_stack_limit).
        if (!cpu.validate_stack_push(4)) {
            running = false;
            throw CPUException("Stack overflow during PUSHEX");
        }

        uint32_t value = static_cast<uint32_t>(
            cpu.get_register_64(static_cast<Register>(reg)) & 0xFFFFFFFFU);

        cpu.set_sp(cpu.get_sp() - 4);
        // Sync only SP to legacy R4 (don't overwrite other legacy registers)
        cpu.get_registers()[4] = cpu.get_sp();
        cpu.write_mem32(cpu.get_sp(), value);
        cpu.set_pc(pc + 2);
    } else {
        running = false;
    }

    cpu.print_state("PUSHEX");
}
