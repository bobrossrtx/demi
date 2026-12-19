#pragma once
#include <vector>
#include <unordered_map>
#include "x86_encoder.hpp"
#include "register_allocator.hpp"
#include "../engine/cpu.hpp"

namespace CodeGen {

// Translates D-ISA bytecode to native x86-64 machine code
class DISAToX86Compiler {
private:
    static constexpr int32_t MAX_SAVED_REGISTER_BYTES = 96;
    static constexpr int32_t SPILL_SLOT_SIZE = 8;
    // The prologue pushes 6 registers (rbp + rbx + r12-r15) after entering
    // with rsp%16 == 8 (SysV), leaving rsp%16 == 0, so the extra 8 keeps
    // internal call sites at rsp%16 == 0 (SysV) — callees (including libc
    // via extern calls) then see the standard rsp%16 == 8 entry. Without
    // it, libc's movaps/movdqa (e.g. _dl_open) fault on 8-aligned locals.
    static constexpr int32_t FRAME_ALIGN_PAD = 8;
    static constexpr int32_t SPILL_FRAME_SIZE = MAX_SAVED_REGISTER_BYTES +
                                                static_cast<int32_t>(TOTAL_REGISTERS * SPILL_SLOT_SIZE) +
                                                FRAME_ALIGN_PAD;
    // Pinned frame offsets for VM R0-R7 (argument/return registers). Every
    // function allocates these slots FIRST (compile_program), so a caller's
    // R0-R7 always sit at the same offsets — the shared INT80 runtime reads
    // the CALLER's slots through the saved RBP chain.
    static int32_t arg_slot_offset(uint8_t v) {
        return -(MAX_SAVED_REGISTER_BYTES + (static_cast<int32_t>(v) + 1) * SPILL_SLOT_SIZE);
    }

    X86Encoder encoder;
    RegisterAllocator reg_alloc;

    // Jump target resolution
    struct JumpTarget {
        size_t bytecode_address;
        X86Encoder::Label x86_label;
    };
    std::unordered_map<size_t, JumpTarget> jump_targets;
    std::unordered_map<size_t, bool> call_target_addresses; // bytecode addresses that are CALL targets (function entries)

    // Function call management
    std::vector<size_t> function_addresses;
    std::unordered_map<size_t, X86Encoder::Label> function_labels;

    // Current compilation state
    size_t current_bytecode_pos;
    const std::vector<uint8_t>* current_program;

    // Per-virtual-register state tracking
    struct VirtualRegState {
        X86Register phys;
        bool loaded;
        bool dirty;
    };
    std::unordered_map<uint8_t, VirtualRegState> reg_state_map;
    std::unordered_map<uint8_t, int32_t> spill_slots;
    std::unordered_map<uint8_t, bool> slot_contains_valid;
    // Peephole constant tracking: last compile-time constant bound to a
    // virtual register (and the physical register that holds it). Reset
    // whenever the value could have changed.
    std::unordered_map<uint8_t, X86Register> constant_regs_;
    std::unordered_map<uint8_t, uint64_t> constant_values_;
    bool function_has_calls = false;

public:
    DISAToX86Compiler() : current_bytecode_pos(0) {}

    // Main compilation interface
    // bytecode_line_map: optional mapping of bytecode offsets to source lines (for DWARF)
    // rodata: optional string pool appended after the INT80 runtime;
    // LEA_RODATA offsets resolve against the start of this blob.
    std::vector<uint8_t> compile_program(const std::vector<uint8_t>& disa_bytecode,
                                         uint32_t entry_point = 0,
                                         const std::vector<std::pair<size_t, uint32_t>>* bytecode_line_map = nullptr,
                                         bool is_64bit = true,
                                         const std::vector<uint8_t>* rodata = nullptr);

    // Get line entries generated during compilation (for DWARF .debug_line)
    const std::vector<std::pair<uint64_t, uint32_t>>& get_line_entries() const { return dwarf_line_entries; }

    // Instruction translation dispatch
    void translate_instruction(Opcode opcode, const uint8_t* operands);

    // Individual instruction handlers
    void translate_nop();
    void translate_halt();
    void translate_load_imm(uint8_t reg, uint64_t immediate);
    // Zero-extend the low 32 bits of a virtual register's physical
    // location after a 32-bit write that did not use a 32-bit opcode form
    // (e.g. a sign-extending load). MOV r32,r32 zeroes bits 32-63 per
    // x86-64 rules, matching the VM's set_register_32.
    void truncate32(uint8_t virt_reg, X86Register phys) {
        encoder.emit_mov_reg_reg32(phys, phys);
        mark_dirty(virt_reg);
    }

