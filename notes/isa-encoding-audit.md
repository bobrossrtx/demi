# Demi VM Bytecode ISA Encoding Audit (G1 ground truth)

> G3 UPDATE (2026-12-19): the four routable "NOT ENCODABLE" mnemonics now
> assemble -- PUSH_ARG/POP_ARG (enc_single_reg), WIDE (enc_no_operands,
> 1 byte), LEA_RODATA (enc_lea_rodata, 6 bytes); pass-1 sizes match. The
> IR generator still emits WIDE + raw 0x41 (unchanged), and now does emit
> LEA_RODATA for string constants. C11 is resolved at the assembler level,
> and fixing it surfaced a real VM defect: handle_push_arg/handle_pop_arg
> relied on fetch_operand's half-advance (PC ended at the operand byte,
> so the next decode mis-executed); both now set PC = pc+2 explicitly and
> use the live register file instead of the 8-entry legacy shadow. The
> rows below and sections 5/6 keep the pre-G3 numbers as the G1 snapshot;
> the authoritative tables are src/isa/opcodes.hpp and
> docs/reference/OPCODE_STATUS.md.

> G2 UPDATE (2026-12-10): conflicts C4 and C5 (LOAD/STORE and FPU memory
> forms reading `2+addr_size` in 64-bit mode) are RESOLVED by making every
> encoded address a 4-byte imm32 in both modes -- the 4 GB memory ceiling
> is the whole address space and the assembler never emitted the 8-byte
> forms. The ISA's encodings are now fully mode-invariant; C6 (the
> 2/3-byte LOAD_IMM form) was unreachable (the assembler's 64-bit
> auto-upgrade emits LOAD_IMM64) and enc_load_imm now always emits the
> 6-byte imm32 form (G1). The table below reflects the pre-G2 state.

Read-only audit of /home/reaper/Dev/demi. Sources cited per claim. All "handler-read
length" numbers are what the executing dispatcher chain actually reads relative to PC
(opcode byte included). All "assembler-emitted length" numbers are what
src/assembler/assembler.cpp actually emits for the corresponding mnemonic.

## 0. Dispatch architecture (which handler code actually runs)

- Entry: `CPU::run` calls `dispatch_opcode_inlined_optimized`
  (src/engine/cpu.cpp:492,663), which is `dispatch_opcode_inlined` (computed-goto,
  `USE_THREADED_CODE=1`) or `dispatch_opcode_inlined_fallback` (switch-case) depending
  on compiler/ASan (src/engine/opcodes/opcode_dispatcher_inlined.hpp:16-49).
- The threaded dispatcher (src/engine/opcodes/opcode_dispatcher_inlined.cpp) inlines
  NOP (0x00, :197), LOAD_IMM (0x01, :212), ADD (0x02, :262), MOV (0x04, :362), HALT
  (0xFF, :408), LOAD_IMM64 (0x53, :421), DEBUG/exception family (0x42, :472). Its
  `op_handler` block (:488-643) switch-dispatches a long list to the same
  `handle_*` functions the consolidated file defines; its `default` delegates to
  `dispatch_opcode` (:616-638) and halts if PC did not advance.
- The authoritative full switch is `dispatch_opcode` in
  src/engine/opcodes/opcodes_consolidated.cpp:3416-3971. Its `default` case
  (:3956-3964) reports `CPU_INVALID_OPCODE` and throws `CPUException`.
- The fallback (non-threaded) dispatcher only inlines 0x00/0x01/0x02/0x04/0x42/0x53/0xFF
  (opcode_dispatcher_inlined.cpp:945-1152) and delegates EVERYTHING else to
  `dispatch_opcode`. Opcodes that the consolidated switch lacks (CMOVcc, SETcc,
  string ops, BT family, XCHG, BSWAP, MOVSX/MOVZX, ADC..LAHF, SAHF..RCR, LOOP*, CMPXCHG,
  XADD, ...) therefore work under the threaded build but throw "Invalid opcode" under
  the ASan/fallback build. The threaded `op_handler` switch (:517-585) is what makes
  them work normally.
- Every one of the 256 byte values is named in DEMI_OPCODE_TABLE
  (src/isa/opcodes.hpp:30-305); there are no unassigned bytes and the duplicate-value
  guard is a static_assert (:324-331).

## 1. Per-opcode encoding table

