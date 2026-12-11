#pragma once
#include "../ast/demi_ast.hpp"
#include "../semantic/semantic.hpp"
#include "../../assembler/ir.hpp"
#include <vector>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace DemiLanguage {

// Generates Demi VM bytecode + IRProgram from semantically-analyzed DemiAST.
// Produces both raw bytecode (for VM execution) and IRProgram (for DASM pipeline).
struct CodegenResult {
    std::vector<uint8_t> bytecode;        // raw Demi VM bytecode
    std::string entry_label;              // entry point label name
    std::unordered_map<std::string, uint32_t> symbol_offsets; // label → bytecode offset
    std::vector<uint8_t> rodata;          // string pool appended to the native image
    // D2: bytecode offset -> 1-based source line, one entry per VM
    // instruction, ascending. Feeds the native pipeline's DWARF line
    // program (only consumed with -g).
    std::vector<std::pair<size_t, uint32_t>> line_map;
    // Extern (stdlib) function export symbols in EXTCALL id order — e.g.
    // "console_print". The VM dlopens each symbol's library .so and dlsyms
    // it; the native pipeline embeds the stdlib blob and calls directly.
    std::vector<std::string> extern_symbols;
    // Owning library per extern symbol (index-aligned with extern_symbols).
    // Empty = file include with no native backend (declarations only).
    std::vector<std::string> extern_libraries;
};

class IRGenerator {
public:
    IRGenerator();

    // Generate code from a verified module (call SemanticAnalyzer first)
    CodegenResult generate(const DemiModule& module);
    const std::vector<std::string>& get_errors() const { return errors_; }

    // Target selection: native binaries keep string literals in a .rodata
    // blob (LEA_RODATA); the VM has no rodata section and keeps the
    // byte-store lowering. Call before generate().
    void set_native_target(bool native) { native_target_ = native; }
    bool is_native_target() const { return native_target_; }

private:
    // Dotted extern name ("console.print") → EXTCALL id
    std::unordered_map<std::string, int> extern_ids_;
    std::vector<uint8_t> code_;
    std::unordered_map<std::string, uint32_t> symbols_;

    // #defineException types: ordered names (tag = index + 1) and the
    // compiled tag map for the constructor lowering.
    std::vector<std::string> exception_type_names_;
    std::unordered_map<std::string, int32_t> exception_type_tags_;
    std::vector<std::string> errors_;
    
    // Register allocator state
    int next_local_reg_ = 8;  // R8+ for local variables
    int locals_watermark_ = 8;  // highest register handed out as a named local
    std::unordered_map<std::string, int> var_regs_;  // variable name → register index

    // Stack-frame locals model: every named local (and parameter) lives at a
    // fixed dword slot inside its invocation's stack frame instead of a
    // register-window slot. Frames make recursion safe (each call gets its
    // own storage) and lift the 49-register ceiling on named locals.
    //
    // At callee entry (after handle_call): [SP]=ret, [SP+4]=old FP.
    //   Prologue: PUSH R5; MOV R5, R4          → R5 = &saved-R5;
    //             LOAD_IMM Rt, size+8; SUB64 R4, Rt → SP = R5 - size - 8
    //   Slot k (declaration order): address = R5 - offset_k, offset_k = 8+4k.
    //   The region [R5-size-8, R5-8] holds the locals; [R5-4] is free above
    //   them (below the saved R5), [R5]=saved R5, [R5+4]=ret.
    //   Epilogue: LOAD_IMM Rt, size+8; ADD64 R4, Rt (SP = R5+4 = &ret); RET
    //   — handle_ret restores both the return address and the caller's FP,
    //   so no POP R5 is needed.
    //
    // size is unknown until the body generates (synthetic for-in locals are
    // discovered mid-body), so the prologue/epilogue immediates are patched
    // afterwards. frame_offsets_ stores the positive R5-relative distance.
    std::unordered_map<std::string, int> frame_offsets_;  // local name → R5-relative offset
    int frame_size_ = 0;                                  // current frame byte size
    uint32_t frame_prologue_imm_offset_ = 0;              // code_ offset: prologue size imm
    uint32_t frame_epilogue_imm_offset_ = 0;              // code_ offset: epilogue size imm
    bool frame_model_ = true;                             // escape hatch: DEMI_NO_FRAMES=1
    bool func_uses_frames_ = false;                       // the function being generated uses frame locals

    // Address (R5 - offset) of a frame local's dword slot in scratch_reg.
    void emit_frame_addr(int scratch_reg, int offset);

    // Named-local predicate covering both storage models.
    bool has_local(const std::string& name) const;

    // Pre-scan a function body for `let` declarations so every AST-declared
    // local gets its frame slot before the prologue emits. Synthetic for-in
    // locals appear later and are appended dynamically.
    void collect_frame_locals(const DemiStmt& stmt);

    // Named-local registers (sorted, unique) that an external call must
    // preserve across the callee.
    std::vector<int> collect_saved_regs() const;

    // String literal pool: index → (offset_in_code, string_data)
    std::vector<std::pair<uint32_t, std::string>> string_pool_;

    // .rodata pool (native image): deduplicated, length-prefixed strings;
    // offset map for LEA_RODATA emission. The pool ships in CodegenResult.
    std::vector<uint8_t> rodata_pool_;
    std::unordered_map<std::string, uint32_t> string_pool_offsets_;

    // D2: bytecode offset -> 1-based source line, per generated VM
    // instruction, ascending. Shipped in CodegenResult::line_map.
    std::vector<std::pair<size_t, uint32_t>> line_map_;

    // Struct layouts: struct name → ordered field names. Field i lives at
    // byte offset i*4. Populated from the module before function codegen;
    // used by Member read/write lowering.
    std::unordered_map<std::string, std::vector<std::string>> struct_fields_;