    void translate_add(uint8_t dst_reg, uint8_t src_reg);
    void translate_sub(uint8_t dst_reg, uint8_t src_reg);
    void translate_mov(uint8_t dst_reg, uint8_t src_reg);
    void translate_cmp(uint8_t reg1, uint8_t reg2);
    void translate_inc(uint8_t reg);
    void translate_dec(uint8_t reg);
    void translate_neg(uint8_t reg);
    void translate_not(uint8_t reg);
    void translate_mul(uint8_t dst_reg, uint8_t src_reg);
    void translate_div(uint8_t dst_reg, uint8_t src_reg, bool is32 = false);
    void translate_mod(uint8_t dst_reg, uint8_t src_reg, bool is32 = false);
    void translate_and(uint8_t dst_reg, uint8_t src_reg);
    void translate_or(uint8_t dst_reg, uint8_t src_reg);
    void translate_xor(uint8_t dst_reg, uint8_t src_reg);
    void translate_shl(uint8_t dst_reg, uint8_t amount);
    void translate_shr(uint8_t dst_reg, uint8_t amount);

    // Control flow
    void translate_jmp(uint32_t target_address);
    void translate_jz(uint32_t target_address);
    void translate_jnz(uint32_t target_address);
    void translate_js(uint32_t target_address);
    void translate_jns(uint32_t target_address);
    void translate_jc(uint32_t target_address);
    void translate_jnc(uint32_t target_address);
    void translate_jo(uint32_t target_address);
    void translate_jno(uint32_t target_address);
    void translate_jg(uint32_t target_address);
    void translate_jl(uint32_t target_address);
    void translate_jge(uint32_t target_address);
    void translate_jle(uint32_t target_address);
    void translate_call(uint32_t target_address);
    void translate_ret();
    void translate_exception_family();

    // Memory operations
    void translate_load(uint8_t dst_reg, uint8_t addr_reg, int32_t offset, bool force_wide = false);
    void translate_store_imm(uint8_t src_reg, const uint8_t* operands, bool force_wide = false);
    void translate_store(uint8_t addr_reg, int32_t offset, uint8_t src_reg);
    void translate_loadr(uint8_t dst_reg, uint8_t addr_reg);
    void translate_storer(uint8_t addr_reg, uint8_t src_reg);
    void translate_lea(uint8_t dst_reg, uint32_t addr);
    void translate_lea_rodata(uint8_t dst_reg, uint32_t rodata_offset);
    void translate_swap(uint8_t reg, uint32_t vm_addr);

    // I/O operations
    void translate_in(uint8_t reg, uint8_t port);
    void translate_out(uint8_t reg, uint8_t port);
    void translate_inb(uint8_t reg, uint8_t port);
    void translate_outb(uint8_t reg, uint8_t port);
    void translate_inw(uint8_t reg, uint8_t port);
    void translate_outw(uint8_t reg, uint8_t port);
    void translate_inl(uint8_t reg, uint8_t port);
    void translate_outl(uint8_t reg, uint8_t port);
    void translate_instr(uint8_t reg, uint8_t port);
    void translate_outstr(uint8_t reg, uint8_t port);

    // FPU operations
    void translate_fld(const uint8_t* operands);
    void translate_fst(const uint8_t* operands, bool pop_after_store);
    void translate_fild(const uint8_t* operands);
    void translate_fist(const uint8_t* operands, bool pop_after_store);
    void translate_fadd(const uint8_t* operands);
    void translate_fsub(const uint8_t* operands);
    void translate_fmul(const uint8_t* operands);
    void translate_fdiv(const uint8_t* operands);
    void translate_finit();
    void translate_fclex();
    void translate_fstcw(const uint8_t* operands);
    void translate_fldcw(const uint8_t* operands);
    void translate_fstsw(const uint8_t* operands);
    void translate_fpu_unary(uint8_t opcode1, uint8_t opcode2);
    void translate_ftan();
    void translate_fcompp(bool unordered_compare);

    // Stack operations
    void translate_push(uint8_t reg);
    void translate_pop(uint8_t reg);
    void translate_push_arg();
    void translate_pop_arg();
    void translate_push_flag();
    void translate_pop_flag();

    // Prologue/epilogue
    void setup_function_prologue();
    void setup_function_epilogue();
    void emit_stack_frame_setup(size_t local_vars_size);
    void emit_stack_frame_teardown();