Handler lengths verified from: inlined blocks (opcode_dispatcher_inlined.cpp), the
`handle_*` definitions in opcodes_consolidated.cpp and the standalone
src/engine/opcodes/*.cpp handler files. "throws" = the byte reaches
dispatch_opcode's default and raises CPUException (see section 5). addr_size =
`CPU::get_address_size()` = 8 in 64-bit mode, 4 otherwise (src/engine/cpu.hpp:129-131);
default mode is 32-bit unless Config::architecture == X64 (src/engine/cpu.cpp:58-65).

| byte | name | handler-read length (bytes incl. opcode) | register operand offsets | imm32 jump/call target | assembler-emitted length | variable-length? (rule) |
|---|---|---|---|---|---|---|
| 0x00 | NOP | 1 | - | none | 1 |  |
| 0x01 | LOAD_IMM | 6 | reg @pc+1 | none | 6 (32-bit-named reg) / 2 (64-bit-named reg -- CONFLICT) |  |
| 0x02 | ADD | 3 | regs @pc+1,+2 | none | 3 |  |
| 0x03 | SUB | 3 | regs @pc+1,+2 | none | 3 |  |
| 0x04 | MOV | 3 | regs @pc+1,+2 | none | 3 (reg-reg); enc_mov may emit MOVEX/MOV64 (3), LOAD_IMM64 (10), LOADR/STORER (3), LOAD/STORE (6), LOADEX/STOREX (10) |  |
| 0x05 | JMP | 5 | - | imm32 @pc+1..+4 (absolute; sets PC) | 5 |  |
| 0x06 | LOAD | 2+addr_size | reg @pc+1 | addr (LE, {AS}) @pc+2.. | 6 (dword addr; 10 if 64-bit reg -> LOADEX) | mode-dependent |
| 0x07 | STORE | 2+addr_size | reg @pc+1 | addr @pc+2.. | 6 / 10 (STOREX) | mode-dependent |
| 0x08 | PUSH | 2 | reg @pc+1 | none | 2 |  |
| 0x09 | POP | 2 | reg @pc+1 | none | 2 |  |
| 0x0A | CMP | 3 | regs @pc+1,+2 | none | 3 |  |
| 0x0B | JZ | 5 | - | imm32 @pc+1..+4 (bounds-checked; sets PC) | 5 |  |
| 0x0C | JNZ | 5 | - | imm32 @pc+1..+4 (bounds-checked; sets PC) | 5 |  |
| 0x0D | JS | 5 | - | imm32 @pc+1..+4 (bounds-checked; sets PC) | 5 |  |
| 0x0E | JNS | 5 | - | imm32 @pc+1..+4 (bounds-checked; sets PC) | 5 |  |
| 0x0F | JC | 5 | - | imm32 @pc+1..+4 (bounds-checked; sets PC) | 5 |  |
| 0x10 | MUL | 3 | regs @pc+1,+2 | none | 3 |  |
| 0x11 | DIV | 3 | regs @pc+1,+2 | none | 3 |  |
| 0x12 | INC | 2 | reg @pc+1 | none | 2 |  |
| 0x13 | DEC | 2 | reg @pc+1 | none | 2 |  |
| 0x14 | AND | 3 | regs @pc+1,+2 | none | 3 |  |
| 0x15 | OR | 3 | regs @pc+1,+2 | none | 3 |  |
| 0x16 | XOR | 3 | regs @pc+1,+2 | none | 3 |  |
| 0x17 | NOT | 2 | reg @pc+1 | none | 2 |  |
| 0x18 | SHL | 3 | reg @pc+1 (imm8 @pc+2 is read but as shift count operand) | none | 3 |  |
| 0x19 | SHR | 3 | reg @pc+1; imm8 @pc+2 | none | 3 |  |
| 0x1A | CALL | 5 | - | imm32 target @pc+1..+4; pushes ret=pc+5 | 5 |  |
| 0x1B | RET | 1 | - | none (PC popped from stack) | 1 |  |
| 0x1C | PUSH_ARG | 2 | reg @pc+1 (via fetch_operand) | none | NOT ENCODABLE (opcode mapped, no encoder -> assembler error) |  |
| 0x1D | POP_ARG | 2 | reg @pc+1 | none | NOT ENCODABLE |  |
| 0x1E | PUSH_FLAG | 1 | - | none | 1 |  |
| 0x1F | POP_FLAG | 1 | - | none | 1 |  |
| 0x20 | LEA | 6 | reg @pc+1 | imm32 addr @pc+2..+5 (fixed 4-byte) | 6 |  |
| 0x21 | SWAP | 6 | reg @pc+1 | imm32 addr @pc+2..+5 (fixed 4-byte) | 6 |  |
| 0x22 | JNC | 5 | - | imm32 @pc+1..+4 (bounds-checked) | 5 |  |
| 0x23 | JO | 5 | - | imm32 @pc+1..+4 (bounds-checked) | 5 |  |
| 0x24 | JNO | 5 | - | imm32 @pc+1..+4 (bounds-checked) | 5 |  |
| 0x25 | JG | 5 | - | imm32 @pc+1..+4 (bounds-checked) | 5 |  |
| 0x26 | JL | 5 | - | imm32 @pc+1..+4 (bounds-checked) | 5 |  |
| 0x27 | JGE | 5 | - | imm32 @pc+1..+4 (bounds-checked) | 5 |  |
| 0x28 | JLE | 5 | - | imm32 @pc+1..+4 (bounds-checked) | 5 |  |
| 0x29 | MOD | 3 | regs @pc+1,+2 | none | 3 (enc_alu_2reg; also 3-op form = MOV+3) |  |
| 0x2A | CPUID | 1 | - | none | 1 |  |
| 0x2B | RDTSC | 1 | - | none | 1 |  |
| 0x2C | SYSCALL | 1 | - | none (triggers INT 0x80) | 1 |  |
| 0x2D | SYSENTER | 1 | - | none (triggers INT 0x80) | 1 |  |
| 0x2E | ENTER | 4 | frame16 @pc+1..+2, nesting @pc+3 | none | 1 (enc_no_operands) -- CONFLICT | Unreachable: no dispatch case in either chain -> CPUException |
| 0x2F | REP | 2 (next op 0x9A-0x9F/0xB7-0xB9) else 1 | sub-op byte @pc+1 | none | 1 | variable: executes the following string op ECX times, consumes both bytes |
| 0x30 | IN | 3 | reg @pc+1 | port @pc+2 | 3 |  |
| 0x31 | OUT | 3 | reg @pc+1 | port @pc+2 | 3 |  |
| 0x32 | INB | 3 | reg @pc+1 | port @pc+2 | 3 |  |
| 0x33 | OUTB | 3 | reg @pc+1 | port @pc+2 | 3 |  |
| 0x34 | INW | 3 | reg @pc+1 | port @pc+2 | 3 |  |
| 0x35 | OUTW | 3 | reg @pc+1 | port @pc+2 | 3 |  |
| 0x36 | INL | 3 | reg @pc+1 | port @pc+2 | 3 |  |
| 0x37 | OUTL | 3 | reg @pc+1 | port @pc+2 | 3 |  |
| 0x38 | INSTR | 3 | reg @pc+1 | port @pc+2 | 3 |  |
| 0x39 | OUTSTR | 3 | reg @pc+1 | port @pc+2 | 3 |  |
| 0x3A | CMOVO | 3 | regs @pc+1,+2 | none | 3 |  |
| 0x3B | CMOVNO | 3 | regs @pc+1,+2 | none | 3 |  |
| 0x3C | CMOVC | 3 | regs @pc+1,+2 | none | 3 |  |
| 0x3D | CMOVNC | 3 | regs @pc+1,+2 | none | 3 |  |
| 0x3E | CMOVZ | 3 | regs @pc+1,+2 | none | 3 |  |
| 0x3F | CMOVNZ | 3 | regs @pc+1,+2 | none | 3 |  |
| 0x40 | DB | 3+length | target @pc+1, length @pc+2, data @pc+3.. | none | NOT EMITTED (DB is a data-only directive; raw bytes, no 0x40) | variable |
| 0x41 | LOADR | 3 | regs @pc+1,+2 (dest, addr-reg) | none | 3 | WIDE-aware |
| 0x42 | DEBUG/EXC | sub-op: 0x00=3, 0x01=6, 0x02=2, 0x03=3 | reg/id32 @pc+2.. | none | VARIABLE (enc_debug: assembler sub-ops 0..13, layouts differ) | variable; sub-op >=4 -> CPUException |
| 0x43 | STORER | 3 | regs @pc+1,+2 (addr-reg, src) | none | 3 | WIDE-aware |
| 0x44 | ADC | 3 | regs @pc+1,+2 | none | 3 |  |
| 0x45 | SBB | 3 | regs @pc+1,+2 | none | 3 |  |
| 0x46 | IMUL | 3 | regs @pc+1,+2 | none | 3 |  |
| 0x47 | IDIV | 3 | regs @pc+1,+2 | none | 3 |  |
| 0x48 | SAL | 3 | reg @pc+1; imm8 @pc+2 | none | 3 |  |
| 0x49 | SAR | 3 | reg @pc+1; imm8 @pc+2 | none | 3 |  |
| 0x4A | CLC | 1 | - | none | 1 |  |
| 0x4B | STC | 1 | - | none | 1 |  |
| 0x4C | CMC | 1 | - | none | 1 |  |
| 0x4D | CLD | 1 | - | none | 1 |  |
| 0x4E | STD | 1 | - | none | 1 |  |
| 0x4F | LAHF | 1 | - | none | 1 |  |
| 0x50 | ADD64 | 3 | regs @pc+1,+2 | none | 3 (enc_alu_2reg; 3-op form = MOV+3) |  |
| 0x51 | SUB64 | 3 | regs @pc+1,+2 | none | 3 |  |
| 0x52 | MOV64 | 3 | regs @pc+1,+2 | none | 3 |  |
| 0x53 | LOAD_IMM64 | 10 | reg @pc+1 | none | 10 | imm64 @pc+2..+9 LE |
| 0x54 | MUL64 | 4 | regs @pc+1..+3 | none | 4 (enc_alu_3reg) |  |
| 0x55 | DIV64 | 4 | regs @pc+1..+3 | none | 4 |  |
| 0x56 | AND64 | 4 | regs @pc+1..+3 | none | 4 | disa says 3 -- CONFLICT |
| 0x57 | OR64 | 4 | regs @pc+1..+3 | none | 4 | disa says 3 -- CONFLICT |
| 0x58 | XOR64 | 4 | regs @pc+1..+3 | none | 4 | disa says 3 -- CONFLICT |
| 0x59 | NOT64 | 2 | reg @pc+1 | none | 2 |  |
| 0x5A | SHL64 | 3 | reg @pc+1; imm8 @pc+2 | none | 3 |  |
| 0x5B | SHR64 | 3 | reg @pc+1; imm8 @pc+2 | none | 3 |  |
| 0x5C | CMP64 | 3 | regs @pc+1,+2 | none | 3 |  |
| 0x5D | INC64 | 2 | reg @pc+1 | none | 2 |  |
| 0x5E | DEC64 | 2 | reg @pc+1 | none | 2 |  |
| 0x5F | MOD64 | 4 | regs @pc+1..+3 | none | 4 |  |
| 0x60 | MOVEX | 3 | regs @pc+1,+2 | none | 3 (enc_mov / enc_alu_2reg) |  |
| 0x61 | ADDEX | 3 | regs @pc+1,+2 | none | 3 |  |
| 0x62 | SUBEX | 3 | regs @pc+1,+2 | none | 3 |  |
| 0x63 | MULEX | 3 | regs @pc+1,+2 | none | 3 (enc_alu_2reg) | disa says 4 -- CONFLICT; asm pass-1 estimate also says 4 |
| 0x64 | DIVEX | 3 | regs @pc+1,+2 | none | 3 | disa says 4 -- CONFLICT; asm pass-1 estimate also says 4 |
| 0x65 | CMPEX | 3 | regs @pc+1,+2 | none | 3 |  |
| 0x66 | LOADEX | 10 | reg @pc+1 (UNCHECKED index) | imm64 addr @pc+2..+9 | 10 |  |
| 0x67 | STOREX | 10 | reg @pc+1 (UNCHECKED index) | imm64 addr @pc+2..+9 | 10 |  |
| 0x68 | PUSHEX | 2 | reg @pc+1 | none | 2 |  |
| 0x69 | POPEX | 2 | reg @pc+1 | none | 2 |  |
| 0x6A | CMOVS | 3 | regs @pc+1,+2 | none | 3 |  |
| 0x6B | CMOVNS | 3 | regs @pc+1,+2 | none | 3 |  |
| 0x6C | CMOVG | 3 | regs @pc+1,+2 | none | 3 |  |
| 0x6D | CMOVGE | 3 | regs @pc+1,+2 | none | 3 |  |
| 0x6E | CMOVL | 3 | regs @pc+1,+2 | none | 3 |  |
| 0x6F | CMOVLE | 3 | regs @pc+1,+2 | none | 3 |  |
| 0x70 | MODE32 | 1 | - | none | 1 |  |
| 0x71 | MODE64 | 1 | - | none | 1 |  |
| 0x72 | MODECMP | 3 | regs @pc+1,+2 | none | 3 | disa says 2 -- CONFLICT |
| 0x73 | MODEFLAG | throws | - | none | NOT ENCODABLE | No handler anywhere: CPUException 'Invalid opcode' |
| 0x74 | SAHF | 1 | - | none | 1 |  |
| 0x75 | CBW | 1 | - | none | 1 |  |
| 0x76 | CWDE | 1 | - | none | 1 |  |
| 0x77 | CWD | 1 | - | none | 1 |  |
| 0x78 | CDQ | 1 | - | none | 1 |  |
| 0x79 | ROL | 3 | reg @pc+1; imm8 @pc+2 | none | 3 |  |
| 0x7A | ROR | 3 | reg @pc+1; imm8 @pc+2 | none | 3 |  |
| 0x7B | LOOP | 5 | - | imm32 @pc+1..+4 | 5 | disa default says 1 -- CONFLICT |
| 0x7C | LOOPE | 5 | - | imm32 @pc+1..+4 | 5 | disa default says 1 -- CONFLICT |
| 0x7D | LOOPNE | 5 | - | imm32 @pc+1..+4 | 5 | disa default says 1 -- CONFLICT |
| 0x7E | RCL | 3 | reg @pc+1; imm8 @pc+2 | none | 3 |  |
| 0x7F | RCR | 3 | reg @pc+1; imm8 @pc+2 | none | 3 |  |
| 0x80 | MOVAPS | 3 | regs @pc+1,+2 | none | 3 | disa default says 1 -- CONFLICT |
| 0x81 | MOVUPS | 3 | regs @pc+1,+2 | none | 3 | disa default says 1 -- CONFLICT |
| 0x82 | ADDPS | 3 | regs @pc+1,+2 | none | 3 | disa default says 1 -- CONFLICT |
| 0x83 | SUBPS | 3 | regs @pc+1,+2 | none | 3 | disa default says 1 -- CONFLICT |
| 0x84 | MULPS | 3 | regs @pc+1,+2 | none | 3 | disa default says 1 -- CONFLICT |
| 0x85 | DIVPS | 3 | regs @pc+1,+2 | none | 3 | disa default says 1 -- CONFLICT |
| 0x86 | SQRTPS | 3 | regs @pc+1,+2 | none | 3 | disa default says 1 -- CONFLICT |
| 0x87 | MAXPS | 3 | regs @pc+1,+2 | none | 3 | disa default says 1 -- CONFLICT |
| 0x88 | MINPS | 3 | regs @pc+1,+2 | none | 3 | disa default says 1 -- CONFLICT |
| 0x89 | ANDPS | 3 | regs @pc+1,+2 | none | 3 | disa default says 1 -- CONFLICT |
| 0x8A | ORPS | 3 | regs @pc+1,+2 | none | 3 | disa default says 1 -- CONFLICT |
| 0x8B | XORPS | 3 | regs @pc+1,+2 | none | 3 | disa default says 1 -- CONFLICT |
| 0x8C | CMPPS | 4 | regs @pc+1,+2; pred @pc+3 | none | 4 | disa default says 1 -- CONFLICT |
| 0x8D | MOVAPD | 3 | regs @pc+1,+2 | none | 3 | disa default says 1 -- CONFLICT |
| 0x8E | MOVUPD | 3 | regs @pc+1,+2 | none | 3 | disa default says 1 -- CONFLICT |
| 0x8F | ADDPD | 3 | regs @pc+1,+2 | none | 3 | disa default says 1 -- CONFLICT |
| 0x90 | SUBPD | 3 | regs @pc+1,+2 | none | 3 | disa default says 1 -- CONFLICT |
| 0x91 | MULPD | 3 | regs @pc+1,+2 | none | 3 | disa default says 1 -- CONFLICT |
| 0x92 | DIVPD | 3 | regs @pc+1,+2 | none | 3 | disa default says 1 -- CONFLICT |
| 0x93 | SQRTPD | 3 | regs @pc+1,+2 | none | 3 | disa default says 1 -- CONFLICT |
| 0x94 | MAXPD | 3 | regs @pc+1,+2 | none | 3 | disa default says 1 -- CONFLICT |
| 0x95 | MINPD | 3 | regs @pc+1,+2 | none | 3 | disa default says 1 -- CONFLICT |
| 0x96 | ANDPD | 3 | regs @pc+1,+2 | none | 3 | disa default says 1 -- CONFLICT |
| 0x97 | ORPD | 3 | regs @pc+1,+2 | none | 3 | disa default says 1 -- CONFLICT |
| 0x98 | XORPD | 3 | regs @pc+1,+2 | none | 3 | disa default says 1 -- CONFLICT |
| 0x99 | CMPPD | 4 | regs @pc+1,+2; pred @pc+3 | none | 4 | disa default says 1 -- CONFLICT |
| 0x9A | MOVSB | 1 | - | none | 1 |  |
| 0x9B | MOVSW | 1 | - | none | 1 |  |
| 0x9C | MOVSD | 1 | - | none | 1 |  |
| 0x9D | STOSB | 1 | - | none | 1 |  |
| 0x9E | STOSW | 1 | - | none | 1 |  |
| 0x9F | STOSD | 1 | - | none | 1 |  |
| 0xA0 | FLD | variant: 0x00/0x01=2+addr_size, 0x02=10, 0x03=3 | variant @pc+1 | addr (variants 0x00/0x01) | 6 (variant 0x01+imm32) / 10 (imm double, variant 0x02) | variable |
| 0xA1 | FST | variant: 0x00/0x01=2+addr_size, 0x03=3 | variant @pc+1 | addr | 6 | variable; no 0x02 imm variant |
| 0xA2 | FSTP | variant: 0x00/0x01=2+addr_size, 0x03=3 | variant @pc+1 | addr | 6 | variable; no 0x02 imm variant |
| 0xA3 | FILD | variant: 0x00=6 (imm32), others=2+addr_size | variant @pc+1 | addr | 6 | variable |
| 0xA4 | FIST | 2+addr_size | variant @pc+1 | addr | 6 | variable |
| 0xA5 | FISTP | 2+addr_size | variant @pc+1 | addr | 6 | variable |
| 0xA6 | FADD | variant: 0x00/0x01=2+addr_size, 0x02=10 | variant @pc+1 | addr | 6 / 10 (imm double) | variable; no 0x03 variant (unknown -> halt) |
| 0xA7 | FSUB | variant: 0x00/0x01=2+addr_size, 0x02=10 | variant @pc+1 | addr | 6 / 10 | variable |
| 0xA8 | FMUL | variant: 0x00/0x01=2+addr_size, 0x02=10 | variant @pc+1 | addr | 6 / 10 | variable |
| 0xA9 | FDIV | variant: 0x00/0x01=2+addr_size, 0x02=10 | variant @pc+1 | addr | 6 / 10 | variable |
| 0xAA | FSIN | 1 | - | none | 1 |  |
| 0xAB | FCOS | 1 | - | none | 1 |  |
| 0xAC | FTAN | 1 | - | none | 1 |  |
| 0xAD | FSQRT | 1 | - | none | 1 |  |
| 0xAE | FABS | 1 | - | none | 1 |  |
| 0xAF | FCHS | 1 | - | none | 1 |  |
| 0xB0 | FINIT | 1 | - | none | 1 |  |
| 0xB1 | FCLEX | 1 | - | none | 1 |  |
| 0xB2 | FSTCW | 1+addr_size (NO variant byte; addr @pc+1) | - | addr | 5 | mode-dependent (9 in 64-bit) |
| 0xB3 | FLDCW | 1+addr_size (NO variant byte; addr @pc+1) | - | addr | 5 | mode-dependent (9 in 64-bit) |
| 0xB4 | FSTSW | variant: 0x00=2+addr_size, 0x01=2 | variant @pc+1 | addr (0x00) | 2 (reg form) / 6 (mem form) | variable; unknown variant -> halt, PC not advanced |
| 0xB5 | FCOMPP | 1 | - | none | 1 |  |
| 0xB6 | FUCOMPP | 1 | - | none | 1 |  |
| 0xB7 | LODSB | 1 | - | none | 1 |  |
| 0xB8 | LODSW | 1 | - | none | 1 |  |
| 0xB9 | LODSD | 1 | - | none | 1 |  |
| 0xBA | BT | 3 | reg @pc+1; imm8 @pc+2 | none | 3 (enc_shift) | disa default says 1 -- CONFLICT |
| 0xBB | BTS | 3 | reg @pc+1; imm8 @pc+2 | none | 3 | disa default says 1 -- CONFLICT |
| 0xBC | BTR | 3 | reg @pc+1; imm8 @pc+2 | none | 3 | disa default says 1 -- CONFLICT |
| 0xBD | BTC | 3 | reg @pc+1; imm8 @pc+2 | none | 3 | disa default says 1 -- CONFLICT |
| 0xBE | CMPXCHG | 3 | regs @pc+1,+2 | none | 3 (enc_alu_2reg) | disa default says 1 -- CONFLICT |
| 0xBF | XADD | 3 | regs @pc+1,+2 | none | 3 | disa default says 1 -- CONFLICT |
| 0xC0 | AVX (V*PS/V*PD family) | throws | - | none | NOT ENCODABLE | Handlers exist in avx_mmx_handlers.cpp but no dispatch case -> CPUException |
| 0xC1 | AVX (V*PS/V*PD family) | throws | - | none | NOT ENCODABLE | Handlers exist in avx_mmx_handlers.cpp but no dispatch case -> CPUException |
| 0xC2 | AVX (V*PS/V*PD family) | throws | - | none | NOT ENCODABLE | Handlers exist in avx_mmx_handlers.cpp but no dispatch case -> CPUException |
| 0xC3 | AVX (V*PS/V*PD family) | throws | - | none | NOT ENCODABLE | Handlers exist in avx_mmx_handlers.cpp but no dispatch case -> CPUException |
| 0xC4 | AVX (V*PS/V*PD family) | throws | - | none | NOT ENCODABLE | Handlers exist in avx_mmx_handlers.cpp but no dispatch case -> CPUException |
| 0xC5 | AVX (V*PS/V*PD family) | throws | - | none | NOT ENCODABLE | Handlers exist in avx_mmx_handlers.cpp but no dispatch case -> CPUException |
| 0xC6 | AVX (V*PS/V*PD family) | throws | - | none | NOT ENCODABLE | Handlers exist in avx_mmx_handlers.cpp but no dispatch case -> CPUException |
| 0xC7 | AVX (V*PS/V*PD family) | throws | - | none | NOT ENCODABLE | Handlers exist in avx_mmx_handlers.cpp but no dispatch case -> CPUException |
| 0xC8 | AVX (V*PS/V*PD family) | throws | - | none | NOT ENCODABLE | Handlers exist in avx_mmx_handlers.cpp but no dispatch case -> CPUException |
| 0xC9 | AVX (V*PS/V*PD family) | throws | - | none | NOT ENCODABLE | Handlers exist in avx_mmx_handlers.cpp but no dispatch case -> CPUException |
| 0xCA | AVX (V*PS/V*PD family) | throws | - | none | NOT ENCODABLE | Handlers exist in avx_mmx_handlers.cpp but no dispatch case -> CPUException |
| 0xCB | AVX (V*PS/V*PD family) | throws | - | none | NOT ENCODABLE | Handlers exist in avx_mmx_handlers.cpp but no dispatch case -> CPUException |
| 0xCC | AVX (V*PS/V*PD family) | throws | - | none | NOT ENCODABLE | Handlers exist in avx_mmx_handlers.cpp but no dispatch case -> CPUException |
| 0xCD | INT | 2 | vector @pc+1 | none | 2 |  |
| 0xCE | AVX (V*PS/V*PD family) | throws | - | none | NOT ENCODABLE | Handlers exist in avx_mmx_handlers.cpp but no dispatch case -> CPUException |
| 0xCF | IRET | 1 | - | none (PC restored from interrupt frame) | 1 |  |
| 0xD0 | AVX (V*PS/V*PD family) | throws | - | none | NOT ENCODABLE | Handlers exist in avx_mmx_handlers.cpp but no dispatch case -> CPUException |
| 0xD1 | AVX (V*PS/V*PD family) | throws | - | none | NOT ENCODABLE | Handlers exist in avx_mmx_handlers.cpp but no dispatch case -> CPUException |
| 0xD2 | AVX (V*PS/V*PD family) | throws | - | none | NOT ENCODABLE | Handlers exist in avx_mmx_handlers.cpp but no dispatch case -> CPUException |
| 0xD3 | AVX (V*PS/V*PD family) | throws | - | none | NOT ENCODABLE | Handlers exist in avx_mmx_handlers.cpp but no dispatch case -> CPUException |
| 0xD4 | VADD | 1 | - (fixed registers R0-R7) | none | 1 |  |
| 0xD5 | VMUL | 1 | - (fixed registers R0-R7) | none | 1 |  |
| 0xD6 | VDOT | 1 | - (fixed registers R0-R7) | none | 1 |  |
| 0xD7 | VMAX | 1 | - (fixed registers R0-R7) | none | 1 |  |
| 0xD8 | VBROADCAST | 1 | - (fixed registers R0-R7) | none | 1 |  |
| 0xD9 | VCMPGT | 1 | - (fixed registers R0-R7) | none | 1 |  |
| 0xDA | PACKB | 1 | - (fixed registers R0-R7) | none | 1 |  |
| 0xDB | UNPACKB | 1 | - (fixed registers R0-R7) | none | 1 |  |
| 0xDC | AVX (V*PS/V*PD family) | throws | - | none | NOT ENCODABLE | Handlers exist in avx_mmx_handlers.cpp but no dispatch case -> CPUException |
| 0xDD | AVX (V*PS/V*PD family) | throws | - | none | NOT ENCODABLE | Handlers exist in avx_mmx_handlers.cpp but no dispatch case -> CPUException |
| 0xDE | LEA_RODATA | 6 | reg @pc+1 | imm32 @pc+2..+5 (VM: reg=0, skipped) | NOT ENCODABLE (no mnemonic mapping) |  |
| 0xDF | WIDE | 1 | - | none | NOT ENCODABLE | Prefix latch; see section 6 |
| 0xE0 | MOVQ | throws | - | none | NOT ENCODABLE | No dispatch case -> CPUException |
| 0xE1 | PADDB | throws | - | none | NOT ENCODABLE | No dispatch case -> CPUException |
| 0xE2 | PADDW | throws | - | none | NOT ENCODABLE | No dispatch case -> CPUException |
| 0xE3 | PADDD | throws | - | none | NOT ENCODABLE | No dispatch case -> CPUException |
| 0xE4 | PSUBB | throws | - | none | NOT ENCODABLE | No dispatch case -> CPUException |
| 0xE5 | PSUBW | throws | - | none | NOT ENCODABLE | No dispatch case -> CPUException |
| 0xE6 | PSUBD | throws | - | none | NOT ENCODABLE | No dispatch case -> CPUException |
| 0xE7 | PCMPEQB | throws | - | none | NOT ENCODABLE | No dispatch case -> CPUException |
| 0xE8 | PCMPEQW | throws | - | none | NOT ENCODABLE | No dispatch case -> CPUException |
| 0xE9 | PCMPEQD | throws | - | none | NOT ENCODABLE | No dispatch case -> CPUException |
| 0xEA | EMMS | throws | - | none | NOT ENCODABLE | No dispatch case -> CPUException |
| 0xEB | SETZ | 2 | reg @pc+1 | none | 2 | disa default says 1 -- CONFLICT |
| 0xEC | SETNZ | 2 | reg @pc+1 | none | 2 | disa default says 1 -- CONFLICT |
| 0xED | SETC | 2 | reg @pc+1 | none | 2 | disa default says 1 -- CONFLICT |
| 0xEE | SETNC | 2 | reg @pc+1 | none | 2 | disa default says 1 -- CONFLICT |
| 0xEF | SETO | 2 | reg @pc+1 | none | 2 | disa default says 1 -- CONFLICT |
| 0xF0 | SETNO | 2 | reg @pc+1 | none | 2 | disa default says 1 -- CONFLICT |
| 0xF1 | SETS | 2 | reg @pc+1 | none | 2 | disa default says 1 -- CONFLICT |
| 0xF2 | SETNS | 2 | reg @pc+1 | none | 2 | disa default says 1 -- CONFLICT |
| 0xF3 | SETG | 2 | reg @pc+1 | none | 2 | disa default says 1 -- CONFLICT |
| 0xF4 | SETGE | 2 | reg @pc+1 | none | 2 | disa default says 1 -- CONFLICT |
| 0xF5 | SETL | 2 | reg @pc+1 | none | 2 | disa default says 1 -- CONFLICT |
| 0xF6 | SETLE | 2 | reg @pc+1 | none | 2 | disa default says 1 -- CONFLICT |
| 0xF7 | XCHG | 3 | regs @pc+1,+2 | none | 3 | disa default says 1 -- CONFLICT |
| 0xF8 | BSWAP | 2 | reg @pc+1 | none | 2 | disa default says 1 -- CONFLICT |
| 0xF9 | MOVSX | 3 | regs @pc+1,+2 | none | 3 | disa default says 1 -- CONFLICT |
| 0xFA | CLI | 1 | - | none | 1 |  |
| 0xFB | STI | 1 | - | none | 1 |  |
| 0xFC | MOVZX | 3 | regs @pc+1,+2 | none | 3 | disa default says 1 -- CONFLICT |
| 0xFD | CMOVA | 3 | regs @pc+1,+2 | none | 3 | disa default says 1 -- CONFLICT |
| 0xFE | CMOVBE | 3 | regs @pc+1,+2 | none | 3 | disa default says 1 -- CONFLICT |
| 0xFF | HALT | 1 | - | none | 1 |  |

## 2. Variable-length opcodes and exact rules

- **DB (0x40)** -- handle_db (opcodes_consolidated.cpp:516-546): reads target byte at
  pc+1 and length byte at pc+2, copies `length` payload bytes from pc+3, then
  `set_pc(pc + 3 + length)` (:540). Length = 3 + data_length. The assembler never
  emits this form: `DB` is a data directive that emits raw bytes with no 0x40 opcode
  (assembler.cpp:1125-1169, "DB doesn't emit an opcode"; the 0x40 mnemonic mapping at
  assembler.cpp:123 has no encoder -> "Instruction encoding not implemented").
- **DEBUG (0x42)** -- exception family, handle_exception_family
  (opcodes_consolidated.cpp:1363-1477). Sub-op byte at pc+1:
  - 0x00 THROW reg: 3 bytes (reg at pc+2; unwinds to a landing pad or panics)
  - 0x01 TRY_PUSH id32: 6 bytes (handler PC = LE32 at pc+2..+5)
  - 0x02 TRY_POP: 2 bytes
  - 0x03 GETOBJ reg: 3 bytes
  - any other sub-op: CPUException "Unknown exception sub-op" (:1467-1474)
  Both the threaded op_debug (opcode_dispatcher_inlined.cpp:472-485) and the fallback
  case 0x42 (:1100-1108) delegate to this one handler.
  disa's get_instruction_length mirrors these (disa_compiler.cpp:26-38: 0x00->3,
  0x01->6, 0x03->3, default->2). The ASSEMBLER's enc_debug (assembler.cpp:1293-1364)
  emits sub-ops 0,3,4,5,6,7,8,9,10,11,12,13 with completely different layouts -- see
  conflict C9.
- **FPU variant byte at pc+1** (operand_type), read by every FPU memory handler:
  - FLD (fld.hpp:8-104): 0x00 = mem float32 (2+addr_size), 0x01 = mem float64
    (2+addr_size), 0x02 = immediate double (10), 0x03 = ST(i) index (3); unknown ->
    running=false after having consumed 2.
  - FST (fst.hpp) / FSTP (fstp.hpp): 0x00/0x01 = mem (2+addr_size), 0x03 = ST(i) (3);
    no 0x02; unknown -> halt.
  - FADD/FSUB/FMUL/FDIV (fadd.hpp:16-102 etc.): 0x00/0x01 = mem (2+addr_size),
    0x02 = immediate double (10); no 0x03; unknown -> halt.
  - FILD (fild.hpp:16-101): 0x00 = immediate int32 (6), other variants = 2+addr_size.
  - FIST/FISTP (fist.hpp, fistp.hpp): variants are 2+addr_size.
  - FSTSW (fstsw.hpp:11-70): 0x00 = mem (2+addr_size), 0x01 = AX (2); unknown ->
    halt WITHOUT advancing PC (set_pc only on the two valid paths).
  - FSTCW (fstcw.hpp) / FLDCW (fldcw.hpp:10-51): NO variant byte; instruction size is
    `1 + addr_size` (5 or 9) with the address at pc+1.
- **REP (0x2F)** -- handle_rep (opcodes_consolidated.cpp:6030-6061): reads next_op at
  pc+1. If it is a string op (0x9A-0x9F or 0xB7-0xB9), executes it RCX times and
  consumes BOTH bytes (final set_pc(pc+2)); otherwise consumes only the REP byte
  (set_pc(pc+1)) and the next byte executes independently.
- **LOAD/STORE (0x06/0x07)** -- length is `2 + addr_size` at run time
  (opcodes_consolidated.cpp:1083, 2206): 6 bytes in 32-bit mode, 10 bytes in 64-bit
  mode (the handler reads an 8-byte address). LEA (0x20, :1492-1494) and SWAP
  (0x21, :2341) pin addr_size = 4 (always 6 bytes). LOADR/STORER (0x41/0x43) are
  always 3 (register-indirect).
- **DB-like data**: none other; WIDE (0xDF) does not change length (section 6).

## 3. Conflict list (assembler vs handler vs get_instruction_length)

Legend: asm = assembler.cpp emit, vm = handler read, disa =
get_instruction_length (src/codegen/disa_compiler.cpp:7-163).

- **C1. AND64 (0x56) / OR64 (0x57) / XOR64 (0x58)**: vm = 4 (and64.cpp:9-11,44,
  or64.cpp:7-10,20, xor64.cpp -- reads pc+1..pc+3, set_pc(pc+4)); asm = 4
  (enc_alu_3reg, assembler.cpp:430-432 + 1537-1554); **disa = 3**
  (disa_compiler.cpp:33-40 lumps them into the 3-byte group) -- disa is WRONG.
- **C2. MULEX (0x63) / DIVEX (0x64)**: vm = 3 (mulex.cpp: reads pc+1,+2, set_pc(pc+3);
  divex.cpp: set_pc(pc+3)); asm = 3 (enc_alu_2reg 2-operand, assembler.cpp:434-435 +
  1509-1514); **disa = 4** (disa_compiler.cpp:67-68) -- disa is WRONG. Additionally the
  assembler's own first-pass size estimator says 4 for these two
  (get_instruction_size, assembler.cpp:2093-2097) while the encoder emits 3 -- a
  label-layout skew inside the assembler itself.
- **C3. MODECMP (0x72)**: vm = 3 (opcodes_consolidated.cpp:4411-4478, set_pc(pc+3) at
  :4478); asm = 3 (enc_alu_2reg, assembler.cpp:424); **disa = 2**
  (disa_compiler.cpp:120-121) -- disa is WRONG.
- **C4. LOAD (0x06) / STORE (0x07) in 64-bit mode**: vm = 2 + addr_size = 10 bytes in
  64-bit mode (opcodes_consolidated.cpp:1083-1125, 2206-2258; cpu.hpp:129-131); asm
  always emits the 6-byte dword form (enc_load_store, assembler.cpp:1606-1623; the
  10-byte LOADEX/STOREX is only selected for 64-bit-WIDTH registers via the mnemonic
  upgrade at assembler.cpp:1113-1114, not for CPU mode); disa = 6
  (disa_compiler.cpp:76-78). A 6-byte image executed with the CPU switched to 64-bit
  mode (MODE64, 0x71) desynchronizes a linear walk by 4 bytes per LOAD/STORE.
- **C5. FPU memory-address forms in 64-bit mode** (FLD/FST/FSTP/FADD/FSUB/FMUL/FDIV
  variants 0x00/0x01, FILD/FIST/FISTP address variants, FSTSW 0x00, FSTCW/FLDCW):
  vm = 2+addr_size (or 1+addr_size for FSTCW/FLDCW) (fld.hpp:28-35, fstsw.hpp:29-56,
  fldcw.hpp:14-25); asm/dis(disa) = 6 (5 for FSTCW/FLDCW). Same mode dependence as C4.
- **C6. Explicit `LOAD_IMM <64-bit-named-reg>, imm`**: enc_load_imm picks
  `imm_size = is_32bit_reg ? 4 : 1` (assembler.cpp:1374-1380); every named register
  is 32/64/128-bit (assembler.cpp:342-397), so for 64-bit names (RAX, R8, ...) the
  assembler emits 2 bytes while the VM reads 6 (opcode_dispatcher_inlined.cpp:215-250;
  opcodes_consolidated.cpp:1294-1322); disa = 6 (disa_compiler.cpp:9). `MOV reg, imm`
  avoids this by emitting LOAD_IMM64 (enc_mov, assembler.cpp:1417-1434).
- **C7. ENTER (0x2E)**: asm = 1 (enc_no_operands, assembler.cpp:567); vm handler reads
  4 (frame16 + nesting, opcodes_consolidated.cpp:6006-6028); disa = 1 (default,
  disa_compiler.cpp:161). Moot at runtime: no dispatch case anywhere -> CPUException
  (section 5).
- **C8. get_instruction_length default = 1 is wrong for every opcode whose handler
  reads operands but which the switch does not name** (disa_compiler.cpp:160-161).
  Affected opcodes (vm length in parentheses): ADC/SBB/IMUL/IDIV/SAL/SAR 0x44-0x49 (3),
  ROL/ROR/RCL/RCR 0x79/0x7A/0x7E/0x7F (3), LOOP/LOOPE/LOOPNE 0x7B-0x7D (5), CMOVO..
  CMOVNZ 0x3A-0x3F (3), CMOVS..CMOVLE 0x6A-0x6F (3), CMOVA/CMOVBE 0xFD/0xFE (3),
  SETcc 0xEB-0xF6 (2), XCHG 0xF7 (3), BSWAP 0xF8 (2), MOVSX/MOVZX 0xF9/0xFC (3),
  BT/BTS/BTR/BTC 0xBA-0xBD (3), CMPXCHG/XADD 0xBE/0xBF (3), all SSE reg-reg
  0x80-0x99 (3) and CMPPS/CMPPD 0x8C/0x99 (4). (ADC..LAHF etc. are 1-byte-correct
  for CLC/STC/CMC/CLD/STD/LAHF/SAHF/CBW/CWDE/CWD/CDQ only.)
- **C9. DEBUG (0x42) assembler vs VM**: enc_debug (assembler.cpp:1293-1364) emits
  sub-ops 0 (print: type+len+bytes), 3 (MEMDUMP imm32+imm32), 4-13 (various) -- the VM
  handler only knows 0=THROW, 1=TRY_PUSH, 2=TRY_POP, 3=GETOBJ
  (opcodes_consolidated.cpp:1367-1474). Assembler DEBUG 0/3 payloads are
  misinterpreted as THROW/GETOBJ register bytes; DEBUG 4-13 throw
  "Unknown exception sub-op". disa's DEBUG lengths match the VM, not the assembler.
- **C10. Assembler pseudo-op trap**: FEXP/FLN/FLG2/FLDPI/FLDZ/FLD1 have encoders
  (assembler.cpp:657-662) but no mnemonic->opcode mapping; get_opcode falls back to
  0xFF (HALT) (assembler.cpp:1845-1851), so these assemble silently into HALT bytes.
- **C11. PUSH_ARG (0x1C) / POP_ARG (0x1D)**: handlers exist and read 2 bytes
  (opcodes_consolidated.cpp:1822-1954 via fetch_operand), but the assembler has no
  encoder for them (opcode mapped at init, encoder missing -> "Instruction encoding
  not implemented"). Unproducible from .asm; the IR generator never emits them either.
- **C12. Non-conflicting but asymmetric**: enc_alu_2reg's 3-operand form for
  MOD/ADD64/SUB64/MUL64/DIV64/MOD64/AND64/OR64/XOR64 emits TWO instructions
  (MOV dest,src1 then op dest,src2, assembler.cpp:1515-1534) -- a linear walk sees
  3 + 3 bytes, which is consistent, but the mnemonic itself is not one instruction.
- **C13. Assembler DEBUG/DB first-pass estimate vs emission**: get_instruction_size
  returns 1 for LOAD_IMM and default-1 for many multi-byte instructions it does not
  special-case (e.g. SSE, SETcc are absent from its lists), while encoders emit 2-4
  bytes (assembler.cpp:2027-2262). Any label computed after such an instruction in
  pass 1 can be mispatched in pass 2. Verified instance: MULEX/DIVEX (C2).

## 4. Register bound used by handlers

- `TOTAL_REGISTERS = 138` (src/engine/cpu_registers.hpp:159-160; Register::REGISTER_COUNT
  = 138 at :160, RAX..MEMORY_BOTTOM 0-137). The canonical array is
  `CPU::registers` (size 138, constructed at cpu.cpp:59);
  `get_registers_64()` returns that same vector (cpu.hpp:287-288).
- `CPU::get_register` / `set_register` clamp internally (index >= 138 reads 0 /
  discards writes; src/engine/cpu.cpp get_register/set_register). Handlers going
  through get_register_64 / get_register_mode_aware / set_register_* are therefore
  memory-safe even without their own checks.
- **Handlers that read a register byte WITHOUT an effective bounds check**:
  - **LOADEX (0x66)**: `cpu.get_registers_64()[reg_id] = value` with NO check on
    reg_id (loadex.cpp:12-46) -- raw std::vector index; reg byte >= 138 is a heap
    OOB write. The validator MUST reject reg >= 138 here (and should reject >= 16).
  - **STOREX (0x67)**: same unchecked raw index (storex.cpp:16-24) -- OOB read.
  - Inlined hot paths gate their checks behind `#ifndef NDEBUG`:
    op_load_imm reg check (opcode_dispatcher_inlined.cpp:226-234), op_add register
    check (:279-286), op_mov (:379-386), op_load_imm64 (:437-445); the non-threaded
    fallback also does raw `cpu.get_registers()[reg] = value` with NDEBUG-gated
    checks (opcode_dispatcher_inlined.cpp:976-992, 1027-1029, 1073-1075) -- OOB in
    release fallback builds. (The threaded paths only use the accessors after the
    check, so they are safe in practice; the fallback is not.)
  - Everything else either checks against TOTAL_REGISTERS explicitly (ADD, CMP, AND,
    OR, XOR, DIV, MOD, DEC, LOADR, STORER, LOAD, STORE, SWAP, SETcc via setcc_impl
    :5572-5594, CMOVcc via cmovcc_impl :5733-5748, string/BT/CMOV families) or uses
    the clamping accessors (ADD64/SUB64/MOV64/INC64/DEC64/NOT64 via
    get_register_64, opcodes_consolidated.cpp:3977+).
  - and64.cpp:30-34 / or64.cpp / xor64.cpp / mul64.cpp / div64.cpp check
    `get_registers_64().size()` before their raw indexes; cmp64.cpp checks at :14-19.

## 5. What happens to an opcode with no handler

- Threaded path: the table is initialized with `&&op_invalid` for all 256 entries
  (opcode_dispatcher_inlined.cpp:673-674) and then overwritten; because every byte is
  named in DEMI_OPCODE_TABLE and every range 0x00-0xFF is assigned in the init block
  (:678-880), `op_invalid` is unreachable for well-formed images. A null entry (race)
  is guarded and halts (:905-918).
- The real "unknown opcode" behavior is dispatch_opcode's default
  (opcodes_consolidated.cpp:3956-3964): ErrorHandler report + `throw
  CPUException("Invalid opcode: 0x..")` with running=false. The inlined dispatcher's
  stall guard (:626-636) additionally halts if the consolidated dispatch returned
  without advancing PC.
- Executing such a byte is NOT safe-but-ignored: it throws and halts the VM (unless a
  guest interrupt handler intercepts INVALID_OPCODE, which only op_invalid's
  trigger_exception path supports -- and that path is unreachable for the 256 named
  bytes). Bytes that reach this fate despite having names: 0x2E ENTER, 0x73 MODEFLAG,
  the AVX families 0xC0-0xCC, 0xCE, 0xD0-0xD3, 0xDC, 0xDD, and the MMX family
  0xE0-0xEA. (0x2F REP never throws by itself: with a non-string next byte it
  consumes 1 byte and lets the next byte execute normally.)
  (Handlers for AVX/MMX exist in avx_mmx_handlers.cpp but no case in either
  dispatcher's switch routes to them.)

## 6. WIDE (0xDF)

- handle_wide (opcodes_consolidated.cpp:1326-1332): sets `wide_pending`, advances PC
  by exactly 1. It does NOT change the length of the following instruction -- only its
  semantics (the next memory access moves 4 bytes instead of 1).
- The latch is consumed (cleared) by LOAD (:1112), LOADR (:1182), STORER (:1261),
  STORE (:2233) and SWAP (:2384). If the following instruction is not one of those,
  the latch LEAKS and applies to the next memory instruction wherever it appears --
  a validator cannot assume WIDE is adjacent-consumed, only that it is 1 byte.
- Fusion: InstructionFusion::try_fuse_and_execute refuses to fuse anything while
  wide_pending is set (instruction_fusion.cpp:95-104), so fused fast paths never
  bypass WIDE semantics.
- The IR generator is the only WIDE producer: it emits WIDE + raw 0x41 (LOADR) /
  0x43 (STORER) for frame and boxed-variable access (ir_generator.cpp:252-292,
  475-499, 663-695). The assembler has no WIDE mnemonic.

## 7. Other linear-walk hazards

- **Jump/call targets**: Jcc/JMP validate the target is inside the program
  (opcodes_consolidated.cpp:1053-1079 etc.) and set PC = absolute imm32; CALL pushes
  return address pc+5 (:420). Targets can point into the middle of an instruction, so
  execution and any linear walk can diverge by construction.
- **INT (0xCD, 2 bytes)** triggers a guest interrupt; the handler's IRET (0xCF, 1
  byte) restores PC from the interrupt frame (handle_iret,
  opcodes_consolidated.cpp:701-715) -- PC after IRET is data-dependent.
- **RET (0x1B, 1 byte)** sets PC from the stack (handle_ret, :2026+).
- **MODE32/MODE64 (0x70/0x71, 1 byte each)** switch CPU mode; in 64-bit mode the
  length of LOAD/STORE/FPU-memory forms changes (C4/C5) -- a linear walk must know
  the mode at every point, and the mode can be flipped at run time.
- **CPU start mode**: MODE_32BIT unless Config::architecture == X64 (cpu.cpp:58-65);
  the .hex container's 64-bit flag (opcodes.hpp:359) and CLI -arch select it.
- **SYSCALL/SYSENTER (0x2C/0x2D, 1 byte)** queue interrupt 0x80 like INT
  (opcodes_consolidated.cpp:5994-6002).
- **DB as data**: assembler DB/.byte emit raw bytes into the image
  (assembler.cpp:1125-1169); a linear walk over an image containing data will decode
  data bytes as opcodes. The container format (opcodes.hpp:341-356) does not separate
  code from data.
- **REP + non-string byte** consumes only the REP byte and lets the next byte execute
  as its own instruction (opcodes_consolidated.cpp:6034-6036) -- linear walk totals
  still agree (1 + 1), but semantics differ from "REP prefixes the next instruction".
- **IR generator (.dem) emitted forms**: LOAD_IMM+reg+imm32 = 6 (emit_load_imm,
  ir_generator.cpp:87-92); JMP/Jcc/CALL + imm32 = 5 with patching at offset+1..+4
  (:94-99); MOV/ADD64/SUB64/CMP 3; PUSH/POP reg 2; RET/HALT 1; WIDE+LOADR/STORER =
  1+3; exception trampoline uses raw 0x42 sub-ops 0x01/0x02/0x00 (:482-515). It never
  emits LEA_RODATA (constant defined at :70, never used), LOAD, STORE, LOADR, STORER
  (except via WIDE+raw bytes), or PUSH_ARG/POP_ARG.

## 8. Quick validator checklist (derived from the above)

1. Reject register bytes >= 138 everywhere; >= 16 for LOADEX/STOREX (real OOB).
2. Use handler lengths (section 1), NOT get_instruction_length, for linear walks --
   and reject images containing the AVX (0xC0-0xCC,0xCE,0xD0-0xD3,0xDC,0xDD),
   MMX (0xE0-0xEA), MODEFLAG (0x73), and ENTER (0x2E) bytes, which throw at runtime.
3. LOAD/STORE and FPU memory forms: length depends on CPU mode; either require
   32-bit mode for the 6-byte forms or accept both 6/10 and track mode.
4. DB/DEBUG/REP/FSTSW/FLD..FDIV are data- or variant-dependent: validate the variant
   byte before walking past.
5. WIDE must be followed (eventually) by a memory op; it is 1 byte and does not
   change the next instruction's length.
6. Reject assembler-only artifacts: DEBUG sub-ops >= 4, LOAD_IMM with imm8 (2-byte
   form), and any image relying on FEXP/FLN/FLG2/FLDPI/FLDZ/FLD1 (they assembled to
   HALT).