    // Boxed locals (item 8): variables whose home register holds a VM-space
    // pointer to a heap cell (from &x). Reads/writes of boxed variables go
    // through the cell so *p and x observe each other. Cleared per function.
    std::unordered_set<std::string> var_boxes_;

    // Function-wide set of address-taken variable names, computed before the
    // body generates. Lets consult it to box a variable at declaration time
    // even when the &x appears in a later statement.
    std::unordered_set<std::string> address_taken_;

    // Emit a load of `name`'s value into dest (deref the box when boxed).
    void emit_var_load(const std::string& name, int dest_reg);
    // Emit a store of src into `name`'s home (through the box when boxed).
    void emit_var_store(const std::string& name, int src_reg);

    // Byte offset of `field` in struct `type_name`, or -1 if unknown.
    int struct_field_offset(const DemiExpr& member) const;

    // Target flag: native → strings in .rodata via LEA_RODATA; VM → byte stores
    bool native_target_ = false;

    // String heap counter — advances per string literal (starts at 0xC0)
    int string_heap_ = 0xC0;

    // Deferred string-literal placement: literal stores are emitted inline
    // with placeholder addresses, then relocated after codegen to a region
    // past the program image. A fixed low base (the old 0xC0) writes into
    // the loaded program itself — any program larger than the base
    // corrupted its own instructions on the first string evaluation.
    struct PendingString {
        std::string content;
        uint32_t final_addr = 0;                       // VM address once placed
        std::vector<std::pair<uint32_t, int>> store_patches;  // (code_ offset of STORE imm32 field, byte index)
        std::vector<uint32_t> load_patch_offsets;       // code_ offsets of LOAD_IMM imm32 fields
    };
    std::vector<PendingString> pending_strings_;
    std::unordered_map<std::string, size_t> string_pool_index_;
    
    // Current function context
    std::string current_func_;
    uint32_t func_start_offset_ = 0;

    // Statement-stream cursor for cross-statement peephole optimizations:
    // points at the sibling statement that follows the one being generated
    // (null at block end).
    const DemiStmt* stmt_next_ = nullptr;
    // Statements already emitted by a preceding coalesced run — the block
    // walker skips them. Pointers are to the enclosing block's statements.
    std::unordered_set<const DemiStmt*> stmt_emitted_ahead_;

    // Extern export symbols in id order (copied into CodegenResult)
    std::vector<std::string> extern_ids_result_;
    std::vector<std::string> extern_libraries_result_;

    // Forward-declared calls: (bytecode offset of CALL operand, function name)
    // Patched after all functions are generated — enables calling functions
    // defined later in the file (and mutual recursion).
    std::vector<std::pair<uint32_t, std::string>> pending_calls_;
    
    // Format strings: extern-id lookup by symbol + the part lowering.
    int find_extern_by_symbol(const std::string& symbol) const;
    void emit_format_part_string(const DemiExpr& part, int part_str_reg);
    // Register `text` in the string pool, emit its bytes as inline stores
    // (lazy-init, same as LiteralString), and load its address into dest_reg.
    void emit_pool_string_addr(const std::string& text, int dest_reg);
    // dst = src, via MOV64 (0x52, full 64-bit copy) when is64 else MOV.
    // Extern-call argument passing needs the 64-bit form for i64/u64 values:
    // the VM's plain MOV is mode-aware and truncates to 32 bits in 32-bit
    // mode, losing the high word of 64-bit values.
    void emit_mov_arg(int dst_reg, int src_reg, bool is64);

    // Emit helpers
    void emit_byte(uint8_t b);
    void emit_opcode(uint8_t op);
    void emit_u32(uint32_t val);
    void emit_load_imm(int reg, uint32_t val);
    void emit_label(const std::string& name);
    void patch_jump(uint32_t jump_offset, uint32_t target_offset);
    
    // Sub-generators
    void generate_function(const DemiFunction& func);
    void generate_stmt(const DemiStmt& stmt);
    void generate_block(const std::vector<std::unique_ptr<DemiStmt>>& stmts);
    void generate_expr(const DemiExpr& expr, int dest_reg);
    void emit_array_set(int arr_reg, int idx_reg, int val_reg);
    void emit_array_get(int dest_reg, int arr_reg, int idx_reg);
    void emit_array_new(int dest_reg, int size_reg);
    bool is_string_expr(const DemiExpr& expr) const;

    // Collect the names of variables address-taken (&x) anywhere inside a
    // statement subtree, so they can be boxed BEFORE the body generates.
    // A mid-body home-rewrite is unsafe: the next call's save/restore
    // snapshot resurrects the pre-boxing register content while var_boxes_
    // still claims the register holds a cell address.
    void collect_address_taken(const DemiStmt& stmt, std::unordered_set<std::string>& out) const;
    void collect_address_taken(const DemiExpr& expr, std::unordered_set<std::string>& out) const;

    // Box a variable whose home register currently holds its VALUE: alloc a
    // cell (SYS_ALLOC(8)), copy the value in, and rewrite the home register
    // to the cell address. Used at function/let entry for address-taken
    // variables — never mid-call. Struct/slice/array/pointer-typed variables
    // are skipped: their register already holds a VM-space address, so &x
    // passes it through directly.
    void emit_box_variable(const std::string& name);

    // True when a value of this type already lives at a VM-space address in
    // its home register (no boxing needed for &x).
    static bool type_holds_address(const DemiType* t);

    // Allocate a register for a local variable
    int alloc_local(const std::string& name);
    int alloc_temp();
    int get_var_reg(const std::string& name);
};

} // namespace DemiLanguage