    // Jump target management
    void scan_for_jump_targets(const std::vector<uint8_t>& bytecode);
    void resolve_jump_targets();
    X86Encoder::Label& get_or_create_label(size_t bytecode_address);

    // Runtime support
    void emit_runtime_call(const char* function_name);
    void emit_device_io_call(uint16_t device_id, bool is_input);

    // Optimization passes
    void optimize_register_usage();
    void eliminate_redundant_moves();
    void fold_constant_operations();

    // Debug and analysis
    void print_compilation_stats() const;
    size_t get_code_size() const { return encoder.size(); }

private:
    // Internal register management
    void emit_function_prologue();
    void emit_function_epilogue();
    void emit_callee_prologue();
    void emit_runtime_fallback(const char* reason);

    X86Register acquire_physical(uint8_t virt_reg);
    int32_t ensure_spill_slot(uint8_t virt_reg);
    void restore_virtual_value(uint8_t virt_reg, X86Register phys);
    void spill_virtual_value(uint8_t virt_reg, X86Register phys);
    void clear_cached_registers();
    void load_register(uint8_t virt_reg, X86Register phys);
    void store_register(uint8_t virt_reg, X86Register phys);
    void mark_dirty(uint8_t virt_reg);
    // INT 0x80 syscall translation
    void translate_int80();

    // Shared INT80 runtime: emitted once per program after all translated
    // code. Each INT80 site passes its own RBP in RAX and calls this
    // routine; the routine reads/writes the caller's pinned R0-R7 slots
    // through that base.
    void emit_int80_runtime();
    X86Encoder::Label int80_runtime_label_;
    bool int80_runtime_emitted_ = false;
    bool int80_used_ = false;
    // .rodata blob (item 2): LEA_RODATA instructions reference offsets into
    // a pool appended after the INT80 runtime. Because the runtime size is
    // unknown at LEA-emit time, each site records a fixup patched after the
    // final layout: {position_of_rel32, rodata_offset}.
    struct RodataFixup { size_t rel32_pos; uint64_t rodata_offset; };
    std::vector<RodataFixup> rodata_fixups_;
    bool rodata_used_ = false;
    size_t rodata_min_size_ = 0;
    // WIDE prefix latch (item 6): set by the WIDE opcode, consumed by the
    // next LOAD/STORE/SWAP to select native dword memory access.
    bool wide_pending_ = false;

    // Extern library lowering (see set_extern_library)
    std::shared_ptr<std::vector<uint8_t>> extern_blob_;
    std::unordered_map<uint64_t, uint64_t> extern_symbol_offsets_;
    struct ExternFixup { size_t rel32_pos; uint64_t blob_offset; };
    std::vector<ExternFixup> extern_fixups_;
    void emit_extern_call(uint64_t blob_offset);

    // Undefined external symbols referenced by the blob (dlopen/X11 for
    // the window bindings): {blob offset, symbol name}. After the layout
    // is final these become image offsets; the ELF emitter builds the
    // dynamic-linking plumbing (PLT/GOT/.dynamic) for them.
    std::vector<std::pair<uint64_t, std::string>> extern_undefined_;
    std::vector<std::pair<uint64_t, std::string>> undefined_sites_;
    std::vector<std::pair<uint64_t, uint64_t>> function_native_entries_; // (bytecode pos, native pos)
public:
    // Image offsets (within the compiled code) of undefined-symbol call
    // sites, available after compile_program.
    const std::vector<std::pair<uint64_t, std::string>>& undefined_sites() const {
        return undefined_sites_;
    }

    // D3: native code offsets of function entries (CALL targets),
    // (bytecode position, native offset within the compiled code),
    // available after compile_program. Feeds the ELF emitter's
    // per-function symbol table.
    const std::vector<std::pair<uint64_t, uint64_t>>& function_native_entries() const {
        return function_native_entries_;
    }

public:
    bool rodata_used() const { return rodata_used_; }
    size_t rodata_min_size() const { return rodata_min_size_; }

    // Extern (stdlib) calls: INT 0x81 sites lower to direct CALLs into a
    // pre-linked library blob appended after the .rodata pool. The blob is
    // fully relocated before compilation (absolute fixups resolved against
    // the blob's final VA), so only {extern id → blob offset} is needed
    // here; call sites record rel32 fixups patched after the layout is
    // final.
    void set_extern_library(std::vector<uint8_t> blob,
                            std::unordered_map<uint64_t, uint64_t> symbol_offsets,
                            std::vector<std::pair<uint64_t, std::string>> undefined_relocs = {}) {
        extern_blob_ = std::make_shared<std::vector<uint8_t>>(std::move(blob));
        extern_symbol_offsets_ = std::move(symbol_offsets);
        extern_undefined_ = std::move(undefined_relocs);
    }
    bool extern_library_used() const { return !extern_symbol_offsets_.empty(); }

