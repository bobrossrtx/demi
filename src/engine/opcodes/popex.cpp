#include "popex.hpp"
#include "../cpu.hpp"
#include "../cpu_flags.hpp"
#include "../../debug/debug_handler.hpp"
#include <fmt/core.h>

void handle_popex(CPU& cpu, const std::vector<uint8_t>& program, bool& running) {
    uint32_t pc = cpu.get_pc();

    if (pc + 1 < program.size()) {
        uint8_t reg = program[pc + 1];

        if (!cpu.validate_stack_pop(4)) {
            running = false;
            throw CPUException("Stack underflow during POPEX");
        }

        uint32_t value = cpu.read_mem32(cpu.get_sp());
        cpu.set_register_64(static_cast<Register>(reg), value);
        cpu.set_sp(cpu.get_sp() + 4);
        // Sync only SP to legacy R4 (don't overwrite other legacy registers)
        cpu.get_registers()[4] = cpu.get_sp();

        Logging::DebugHandler::instance().report(Logging::DebugCategory::CPU_STACK,
            fmt::format("[PC=0x{:04X}] [POPEX] Popped 0x{:08X} into R{}",
            pc, value, static_cast<int>(reg)), Logging::DebugLevel::DETAIL);

        cpu.set_pc(pc + 2);
    } else {
        running = false;
    }

    cpu.print_state("POPEX");
}
