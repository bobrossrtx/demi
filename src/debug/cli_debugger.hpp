#pragma once
#include <vector>
#include <cstdint>
#include <string>

// Interactive GDB-style command-line debugger for the Demi VM.
//
// Runs the guest on the consolidated dispatcher one instruction at a time
// (bypassing fusion so each step corresponds to exactly one bytecode
// instruction) and interprets debugger commands from stdin:
//
//   execution   run/continue/step [N]/next/finish/until ADDR
//   breakpoints break ADDR|LABEL / delete ID|all / enable|disable ID /
//               info breakpoints (with optional conditions)
//   inspection  info registers|flags / print REG / x ADDR [N] /
//               disassemble [ADDR [N]] / backtrace / symbol table
//   modification set REG VALUE / set pc ADDR / set sp VALUE
//   misc        help / quit / symbols
//
// Wired behind --debug-cli / -dc (main.cpp). Labels come from the assembler
// symbol table passed in by the caller (may be empty for raw hex runs).
namespace DemiDebug {

struct DebuggerOptions {
    uint32_t entry_address = 0;
    // Symbol name -> bytecode address (text labels only). Optional: enables
    // `break LABEL`, symbol resolution in disassembly, and backtrace names.
    std::vector<std::pair<std::string, uint32_t>> symbols;
    // Attach the sandbox (dispatcher + VFS + vdisk) exactly as the CLI run
    // path does, so guests using INT 0x80 file I/O behave identically.
    bool sandbox = false;
    // Host-access flags honored only when sandbox is true.
    bool allow_read = false;
    bool allow_write = false;
    bool allow_exec = false;
    bool allow_ioctl = false;
};

// Blocks on stdin until the guest halts or the user quits.
// Returns false if the debugger could not start (e.g. empty program).
bool run_cli_debugger(const std::vector<uint8_t>& program,
                      const DebuggerOptions& options);

} // namespace DemiDebug