    // Register management helpers used by syscall translation
    void flush_register(uint8_t virt_reg);
    void flush_all_registers();
    void flush_all_cached_registers();
    X86Register get_loaded_physical(uint8_t virt_reg);
    X86Register get_writable_physical(uint8_t virt_reg);

    // Data section support
    void emit_data_initialization(const std::vector<uint8_t>& bytecode, uint32_t entry_point);

    // Immediate extraction helpers
    uint32_t read_imm32(const uint8_t* ptr) const;
    uint64_t read_imm64_ptr(const uint8_t* ptr) const;

    // 4-byte load/store composition against the VM memory base (RSI):
    // load32  → dst = dword at [RSI + vm_offset] (zero-extended)
    // store32 → dword from src stored little-endian at [RSI + vm_offset]
    void emit_load32_vm(X86Register dst, uint32_t vm_offset);
    void emit_store32_vm(uint32_t vm_offset, X86Register src);

    // Native heap arena resolution (INT80 runtime only):
    // The _start stub mmaps 1 MiB and stores its base at [RSI+0x1FF8].
    // VM addresses >= HEAP_ARENA_BASE (0x10000) resolve to
    //   arena_base + (vm_addr - HEAP_ARENA_BASE);
    // lower addresses resolve to RSI + vm_addr (stack buffer).
    // emit_resolve_vm_addr(dst, vm_reg):
    //   dst = real pointer for the VM address in vm_reg. Clobbers dst.
    static constexpr uint32_t HEAP_ARENA_BASE = 0x10000;
    // [RSI+0x1FF8] = mmap'd scratch arena base (stub-recorded; unused by
    // the .dem runtime — the heap lives in VM memory at 0x10000).
    static constexpr int32_t  ARENA_BASE_SLOT = 0x1FF8;
    static constexpr int32_t  HEAP_TOP_SLOT   = 0x1FF0; // [RSI+slot] = heap top (arena offset)
    // [RSI+slot] = process entry RSP (kernel argv block: [rsp]=argc,
    // [rsp+8+i*8]=argv[i]) — stashed by the _start stub before it builds
    // its own stack frames. Consumed by SYS_ARGC/SYS_ARGV.
    // Placement: 0x300000 = the mmap'd VM region's tail (region size is
    // vm_mem 0x200000 + arena 0x100000 + guard 4096). Low VM addresses are
    // program data/scratch, 0x10000..0x110000 is heap, 0x200000 is the
    // stack top — 0x300000 is mapped but written by nothing else.
    static constexpr int32_t  ARGV_RSP_SLOT   = 0x300000;
    // VM SP/FP hand-off cells for .dem stack frames (see translate_call):
    // the caller stores its R4/R5 slot values before a VM-function call and
    // the callee prologue imports them — SysV argument registers only cover
    // R0-R3, and the frame model builds its locals relative to R5.
    static constexpr int32_t  VM_SP_SLOT      = 0x1FE8; // [RSI+slot] = caller VM R4
    static constexpr int32_t  VM_FP_SLOT      = 0x1FE0; // [RSI+slot] = caller VM R5
    void emit_resolve_vm_addr(X86Register dst, X86Register vm_reg);

    void begin_fpu_sequence();
    void finish_fpu_sequence();
    void emit_x87_mem_op(uint8_t opcode, uint8_t reg_opcode);
    void emit_x87_truncation_enter();
    void emit_x87_truncation_exit();
    void emit_vmaddr_in_rax(uint32_t vm_addr);
    void emit_fpu_immediate_double(uint64_t raw_double, uint8_t opcode, uint8_t reg_opcode);
    void emit_fpu_immediate_int32(int32_t value, uint8_t opcode, uint8_t reg_opcode);
    void emit_x87_raw_op(uint8_t opcode1, uint8_t opcode2);
    void emit_fpu_compare_flags();

    // DWARF line tracking
    const std::vector<std::pair<size_t, uint32_t>>* bytecode_line_map = nullptr;
    std::vector<std::pair<uint64_t, uint32_t>> dwarf_line_entries; // (native_addr, source_line)
};

} // namespace CodeGen
