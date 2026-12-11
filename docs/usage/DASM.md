# DASM Cross-Assembler - x86 & x64 Native Output

DASM (Demi ASseMbler) preserves its own syntax while emitting native x86/x64 machine code. The same `.asm` source can target the Demi VM (bytecode), a runnable x86-32 Linux ELF, or a runnable x86-64 Linux ELF:

```bash
# Target the Demi VM (default) - assemble and run
./bin/demi-engine-debug -A program.asm

# Compile to a runnable x86-32 ELF executable
./bin/demi-engine-debug -A program.asm --assembly-target x86-elf32 -o program
chmod +x program && ./program

# Compile to a runnable x86-64 ELF executable
./bin/demi-engine-debug -A program.asm --assembly-target x86-elf64 -o program
```

## Instruction Coverage (x86/x64 native)

The native backends cover the core integer instruction set plus x86 system/privilege instructions, with comprehensive operand forms - enough to assemble everything in `examples/x86/ground-up/` (ported from *Programming from the Ground Up*):

| Category | Instructions |
|---|---|
| Data movement | MOV (reg, imm, mem, symbol, indexed), MOVSX, MOVZX, XCHG, BSWAP |
| Stack | PUSH, POP, PUSHF/POPF, PUSHA/POPA (and D forms) |
| Arithmetic | ADD, SUB, INC, DEC, NEG, MUL, IMUL, DIV, IDIV |
| Logic | AND, OR, XOR, NOT, TEST |
| Comparison | CMP |
| Shift/rotate | SHL/SAL, SHR, SAR (imm8 and CL), ROL, ROR, RCL, RCR |
| Flags | CLC, STC, CMC, CLD, STD, LAHF, ADC, SBB |
| Bit tests | BT, BTS, BTR, BTC, CMPXCHG, XADD |
| Address | LEA (base+disp, indexed, symbol) |
| Control flow | CALL, JMP (incl. register-indirect), Jcc, SETcc, RET |
| System/priv | INT, IRET, NOP, CLI/STI, LGDT, LIDT, LLDT, LTR, STR, VERR, VERW, JMPF, CALLF, segment-register MOV/PUSH/POP, CPUID, RDTSC |
| SIMD/FPU | SSE packed ops and x87 FPU opcodes |

**Operand forms:** reg-reg, reg-imm, [base+disp], [base+idx*scale+disp], [idx*scale+disp], [symbol+disp], mem-to-reg, reg-to-mem, mem+imm, register-indirect CALL/JMP, PC-relative branches.

**x86-64 backend:** instruction parity with REX.W prefix support. Avoid using reserved mnemonics as labels (e.g. `loop:` - `LOOP` is an instruction).

## ELF Output

- **ELF32 executables**: `.text`, `.data`, `.rodata`, `.bss` sections, entry stub, `chmod 0755` - run directly
- **ELF64 executables**: same sections with `RELA` relocations (`R_X86_64_64`, `R_X86_64_PC32`, `R_X86_64_32`)
- **DWARF debug info**: `--debug-info` / `-g` emits `.debug_line`/`.debug_info` sections
  and a per-function symbol table (`_start` = the runtime entry, `demi_main`
  = the compiled program, plus one FUNC symbol per function), and writes
  the gcc/objcopy split pair: `out` (stripped, with a `.gnu_debuglink`
  naming the companion) + `out.debug` (symtab + DWARF + section headers),
  so `gdb ./out` auto-loads symbols from `out.debug`
- **Verified**: the `examples/x86/ground-up/` series compiles with `-o` and runs correctly

## ABI-Aware Lowering

Use `.function` to declare a function - prologue (`PUSH EBP; MOV EBP,ESP`) and epilogue (`LEAVE`) are auto-emitted:

```asm
.function sum_to_n
sum_to_n:
    MOV ECX, [EBP+8]     ; parameter access
    MOV EAX, 0
next:
    CMP ECX, 0
    JLE done
    ADD EAX, ECX
    DEC ECX
    JMP next
done:
    RET                  ; LEAVE auto-inserted
```

## Preprocessor

`.include`, `.define`, `.undef`, `.ifdef`/`.ifndef`/`.elif`/`.else`/`.endif`, `.rept`/`.endr`; constants via `NAME EQU value` (the `NAME = value` GNU form is not supported)

## Data Directives

DB, `.dw`, `.dd`, `.dq`, `.string`/`.asciz`, `.resb`/`.zero`/`.bss`, `.align`

## See Also

- [Usage Guide](README.md) - general programming guide
- [QUICK_REFERENCE.md](../reference/QUICK_REFERENCE.md) - VM instruction set reference
- [OPCODE_STATUS.md](../reference/OPCODE_STATUS.md) - VM opcode dispatch status
