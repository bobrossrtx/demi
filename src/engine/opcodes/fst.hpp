#pragma once
#include "../cpu.hpp"
#include "../../assembler/opcodes.hpp"
#include "../../debug/debug_handler.hpp"
#include "../safe_memcpy.hpp"
#include <fmt/format.h>

void handle_FST(CPU& cpu, const std::vector<uint8_t>& program, bool& running) {
    // FST - Store floating point value from ST(0) to destination
    // Format: FST <destination>
    // Does NOT pop the stack (ST(0) remains)
    
    if (cpu.get_pc() + 1 >= program.size()) {
        running = false;
        return;
    }
    
    uint8_t operand_type = program[cpu.get_pc() + 1];
    cpu.set_pc(cpu.get_pc() + 2); // Skip opcode and operand type
    
    Logging::DebugHandler::instance().report(Logging::DebugCategory::CPU_EXECUTION, fmt::format("[PC=0x{:04X}] [FST] operand_type=0x{:02X}", cpu.get_pc() - 2, operand_type), Logging::DebugLevel::DETAIL);
    
    // Get value from ST(0)
    double value = cpu.fpu_peek(0);
    
    // Mode-aware address size
    constexpr size_t addr_size = 4;  // encoded address width: imm32, mode-invariant (G2)
    
    switch (operand_type) {
        case 0x00: {
            // FST to memory (32-bit float)
            if (cpu.get_pc() + addr_size > program.size()) {
                running = false;
                return;
            }
            
            uint64_t addr = cpu.read_address_from_program(program, cpu.get_pc());
            cpu.set_pc(cpu.get_pc() + addr_size);
            
            // Convert double to 32-bit float
            float float_val = static_cast<float>(value);
            uint32_t raw_float = safe_bitcast<uint32_t>(float_val);
            
            // Write to memory
            cpu.write_mem32(addr, raw_float);
            Logging::DebugHandler::instance().report(Logging::DebugCategory::CPU_EXECUTION, fmt::format("[FST] Stored float {} to addr 0x{:04X}", float_val, addr), Logging::DebugLevel::DETAIL);
            break;
        }
        
        case 0x01: {
            // FST to memory (64-bit double)
            if (cpu.get_pc() + addr_size > program.size()) {
                running = false;
                return;
            }
            
            uint64_t addr = cpu.read_address_from_program(program, cpu.get_pc());
            cpu.set_pc(cpu.get_pc() + addr_size);
            
            // Convert double to raw bytes
            uint64_t raw_double = safe_bitcast<uint64_t>(value);
            
            // Write to memory (little-endian)
            cpu.write_mem32(addr, static_cast<uint32_t>(raw_double & 0xFFFFFFFF));
            cpu.write_mem32(addr + 4, static_cast<uint32_t>(raw_double >> 32));
            Logging::DebugHandler::instance().report(Logging::DebugCategory::CPU_EXECUTION, fmt::format("[FST] Stored double {} to addr 0x{:04X}", value, addr), Logging::DebugLevel::DETAIL);
            break;
        }
        
        case 0x02: {
            // FST ST(i) - copy ST(0) to ST(i)
            if (cpu.get_pc() + 1 > program.size()) {
                running = false;
                return;
            }
            
            uint8_t st_index = program[cpu.get_pc()];
            cpu.set_pc(cpu.get_pc() + 1);
            
            if (st_index > 7) {
                Logging::DebugHandler::instance().report(Logging::DebugCategory::CPU_EXECUTION, fmt::format("[FST] Invalid ST register index: {}", st_index), Logging::DebugLevel::CRITICAL);
                running = false;
                return;
            }
            
            cpu.fpu_store(st_index, value);
            Logging::DebugHandler::instance().report(Logging::DebugCategory::CPU_EXECUTION, fmt::format("[FST] Copied ST(0) = {} to ST({})", value, st_index), Logging::DebugLevel::DETAIL);
            break;
        }
        
        default:
            Logging::DebugHandler::instance().report(Logging::DebugCategory::CPU_EXECUTION, fmt::format("[FST] Unknown operand type: 0x{:02X}", operand_type), Logging::DebugLevel::CRITICAL);
            running = false;
            break;
    }
    
    cpu.print_state("FST");
}