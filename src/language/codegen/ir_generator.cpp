#include "ir_generator.hpp"
#include "../../isa/opcodes.hpp"
#include "../../assembler/demi_assembler.hpp"
#include "../../config.hpp"
#include <algorithm>
#include <cstdlib>
#include <sstream>
#include <iostream>

namespace DemiLanguage {

// VM calling convention: parameter slots map to registers R0-R3 and R6-R7.
// R4 (SP) and R5 (FP) are reserved by the engine and must never receive
// arguments. Slot 6+ has no register — calls with more parameters are a
// semantic error (SEM_PARAM_OVERFLOW).
static constexpr size_t kMaxParamSlots = 6;
static int param_slot_reg(size_t slot) {
    return slot < 4 ? static_cast<int>(slot) : static_cast<int>(slot + 2);
}

// Registers the generated code may use for locals/temps. Everything outside
// these bands is machine state: segments (16-21), control (31-49 where RIP
// aliases the PC — writing a saved temp there hijacks control flow on the
// next POP), XMM/FPU (50-101), stack/memory control (134+).
static bool valid_local_reg(int reg) {
    return (reg >= 8 && reg < 16) || (reg >= 22 && reg < 31) ||
           (reg >= 102 && reg < 134);
}

// VM opcode constants: aliases into the single ISA table
// (src/isa/opcodes.hpp). Kept as OP_-prefixed names so emission sites
// stay unchanged; the values live only in demi::isa now.
namespace {
constexpr uint8_t OP_NOP = static_cast<uint8_t>(demi::isa::Opcode::NOP);
constexpr uint8_t OP_LOAD_IMM = static_cast<uint8_t>(demi::isa::Opcode::LOAD_IMM);
constexpr uint8_t OP_ADD = static_cast<uint8_t>(demi::isa::Opcode::ADD);
constexpr uint8_t OP_SUB = static_cast<uint8_t>(demi::isa::Opcode::SUB);
constexpr uint8_t OP_MOV = static_cast<uint8_t>(demi::isa::Opcode::MOV);
constexpr uint8_t OP_JMP = static_cast<uint8_t>(demi::isa::Opcode::JMP);
constexpr uint8_t OP_LOAD = static_cast<uint8_t>(demi::isa::Opcode::LOAD);
constexpr uint8_t OP_STORE = static_cast<uint8_t>(demi::isa::Opcode::STORE);
constexpr uint8_t OP_PUSH = static_cast<uint8_t>(demi::isa::Opcode::PUSH);
constexpr uint8_t OP_POP = static_cast<uint8_t>(demi::isa::Opcode::POP);
constexpr uint8_t OP_CMP = static_cast<uint8_t>(demi::isa::Opcode::CMP);
constexpr uint8_t OP_JZ = static_cast<uint8_t>(demi::isa::Opcode::JZ);
constexpr uint8_t OP_JNZ = static_cast<uint8_t>(demi::isa::Opcode::JNZ);
constexpr uint8_t OP_JS = static_cast<uint8_t>(demi::isa::Opcode::JS);
constexpr uint8_t OP_JNS = static_cast<uint8_t>(demi::isa::Opcode::JNS);
constexpr uint8_t OP_JC = static_cast<uint8_t>(demi::isa::Opcode::JC);
constexpr uint8_t OP_JNC = static_cast<uint8_t>(demi::isa::Opcode::JNC);
constexpr uint8_t OP_JG = static_cast<uint8_t>(demi::isa::Opcode::JG);
constexpr uint8_t OP_JL = static_cast<uint8_t>(demi::isa::Opcode::JL);
constexpr uint8_t OP_JGE = static_cast<uint8_t>(demi::isa::Opcode::JGE);
constexpr uint8_t OP_JLE = static_cast<uint8_t>(demi::isa::Opcode::JLE);
constexpr uint8_t OP_CALL = static_cast<uint8_t>(demi::isa::Opcode::CALL);
constexpr uint8_t OP_RET = static_cast<uint8_t>(demi::isa::Opcode::RET);
constexpr uint8_t OP_MUL = static_cast<uint8_t>(demi::isa::Opcode::MUL);
constexpr uint8_t OP_DIV = static_cast<uint8_t>(demi::isa::Opcode::DIV);
constexpr uint8_t OP_MOD = static_cast<uint8_t>(demi::isa::Opcode::MOD);
constexpr uint8_t OP_SUB64 = static_cast<uint8_t>(demi::isa::Opcode::SUB64);
constexpr uint8_t OP_ADD64 = static_cast<uint8_t>(demi::isa::Opcode::ADD64);
constexpr uint8_t OP_INC = static_cast<uint8_t>(demi::isa::Opcode::INC);
constexpr uint8_t OP_DEC = static_cast<uint8_t>(demi::isa::Opcode::DEC);
constexpr uint8_t OP_AND = static_cast<uint8_t>(demi::isa::Opcode::AND);
constexpr uint8_t OP_OR = static_cast<uint8_t>(demi::isa::Opcode::OR);
constexpr uint8_t OP_XOR = static_cast<uint8_t>(demi::isa::Opcode::XOR);
constexpr uint8_t OP_NOT = static_cast<uint8_t>(demi::isa::Opcode::NOT);
constexpr uint8_t OP_SHL = static_cast<uint8_t>(demi::isa::Opcode::SHL);
constexpr uint8_t OP_SHR = static_cast<uint8_t>(demi::isa::Opcode::SHR);
constexpr uint8_t OP_LEA_RODATA = static_cast<uint8_t>(demi::isa::Opcode::LEA_RODATA);
constexpr uint8_t OP_WIDE = static_cast<uint8_t>(demi::isa::Opcode::WIDE);
constexpr uint8_t OP_HALT = static_cast<uint8_t>(demi::isa::Opcode::HALT);
} // namespace

IRGenerator::IRGenerator() {}

void IRGenerator::emit_byte(uint8_t b) { code_.push_back(b); }
void IRGenerator::emit_opcode(uint8_t op) { emit_byte(op); }

void IRGenerator::emit_u32(uint32_t val) {
    emit_byte(val & 0xFF);
    emit_byte((val >> 8) & 0xFF);
    emit_byte((val >> 16) & 0xFF);
    emit_byte((val >> 24) & 0xFF);
}

void IRGenerator::emit_load_imm(int reg, uint32_t val) {
    emit_opcode(OP_LOAD_IMM);
    emit_byte(static_cast<uint8_t>(reg));
    emit_u32(val);
}

void IRGenerator::emit_label(const std::string& name) {
    symbols_[name] = static_cast<uint32_t>(code_.size());
}

void IRGenerator::patch_jump(uint32_t jump_offset, uint32_t target_offset) {
    code_[jump_offset + 1] = target_offset & 0xFF;
    code_[jump_offset + 2] = (target_offset >> 8) & 0xFF;
    code_[jump_offset + 3] = (target_offset >> 16) & 0xFF;
    code_[jump_offset + 4] = (target_offset >> 24) & 0xFF;
}

// Window-aware temporary register allocation — applies the same safe-window
// logic as alloc_local (R8-R15, R22-R30, R102-R133). All alloc_temp()
// sites must go through this so temps never land in machine-state registers.
int IRGenerator::alloc_temp() {
    // Range checks, not equality: the statement-temp reclaim path can move
    // next_local_reg_ past a boundary directly, and an equality test would
    // then hand out registers in the skipped reserved bands (segments,
    // control, debug/RIP/RFLAGS, XMM) — a local landing in the RIP register
    // hijacks control flow on every write.
    if (next_local_reg_ >= 16 && next_local_reg_ < 22) {
        next_local_reg_ = 22;
    }
    if (next_local_reg_ >= 31 && next_local_reg_ < 102) {
        next_local_reg_ = 102;
    }
    if (next_local_reg_ > 133) {
        errors_.push_back("Too many simultaneous temporaries (register model limit)");
        return 0;
    }
    return next_local_reg_++;
}

int IRGenerator::alloc_local(const std::string& name) {
    if (frame_model_ && getenv("DEMI_NO_FRAMES") == nullptr) {
        // Frame slot: named locals live in the invocation's stack frame.
        // AST-declared locals got their slot in the pre-scan (stable order);
        // synthetic for-in locals land here mid-body — the prologue/epilogue
        // immediates are patched after generation.
        auto it = frame_offsets_.find(name);
        if (it == frame_offsets_.end()) {
            frame_size_ += 4;
            frame_offsets_[name] = 8 + frame_size_;  // R5-relative
        }
        if (getenv("DASM_TRACE")) fprintf(stderr, "[frame] %s @ R5-%d (size=%d)\n",
                                          name.c_str(), frame_offsets_[name], frame_size_);
        return -1;  // no register home — all access goes through the frame
    }
    // Skip the VM's special-purpose registers:
    //   R16-R21  segment registers
    //   R22-R30  control registers (safe - engine never touches them)
    //   R31-R49  debug/RIP/RFLAGS (RIP aliases the PC - writing a local
    //            there hijacks control flow!)
    //   R50-R101 XMM/FPU pairs (FPU/SIMD subsystem)
    //   R134-137 stack/memory control
    // Safe windows: R8-R15 (GPR), R22-R30 (control), R102-R133 (YMM upper
    // halves - no YMM ops are implemented, so nothing writes them).
    int reg = alloc_temp();
    if (reg > locals_watermark_) {
        locals_watermark_ = reg;
    }
    if (getenv("DASM_TRACE")) fprintf(stderr, "[alloc] %s -> R%d (next=%d)\n", name.c_str(), reg, next_local_reg_);
    var_regs_[name] = reg;
    return reg;
}

int IRGenerator::get_var_reg(const std::string& name) {
    auto it = var_regs_.find(name);
    return (it != var_regs_.end()) ? it->second : -1;
}

// Stack-frame locals — see ir_generator.hpp for the layout contract.

bool IRGenerator::has_local(const std::string& name) const {
    return var_regs_.count(name) > 0 || frame_offsets_.count(name) > 0;
}

void IRGenerator::emit_frame_addr(int scratch_reg, int offset) {
    // scratch = R5 - offset (the slot's address; offsets are R5-relative
    // distances into the callee's locals region below the ret chain).
    // SUB64 keeps the full 64-bit stack address. The delta temp is scoped:
    // it is dead the moment SUB64 retires, so the window cursor rolls back
    // — otherwise nested expression evaluation burns the temp budget.
    emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(scratch_reg)); emit_byte(5);
    int saved_next = next_local_reg_;
    int delta_reg = alloc_temp();
    emit_load_imm(delta_reg, static_cast<uint32_t>(offset));
    emit_opcode(OP_SUB64);
    emit_byte(static_cast<uint8_t>(scratch_reg));
    emit_byte(static_cast<uint8_t>(delta_reg));
    next_local_reg_ = saved_next;
}

void IRGenerator::collect_frame_locals(const DemiStmt& stmt) {
    if (stmt.kind == StmtKind::Let) {
        if (!frame_offsets_.count(stmt.var_name)) {
            frame_size_ += 4;
            frame_offsets_[stmt.var_name] = 8 + frame_size_;  // R5-relative
        }
    }
    // The catch variable is a frame slot the Try lowering allocates —
    // reserve it during the scan so the prologue's size is final.
    if (stmt.kind == StmtKind::Try && !stmt.catch_var.empty() &&
        !frame_offsets_.count(stmt.catch_var)) {
        frame_size_ += 4;
        frame_offsets_[stmt.catch_var] = 8 + frame_size_;
    }
    for (const auto& s : stmt.body) {
        if (s) collect_frame_locals(*s);
    }
    for (const auto& s : stmt.catch_body) {
        if (s) collect_frame_locals(*s);
    }
    if (stmt.for_init) collect_frame_locals(*stmt.for_init);
    if (stmt.for_step) collect_frame_locals(*stmt.for_step);
    // assign_target/assign_value/var_init/return_expr contain no Lets.
}

int IRGenerator::struct_field_offset(const DemiExpr& member) const {
    // member: `.field` applied to base. Resolve the base's struct type:
    // the semantic pass stamps expr_type on identifiers; fall back to the
    // legacy demo layout when the type is unknown. A pointer base
    // (`pp.field`, the arrow sugar) resolves through the pointee type.
    std::string struct_name;
    if (member.left && member.left->expr_type) {
        const DemiType* t = member.left->expr_type.get();
        if (t->kind == TypeKind::Pointer && t->inner) t = t->inner.get();
        struct_name = t->name;
    }
    auto it = struct_fields_.find(struct_name);
    if (it != struct_fields_.end()) {
        int idx = 0;
        for (const auto& f : it->second) {
            if (f == member.literal) return idx * 4;
            idx++;
        }
        return -1; // unknown field in a known struct
    }
    // Legacy fallback (pre-#6 demo layout): x=0, y=4, z=8, w=12
    if (member.literal == "y") return 4;
    if (member.literal == "z") return 8;
    if (member.literal == "w") return 12;
    return 0;
}

void IRGenerator::emit_var_load(const std::string& name, int dest_reg) {
    auto fo = frame_offsets_.find(name);
    if (fo != frame_offsets_.end()) {
        // Frame local: dest = [R5 - off], one extra deref when boxed
        // (the slot holds the box cell's address). The scratch temp is
        // scoped to this accessor — it is dead once the last LOADR emits.
        int saved_next = next_local_reg_;
        int tmp = alloc_temp();
        emit_frame_addr(tmp, fo->second);
        if (var_boxes_.count(name)) {
            // Two distinct temps: LOADR with dst == addr would clobber the
            // resolved address mid-load in the native translator (the VM
            // tolerates it, the x86 path does not).
            int cell = alloc_temp();
            emit_opcode(OP_WIDE);
            emit_opcode(0x41); emit_byte(static_cast<uint8_t>(cell)); emit_byte(static_cast<uint8_t>(tmp));  // cell = [slot]
            emit_opcode(OP_WIDE);
            emit_opcode(0x41); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(static_cast<uint8_t>(cell)); // dest = [cell]
        } else {
            emit_opcode(OP_WIDE);
            emit_opcode(0x41); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(static_cast<uint8_t>(tmp)); // dest = [slot]
        }
        next_local_reg_ = saved_next;
        return;
    }
    int src = get_var_reg(name);
    if (src < 0) return;
    if (var_boxes_.count(name)) {
        // Boxed: the register holds a cell address — WIDE + LOADR deref
        emit_opcode(OP_WIDE);
        emit_opcode(0x41); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(static_cast<uint8_t>(src)); // LOADR dest, [src]
    } else {
        emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(static_cast<uint8_t>(src));
    }
}

void IRGenerator::emit_var_store(const std::string& name, int src_reg) {
    auto fo = frame_offsets_.find(name);
    if (fo != frame_offsets_.end()) {
        // Frame local: [R5 - off] = src, through the box cell when boxed.
        // The scratch temp is scoped to this accessor.
        int saved_next = next_local_reg_;
        int tmp = alloc_temp();
        emit_frame_addr(tmp, fo->second);
        if (var_boxes_.count(name)) {
            emit_opcode(OP_WIDE);
            emit_opcode(0x41); emit_byte(static_cast<uint8_t>(tmp)); emit_byte(static_cast<uint8_t>(tmp));  // cell = [slot]
            emit_opcode(OP_WIDE);
            emit_opcode(0x43); emit_byte(static_cast<uint8_t>(tmp)); emit_byte(static_cast<uint8_t>(src_reg)); // [cell] = src
        } else {
            emit_opcode(OP_WIDE);
            emit_opcode(0x43); emit_byte(static_cast<uint8_t>(tmp)); emit_byte(static_cast<uint8_t>(src_reg)); // [slot] = src
        }
        next_local_reg_ = saved_next;
        return;
    }
    int dst = get_var_reg(name);
    if (dst < 0) return;
    if (var_boxes_.count(name)) {
        // Boxed: store through the cell — WIDE + STORER [dst], src
        // (src_reg may BE dst's register; STORER reads src after computing
        // the address, and the DISA translator loads both before storing,
        // so same-register is safe.)
        emit_opcode(0x43); emit_byte(static_cast<uint8_t>(dst)); emit_byte(static_cast<uint8_t>(src_reg)); // STORER
    } else {
        emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dst)); emit_byte(static_cast<uint8_t>(src_reg));
    }
}

// === Main generation ===

// Register `text` in the string pool, emit its bytes as inline stores
// (lazy-init, same as LiteralString), and load its final address into
// dest_reg. The relocation pass patches both the stores and the load.
void IRGenerator::emit_pool_string_addr(const std::string& text, int dest_reg) {
    size_t slot;
    auto found = string_pool_index_.find(text);
    if (found != string_pool_index_.end()) {
        slot = found->second;
    } else {
        slot = pending_strings_.size();
        string_pool_index_.emplace(text, slot);
        PendingString ps;
        ps.content = text;
        pending_strings_.push_back(std::move(ps));
    }
    PendingString& ps = pending_strings_[slot];
    constexpr int kStrScratch = 7;  // R7: unused by the engine's register ABI
    for (int i = 0; i < static_cast<int>(text.size()); ++i) {
        emit_load_imm(kStrScratch, static_cast<uint8_t>(text[i]));
        ps.store_patches.emplace_back(static_cast<uint32_t>(code_.size() + 2), i);
        emit_opcode(0x07); emit_byte(kStrScratch);
        emit_u32(0);  // placeholder — patched to final_addr
    }
    emit_load_imm(kStrScratch, 0);  // NUL terminator
    ps.store_patches.emplace_back(static_cast<uint32_t>(code_.size() + 2),
                                  static_cast<int>(text.size()));
    emit_opcode(0x07); emit_byte(kStrScratch);
    emit_u32(0);
    emit_load_imm(dest_reg, 0);
    ps.load_patch_offsets.push_back(static_cast<uint32_t>(code_.size() - 4));
}

// dst = src via MOV (32-bit, mode-aware) or MOV64 (full 64-bit copy).
// Extern-call argument passing needs the 64-bit form for i64/u64 values:
// the VM's plain MOV truncates to 32 bits in 32-bit mode.
void IRGenerator::emit_mov_arg(int dst_reg, int src_reg, bool is64) {
    if (is64) {
        emit_opcode(0x52);  // MOV64
        emit_byte(static_cast<uint8_t>(dst_reg));
        emit_byte(static_cast<uint8_t>(src_reg));
    } else {
        emit_opcode(OP_MOV);
        emit_byte(static_cast<uint8_t>(dst_reg));
        emit_byte(static_cast<uint8_t>(src_reg));
    }
}

// Find the EXTCALL id of an extern by its native symbol (e.g.
// "text_str_concat"), or -1 when the program didn't include it.
int IRGenerator::find_extern_by_symbol(const std::string& symbol) const {
    for (size_t i = 0; i < extern_ids_result_.size(); ++i) {
        if (extern_ids_result_[i] == symbol) {
            auto it = extern_ids_.find(
                [&]{
                    for (const auto& [n, id] : extern_ids_) {
                        if (id == static_cast<int>(i)) return n;
                    }
                    return std::string();
                }());
            if (it != extern_ids_.end()) return it->second;
        }
    }
    return -1;
}

CodegenResult IRGenerator::generate(const DemiModule& module) {
    code_.clear();
    symbols_.clear();
    pending_calls_.clear();
    var_regs_.clear();
    rodata_pool_.clear();
    string_pool_offsets_.clear();
    pending_strings_.clear();
    exception_type_tags_.clear();
    exception_type_names_.clear();
    string_pool_index_.clear();
    struct_fields_.clear();
    line_map_.clear();
    next_local_reg_ = 8;
    locals_watermark_ = 8;
    extern_ids_.clear();
    extern_ids_result_.clear();
    extern_libraries_result_.clear();

    // Record struct layouts for Member read/write lowering (item 6):
    // field i of a struct sits at byte offset i*4.
    for (auto& st : module.structs) {
        std::vector<std::string> fields;
        for (auto& f : st->fields) fields.push_back(std::get<0>(f));
        struct_fields_[st->name] = std::move(fields);
    }

    // Extern functions from .demh includes: dotted name → EXTCALL id.
    // sys.* and array.* stay compiler intrinsics (INT 0x80 subcalls) — they
    // are declared in .demh for type checking only, so they are not
    // registered for external dispatch. Their result slot stays empty to
    // keep ids aligned with declaration order.
    static const char* kIntrinsicNamespaces[] = {"sys.", "array."};
    for (size_t i = 0; i < module.extern_functions.size(); ++i) {
        const std::string& name = module.extern_functions[i]->name;
        bool intrinsic = false;
        for (const char* ns : kIntrinsicNamespaces) {
            if (name.rfind(ns, 0) == 0) { intrinsic = true; break; }
        }
        if (!intrinsic) {
            extern_ids_[name] = static_cast<int>(i);
        }
        extern_ids_result_.push_back(intrinsic ? std::string() : module.extern_functions[i]->symbol);
        extern_libraries_result_.push_back(intrinsic ? std::string() : module.extern_functions[i]->library);
    }

    // Emit entry trampoline. With #defineException types present the
    // trampoline wraps main in a top-level catch: an exception escaping
    // main lands in the handler, which calls each registered failsafe
    // whose type tag matches the active exception (the user's DB-shutdown
    // guarantee), then re-panics via THROW with no pads left.
    bool has_exception_types = !module.exception_types.empty();
    if (has_exception_types) {
        // Type tags: declaration order, first = 1. Tags are compile-time
        // constants shared with the generated Exception(...) constructions
        // via exception_type_tags_ (filled below).
        for (size_t i = 0; i < module.exception_types.size(); ++i) {
            // The failsafe fn name is "__exception_failsafe_<Type>"; the
            // constructor and the tag map key on the clean type name.
            const std::string prefix = "__exception_failsafe_";
            std::string type_name = module.exception_types[i]->name;
            if (type_name.rfind(prefix, 0) == 0) {
                type_name = type_name.substr(prefix.size());
            }
            exception_type_tags_[type_name] = static_cast<int32_t>(i + 1);
            exception_type_names_.push_back(type_name);
        }
    }
    if (has_exception_types) {
        //   TRY_PUSH <handler>
        //   CALL main
        //   TRY_POP
        //   HALT
        // handler: for each type (tag = i+1), load [R0] (the exception
        // object), compare the tag, and call the matching failsafe; after
        // the chain, re-THROW with no pads left (unhandled panic).
        // The trampoline needs a real frame: the unwinder verifies a pad's
        // FP by walking the R5 chain, so the trampoline's pad must sit on it.
        emit_opcode(OP_PUSH); emit_byte(5);
        emit_opcode(OP_MOV); emit_byte(5); emit_byte(4);
        emit_opcode(0x42); emit_byte(0x01);
        uint32_t tramp_pad_off = static_cast<uint32_t>(code_.size());
        emit_u32(0);   // handler PC placeholder
        emit_opcode(OP_CALL);
        emit_u32(0);   // main addr placeholder
        emit_opcode(0x42); emit_byte(0x02);   // TRY_POP (normal path)
        emit_opcode(OP_MOV); emit_byte(4); emit_byte(5);
        emit_opcode(OP_POP); emit_byte(5);
        emit_opcode(OP_HALT);

        // Handler: read the tag from [R0+0] and dispatch.
        uint32_t handler_pc = static_cast<uint32_t>(code_.size());
        code_[tramp_pad_off] = handler_pc & 0xFF;
        code_[tramp_pad_off + 1] = (handler_pc >> 8) & 0xFF;
        code_[tramp_pad_off + 2] = (handler_pc >> 16) & 0xFF;
        code_[tramp_pad_off + 3] = (handler_pc >> 24) & 0xFF;
        // R0 already holds the exception object (the unwinder set it).
        // R13 is not part of the safe temp window but R8+ are — use temps.
        int obj_reg = alloc_temp();
        emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(obj_reg)); emit_byte(0);
        int tag_reg = alloc_temp();
        emit_opcode(OP_WIDE);
        emit_opcode(0x41); emit_byte(static_cast<uint8_t>(tag_reg));
        emit_byte(static_cast<uint8_t>(obj_reg));   // tag = [obj+0]
        for (size_t i = 0; i < module.exception_types.size(); ++i) {
            int cmp_reg = alloc_temp();
            emit_load_imm(cmp_reg, static_cast<uint32_t>(i + 1));
            emit_opcode(OP_CMP); emit_byte(static_cast<uint8_t>(tag_reg));
            emit_byte(static_cast<uint8_t>(cmp_reg));
            uint32_t jne_off = static_cast<uint32_t>(code_.size());
            emit_opcode(OP_JNZ); emit_u32(0);      // skip when tag != i+1
            int zero_reg = alloc_temp();
            emit_load_imm(zero_reg, 0);
            // The failsafe clobbers caller-saved regs (R8-R11 included) —
            // preserve the exception object across the call.
            emit_opcode(OP_PUSH); emit_byte(static_cast<uint8_t>(obj_reg));
            uint32_t call_off = static_cast<uint32_t>(code_.size());
            emit_opcode(OP_CALL); emit_u32(0);      // failsafe addr patched below
            pending_calls_.emplace_back(call_off,
                module.exception_types[i]->name);  // already the prefixed fn name
            emit_opcode(OP_POP); emit_byte(static_cast<uint8_t>(obj_reg));
            uint32_t after_call = static_cast<uint32_t>(code_.size());
            code_[jne_off + 1] = after_call & 0xFF;
            code_[jne_off + 2] = (after_call >> 8) & 0xFF;
            code_[jne_off + 3] = (after_call >> 16) & 0xFF;
            code_[jne_off + 4] = (after_call >> 24) & 0xFF;
        }
        // Re-throw: unhandled panic (pads were consumed by the unwind).
        emit_opcode(0x42); emit_byte(0x00);
        emit_byte(static_cast<uint8_t>(obj_reg));
        emit_opcode(OP_HALT);  // unreachable — the throw panics
    } else {
        emit_opcode(OP_CALL);
        emit_u32(0); // placeholder — patched later
        emit_opcode(OP_HALT);
    }

    // Pre-register all function names so calls resolve regardless of
    // definition order (main is usually first but calls later functions).
    for (auto& func : module.functions) {
        symbols_[func->name] = 0; // offset filled in by emit_label
    }
    // Failsafe functions register under their hidden names.
    for (auto& ex : module.exception_types) {
        symbols_[ex->name] = 0;
    }

    // Generate all functions
    for (auto& func : module.functions) {
        generate_function(*func);
    }
    for (auto& ex : module.exception_types) {
        generate_function(*ex);
    }

    // Patch entry CALL to main
    uint32_t entry_call_offset = 0;  // CALL is at offset 0
    if (has_exception_types) {
        // Trampoline: PUSH R5 (2) + MOV R5,R4 (3) + TRY_PUSH (6) → CALL at 11.
        entry_call_offset = 11;
    }
    auto main_it = symbols_.find("main");
    if (main_it != symbols_.end()) {
        patch_jump(entry_call_offset, main_it->second);
    }

    // Patch forward-declared calls
    for (const auto& [offset, name] : pending_calls_) {
        auto it = symbols_.find(name);
        if (it != symbols_.end()) {
            if (it->second == 0) {
                errors_.push_back("Call to never-generated function: " + name);
            }
            patch_jump(offset, it->second);
        } else {
            errors_.push_back("Call to undefined function: " + name);
        }
    }

    // Place string literals past the program image and patch every inline
    // store/load that references them. The region between the program end
    // and the VM heap (0x10000) is untouched by the loader, sys.alloc, and
    // the downward-growing stack. No code is appended — only the imm32
    // fields of already-emitted STORE/LOAD_IMM instructions change.
    uint32_t string_cursor = static_cast<uint32_t>(code_.size());
    for (auto& ps : pending_strings_) {
        ps.final_addr = string_cursor;
        string_cursor += static_cast<uint32_t>(ps.content.size()) + 1;  // + NUL
        for (const auto& [off, byte_idx] : ps.store_patches) {
            uint32_t byte_addr = ps.final_addr + static_cast<uint32_t>(byte_idx);
            code_[off] = byte_addr & 0xFF;
            code_[off + 1] = (byte_addr >> 8) & 0xFF;
            code_[off + 2] = (byte_addr >> 16) & 0xFF;
            code_[off + 3] = (byte_addr >> 24) & 0xFF;
        }
        for (uint32_t off : ps.load_patch_offsets) {
            code_[off] = ps.final_addr & 0xFF;
            code_[off + 1] = (ps.final_addr >> 8) & 0xFF;
            code_[off + 2] = (ps.final_addr >> 16) & 0xFF;
            code_[off + 3] = (ps.final_addr >> 24) & 0xFF;
        }
    }

    CodegenResult result;
    result.bytecode = std::move(code_);
    result.entry_label = "main";
    result.symbol_offsets = std::move(symbols_);
    result.rodata = std::move(rodata_pool_);
    result.line_map = std::move(line_map_);
    result.extern_symbols = std::move(extern_ids_result_);
    result.extern_libraries = std::move(extern_libraries_result_);
    return result;
}

// === Function generation ===

// Registers an external call must preserve across the callee: the named
// locals of the current function. Temps are statement-scoped and dead by
// the time a statement-level call fires, and the callee's own R8+ usage is
// restored by the push/pop pair, so saving the whole R8..next_local_reg_
// window is unnecessary (and explodes the code size for register-heavy
// functions).
std::vector<int> IRGenerator::collect_saved_regs() const {
    std::vector<int> regs;
    for (const auto& [name, reg] : var_regs_) {
        if (reg >= 8) regs.push_back(reg);
    }
    std::sort(regs.begin(), regs.end());
    regs.erase(std::unique(regs.begin(), regs.end()), regs.end());
    return regs;
}

void IRGenerator::collect_address_taken(const DemiStmt& stmt, std::unordered_set<std::string>& out) const {
    switch (stmt.kind) {
        case StmtKind::Let:
            if (stmt.var_init) collect_address_taken(*stmt.var_init, out);
            break;
        case StmtKind::Assign:
            if (stmt.assign_target) collect_address_taken(*stmt.assign_target, out);
            if (stmt.assign_value) collect_address_taken(*stmt.assign_value, out);
            break;
        case StmtKind::If:
        case StmtKind::While:
        case StmtKind::Block:
            for (const auto& s : stmt.body) collect_address_taken(*s, out);
            if (stmt.return_expr) collect_address_taken(*stmt.return_expr, out);
            break;
        case StmtKind::For:
            for (const auto& s : stmt.body) collect_address_taken(*s, out);
            if (stmt.for_init) collect_address_taken(*stmt.for_init, out);
            if (stmt.for_cond) collect_address_taken(*stmt.for_cond, out);
            if (stmt.for_step) collect_address_taken(*stmt.for_step, out);
            break;
        case StmtKind::Return:
        case StmtKind::Expr:
            if (stmt.return_expr) collect_address_taken(*stmt.return_expr, out);
            break;
        default:
            break;
    }
}

void IRGenerator::collect_address_taken(const DemiExpr& expr, std::unordered_set<std::string>& out) const {
    if (expr.kind == DemiExpr::Kind::Unary && expr.unary_op == UnaryOp::Ref &&
        expr.operand && expr.operand->kind == DemiExpr::Kind::Identifier) {
        out.insert(expr.operand->literal);
        return; // &(&x) still just marks x
    }
    if (expr.left) collect_address_taken(*expr.left, out);
    if (expr.right) collect_address_taken(*expr.right, out);
    if (expr.operand) collect_address_taken(*expr.operand, out);
    for (const auto& arg : expr.args) collect_address_taken(*arg, out);
    for (const auto& [name, init] : expr.fields) {
        (void)name;
        collect_address_taken(*init, out);
    }
}

bool IRGenerator::type_holds_address(const DemiType* t) {
    // Structs/slices/arrays live at a VM-space address in their home
    // register, so &x passes the object address through. A POINTER-typed
    // variable must NOT take this path: its value is the address of
    // something else, and &x needs a fresh cell holding the pointer itself
    // (int** semantics).
    if (!t) return false;
    return t->kind == TypeKind::Struct || t->kind == TypeKind::Slice ||
           t->kind == TypeKind::Array;
}

void IRGenerator::emit_box_variable(const std::string& name) {
    if (var_boxes_.count(name)) return;
    auto fo = frame_offsets_.find(name);
    if (fo != frame_offsets_.end()) {
        // Frame local: cell = SYS_ALLOC(8); [cell] = current value;
        // [slot] = cell. The slot becomes the box cell's address holder.
        int slot_tmp = alloc_temp();
        emit_frame_addr(slot_tmp, fo->second);
        int val_tmp = alloc_temp();
        emit_opcode(OP_WIDE);
        emit_opcode(0x41); emit_byte(static_cast<uint8_t>(val_tmp)); emit_byte(static_cast<uint8_t>(slot_tmp)); // value = [slot]
        int size_reg = alloc_temp();
        emit_load_imm(size_reg, 8);
        emit_load_imm(0, 200);
        emit_opcode(OP_MOV); emit_byte(3); emit_byte(static_cast<uint8_t>(size_reg));
        emit_opcode(0xCD); emit_byte(0x80);                      // R0 = cell
        emit_opcode(OP_WIDE);
        emit_opcode(0x43); emit_byte(0); emit_byte(static_cast<uint8_t>(val_tmp)); // [cell] = value
        emit_opcode(OP_WIDE);
        emit_opcode(0x43); emit_byte(static_cast<uint8_t>(slot_tmp)); emit_byte(0); // [slot] = cell
        var_boxes_.insert(name);
        return;
    }
    int src = get_var_reg(name);
    if (src < 0) return;
    // cell = SYS_ALLOC(8); [cell] = value; home = cell
    int size_reg = alloc_temp();
    emit_load_imm(size_reg, 8);
    emit_load_imm(0, 200);
    emit_opcode(OP_MOV); emit_byte(3); emit_byte(static_cast<uint8_t>(size_reg));
    emit_opcode(0xCD); emit_byte(0x80);                      // R0 = cell
    emit_opcode(OP_WIDE);
    emit_opcode(0x43); emit_byte(0); emit_byte(static_cast<uint8_t>(src)); // STORER [cell], value
    emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(src)); emit_byte(0);
    var_boxes_.insert(name);
}

void IRGenerator::generate_function(const DemiFunction& func) {
    current_func_ = func.name;
    func_start_offset_ = static_cast<uint32_t>(code_.size());
    emit_label(func.name);
    var_regs_.clear();
    var_boxes_.clear();
    next_local_reg_ = 8;
    locals_watermark_ = 8;
    frame_offsets_.clear();
    frame_size_ = 0;
    const bool frames = frame_model_ && getenv("DEMI_NO_FRAMES") == nullptr;
    func_uses_frames_ = frames;

    if (frames) {
        // Reserve frame slots for every AST-declared local and parameter
        // before the prologue. Synthetic for-in locals are appended during
        // body generation; the size immediates are patched afterwards.
        for (const auto& [pname, ptype] : func.params) {
            if (!frame_offsets_.count(pname)) {
                frame_size_ += 4;
                frame_offsets_[pname] = 8 + frame_size_;  // R5-relative
            }
        }
        for (const auto& s : func.body) {
            if (s) collect_frame_locals(*s);
        }
    }

    // Prologue: PUSH R5 (caller FP chain), MOV R5, R4 (FP := &saved-R5),
    // then SUB64 R4, size+8 to open the locals region below the ret chain.
    emit_opcode(OP_PUSH); emit_byte(5);
    emit_opcode(OP_MOV); emit_byte(5); emit_byte(4);
    if (frames) {
        // SUB64 is a reg,reg opcode — the reservation size goes through a
        // scratch register. The LOAD_IMM's immediate is patched after the
        // body, once every local (including synthetic for-in ones) has a
        // slot. The scratch is scoped: dead once SUB64 retires.
        int saved_next = next_local_reg_;
        int sz_reg = alloc_temp();
        frame_prologue_imm_offset_ = static_cast<uint32_t>(code_.size() + 2);
        emit_load_imm(sz_reg, frame_size_ + 8);
        emit_opcode(OP_SUB64); emit_byte(4);
        emit_byte(static_cast<uint8_t>(sz_reg));
        next_local_reg_ = saved_next;
    }

    const bool is_failsafe =
        func.name.rfind("__exception_failsafe_", 0) == 0;
    for (size_t i = 0; i < func.params.size() && i < kMaxParamSlots; i++) {
        const std::string& pname = func.params[i].first;
        if (frames) {
            // Exception failsafes: the trampoline calls them with R0 = the
            // exception object address. Each declared parameter maps
            // positionally to a custom field stored at [obj+20+i*4] by the
            // type's constructor. The parameter slot is loaded from the
            // object record instead of the incoming register.
            if (is_failsafe) {
                int saved_next = next_local_reg_;
                int tmp = alloc_temp();
                emit_frame_addr(tmp, frame_offsets_[pname]);
                int obj_tmp = alloc_temp();
                emit_opcode(0x42); emit_byte(0x03);
                emit_byte(static_cast<uint8_t>(obj_tmp));  // obj_tmp = active obj
                int val_tmp = alloc_temp();
                int off_tmp = alloc_temp();
                emit_load_imm(off_tmp, static_cast<uint32_t>(20 + 4 * i));
                emit_opcode(OP_ADD); emit_byte(static_cast<uint8_t>(obj_tmp));
                emit_byte(static_cast<uint8_t>(off_tmp));
                emit_opcode(OP_WIDE);
                emit_opcode(0x41); emit_byte(static_cast<uint8_t>(val_tmp));
                emit_byte(static_cast<uint8_t>(obj_tmp));  // val = [obj+20+i*4]
                emit_opcode(OP_WIDE);
                emit_opcode(0x43); emit_byte(static_cast<uint8_t>(tmp));
                emit_byte(static_cast<uint8_t>(val_tmp));  // [slot] = field
                next_local_reg_ = saved_next;
                continue;
            }
            // Store the incoming parameter into its frame slot. The address
            // scratch is scoped to this store.
            int saved_next = next_local_reg_;
            int tmp = alloc_temp();
            emit_frame_addr(tmp, frame_offsets_[pname]);
            emit_opcode(OP_WIDE);
            emit_opcode(0x43); emit_byte(static_cast<uint8_t>(tmp));
            emit_byte(static_cast<uint8_t>(param_slot_reg(i)));  // [slot] = param
            next_local_reg_ = saved_next;
        } else {
            int local_reg = alloc_temp();
            var_regs_[pname] = local_reg;
            // MOV local_reg, param_reg — save param from its call register
            // (R0-R3, R6-R7; R4/R5 are SP/FP and hold no parameter)
            emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(local_reg));
            emit_byte(static_cast<uint8_t>(param_slot_reg(i)));
        }
    }

    // Box parameters and locals that are address-taken anywhere in the body
    // before any code generates: their home registers hold cell addresses
    // from the first read onward, so no mid-body rewrite can be resurrected
    // by a later call's save/restore snapshot. Parameters box here; declared
    // locals box at their Let (address_taken_ flags them). Under the frame
    // model the box cell's address lives in the local's frame slot, so there
    // is no register home to snapshot — boxing can also happen lazily at
    // first use.
    std::unordered_set<std::string> taken;
    for (const auto& s : func.body) collect_address_taken(*s, taken);
    address_taken_ = taken;
    if (!frames) {
        for (const auto& name : taken) {
            if (!var_regs_.count(name)) continue;
            // Skip types that already live at a VM address: &x passes the
            // object address through, no cell needed.
            bool holds_addr = false;
            for (const auto& [pname, ptype] : func.params) {
                if (pname == name) { holds_addr = type_holds_address(ptype.get()); break; }
            }
            if (!holds_addr) emit_box_variable(name);
        }
    }

    // Generate body
    generate_block(func.body);

    // Function epilogue: SP sits size+8 bytes below R5 (the saved-R5 slot).
    // Raise SP to the saved-R5 slot, POP R5 (restores the caller's FP — on
    // the native target this also rebalances the x86 stack against the
    // prologue's PUSH), leaving SP at the return address; RET then pops it
    // (the VM's handle_ret additionally restores the caller's FP from
    // [SP+4], which now holds the value handle_call pushed).
    if (frames) {
        int saved_next = next_local_reg_;
        int sz_reg = alloc_temp();
        frame_epilogue_imm_offset_ = static_cast<uint32_t>(code_.size() + 2);
        emit_load_imm(sz_reg, frame_size_ + 8);
        emit_opcode(OP_ADD64); emit_byte(4);
        emit_byte(static_cast<uint8_t>(sz_reg));
        emit_opcode(OP_POP); emit_byte(5);
        emit_opcode(OP_RET);
        next_local_reg_ = saved_next;
        // Patch both size immediates now that every local has a slot. Both
        // must be size+8: the prologue reserves size+8 below R5 (whose slot
        // sits at R5-4), and the epilogue raises SP back to exactly R5 so
        // POP R5 consumes the prologue's push and leaves SP at the return
        // address.
        const uint32_t total = static_cast<uint32_t>(frame_size_ + 8);
        code_[frame_prologue_imm_offset_] = total & 0xFF;
        code_[frame_prologue_imm_offset_ + 1] = (total >> 8) & 0xFF;
        code_[frame_prologue_imm_offset_ + 2] = (total >> 16) & 0xFF;
        code_[frame_prologue_imm_offset_ + 3] = (total >> 24) & 0xFF;
        code_[frame_epilogue_imm_offset_] = total & 0xFF;
        code_[frame_epilogue_imm_offset_ + 1] = (total >> 8) & 0xFF;
        code_[frame_epilogue_imm_offset_ + 2] = (total >> 16) & 0xFF;
        code_[frame_epilogue_imm_offset_ + 3] = (total >> 24) & 0xFF;
    } else {
        emit_opcode(OP_POP); emit_byte(5);
        emit_opcode(OP_RET);
    }
}

// Generate a statement list with the sibling cursor set for peephole passes.
// Statements already emitted by a preceding coalesced run are skipped.
void IRGenerator::generate_block(const std::vector<std::unique_ptr<DemiStmt>>& stmts) {
    for (size_t i = 0; i < stmts.size(); ++i) {
        stmt_next_ = (i + 1 < stmts.size()) ? stmts[i + 1].get() : nullptr;
        if (stmt_emitted_ahead_.count(stmts[i].get())) {
            continue;
        }
        generate_stmt(*stmts[i]);
    }
    stmt_next_ = nullptr;
    stmt_emitted_ahead_.clear();
}

// === Statement generation ===

void IRGenerator::generate_stmt(const DemiStmt& stmt) {
    // Temporaries don't live across statement boundaries — reclaim them so
    // long sequences of array ops don't exhaust the register windows.
    int stmt_start_reg = next_local_reg_;

    // D2: remember where this statement's code starts; after generation,
    // every bytecode offset it emitted is mapped to the statement's source
    // line so the native DWARF line program covers full stepping.
    const uint64_t stmt_start = code_.size();

    // Coalesce runs of console.print_i32(<int literal>) statements into a
    // single OUTSTR of the composed bytes: one write() syscall per run
    // instead of one per character. Only adjacent statements with nothing
    // between them are merged (a non-literal or other statement flushes).
    if (stmt.kind == StmtKind::Expr && stmt.return_expr &&
        stmt.return_expr->kind == DemiExpr::Kind::Call &&
        stmt.return_expr->left && stmt.return_expr->left->kind == DemiExpr::Kind::Member &&
        stmt.return_expr->left->left &&
        stmt.return_expr->left->left->kind == DemiExpr::Kind::Identifier &&
        stmt.return_expr->left->literal == "print_i32" &&
        extern_ids_.count(stmt.return_expr->left->left->literal + ".print_i32") &&
        !stmt.return_expr->args.empty() &&
        stmt.return_expr->args[0]->kind == DemiExpr::Kind::LiteralInt) {
        std::string bytes;
        const DemiStmt* scan = &stmt;
        bool all_literals = true;
        while (scan) {
            const auto& call = *scan->return_expr;
            int64_t v = call.args[0]->int_value;
            if (v < 0 || v > 255) { all_literals = false; break; }
            bytes.push_back(static_cast<char>(v));
            const DemiStmt* next = (scan == &stmt) ? stmt_next_ : nullptr;
            if (!next ||
                next->kind != StmtKind::Expr || !next->return_expr ||
                next->return_expr->kind != DemiExpr::Kind::Call ||
                !next->return_expr->left ||
                next->return_expr->left->kind != DemiExpr::Kind::Member ||
                !next->return_expr->left->left ||
                next->return_expr->left->left->kind != DemiExpr::Kind::Identifier ||
                next->return_expr->left->left->literal != stmt.return_expr->left->left->literal ||
                next->return_expr->left->literal != "print_i32" ||
                next->return_expr->args.empty() ||
                next->return_expr->args[0]->kind != DemiExpr::Kind::LiteralInt) {
                break;
            }
            stmt_emitted_ahead_.insert(next);
            scan = next;
        }
        if (all_literals && bytes.size() > 1) {
            // Emit as a string literal at the current heap address + OUTSTR
            int addr_reg = alloc_temp();
            generate_expr(*DemiExpr::make_literal_string(bytes), addr_reg);
            emit_opcode(OP_MOV); emit_byte(0); emit_byte(static_cast<uint8_t>(addr_reg));
            emit_opcode(0x39); emit_byte(0); emit_byte(1); // OUTSTR R0, port 1
            emit_load_imm(0, 0);
            goto done_stmt;
        }
        stmt_emitted_ahead_.clear(); // run not coalesced; drop any marks
    }

    switch (stmt.kind) {
        case StmtKind::AsmBlock: {
            // ASM!( ... ) — assemble the raw DASM text to Demi VM bytecode
            // and splice the opcodes at this statement's position. The
            // assembler resolves the block's labels against the splice
            // position (base address), so jump targets come out program-
            // absolute with no post-patching.
            Assembler::DemiAssembler asm_asmblr;
            asm_asmblr.set_target(AssemblyTarget::DemiBytecode);
            asm_asmblr.set_base_address(static_cast<uint32_t>(code_.size()));
            bool saved_compile = Config::compile_only;
            bool saved_shared = Config::shared_library;
            Config::compile_only = false;
            Config::shared_library = false;
            std::vector<uint8_t> spliced = asm_asmblr.assemble_string(stmt.asm_code, "");
            Config::compile_only = saved_compile;
            Config::shared_library = saved_shared;
            if (asm_asmblr.has_errors()) {
                errors_.push_back("ASM! block: " +
                                  (asm_asmblr.get_errors().empty()
                                       ? std::string("assembly failed")
                                       : asm_asmblr.get_errors().front()));
                break;
            }
            // The assembler pads its output stream to the base address
            // (current_address starts at base), so the result begins with
            // code_.size() zero bytes. code_ is already at that offset —
            // drop the padding, otherwise the block's instructions land at
            // 2*offset, labels/jumps resolve to the wrong addresses, and
            // adjacent-opcode patterns (LOAD_IMM+INT 0x81) break.
            size_t pad = std::min<size_t>(spliced.size(), static_cast<size_t>(code_.size()));
            for (size_t i = pad; i < spliced.size(); ++i) code_.push_back(spliced[i]);
            break;
        }

        case StmtKind::Let: {
            if (getenv("DASM_TRACE")) fprintf(stderr, "[let] %s\n", stmt.var_name.c_str());
            // Under the frame model every local is a frame local — including
            // synthetic for-in locals on their first encounter (alloc_local
            // creates the slot and returns -1; no register home exists).
            if (func_uses_frames_) {
                // Register the frame slot first — synthetic for-in locals
                // have no pre-scanned slot, and every later load/store of
                // this name resolves through frame_offsets_. alloc_local
                // creates the slot and returns -1 (no register home).
                alloc_local(stmt.var_name);
                // Frame local: evaluate the initializer into a temp, then
                // store through the slot (no register home exists).
                if (stmt.var_init) {
                    int tmp = alloc_temp();
                    generate_expr(*stmt.var_init, tmp);
                    emit_var_store(stmt.var_name, tmp);
                } else {
                    int tmp = alloc_temp();
                    emit_load_imm(tmp, 0);
                    emit_var_store(stmt.var_name, tmp);
                }
            } else {
                int reg = alloc_local(stmt.var_name);
                if (stmt.var_init) {
                    generate_expr(*stmt.var_init, reg);
                } else {
                    emit_load_imm(reg, 0);
                }
            }
            // Address-taken locals box immediately: the home register
            // becomes a cell address before any later call can snapshot it.
            // Struct/slice/array/pointer-typed values already live at a VM
            // address — &x passes the address through, no box. Under the
            // frame model the box decision also happens here (the box cell's
            // address is stored into the frame slot); there is no register
            // snapshot to race with.
            if (address_taken_.count(stmt.var_name) &&
                !type_holds_address(stmt.var_type.get()) &&
                !(stmt.var_init && stmt.var_init->expr_type &&
                  type_holds_address(stmt.var_init->expr_type.get()))) {
                emit_box_variable(stmt.var_name);
            }
            break;
        }
        case StmtKind::Return: {
            if (stmt.return_expr) {
                generate_expr(*stmt.return_expr, 0); // return value in R0
            }
            // Epilogue: raise SP to the saved-R5 slot, POP R5 (restores the
            // caller's FP and rebalances the native x86 stack), leaving SP
            // at the return address; RET pops it.
            if (func_uses_frames_) {
                int sz_reg = alloc_temp();
                emit_load_imm(sz_reg, frame_size_ + 8);
                emit_opcode(OP_ADD64); emit_byte(4);
                emit_byte(static_cast<uint8_t>(sz_reg));
            }
            emit_opcode(OP_POP); emit_byte(5);
            emit_opcode(OP_RET);
            break;
        }
        case StmtKind::Expr: {
            if (stmt.return_expr) {
                // Evaluate expression into a temp register
                int tmp = next_local_reg_;
                generate_expr(*stmt.return_expr, tmp);
            }
            break;
        }
        case StmtKind::Throw: {
            // throw <expr>; — evaluate the exception object address, then
            // raise it: 0x42 0x00 <reg> (engine unwinds to the innermost
            // live landing pad, or panics when none exists).
            if (stmt.throw_expr) {
                int tmp = alloc_temp();
                generate_expr(*stmt.throw_expr, tmp);
                emit_opcode(0x42); emit_byte(0x00);
                emit_byte(static_cast<uint8_t>(tmp));
            }
            break;
        }
        case StmtKind::Try: {
            // try { body } catch (e) { handler }
            //
            //   TRY_PUSH <handler_pc>   (placeholder, patched below)
            //   <try body>
            //   TRY_POP                 (normal path drops the pad)
            //   JMP <after>
            // handler:                      <- unwinder lands here, R0 = obj
            //   bind e := R0 (frame slot via emit_var_store)
            //   <handler body>
            // after:
            //
            // The unwinder restores the TRY frame's FP/SP before jumping, so
            // frame-relative slot addressing inside the handler is correct.
            // The catch variable's frame slot was reserved during the
            // pre-scan (collect_frame_locals) — the prologue size is final.
            emit_opcode(0x42); emit_byte(0x01);
            uint32_t patch_off = static_cast<uint32_t>(code_.size());
            emit_u32(0);  // handler PC placeholder

            generate_block(stmt.body);
            emit_opcode(0x42); emit_byte(0x02);   // TRY_POP (normal path)

            // Jump over the catch block
            uint32_t jmp_over = static_cast<uint32_t>(code_.size());
            emit_opcode(OP_JMP); emit_u32(0);

            // Handler: bind the catch variable from R0 (the unwinder puts
            // the exception object there), then run the handler body.
            uint32_t handler_pc = static_cast<uint32_t>(code_.size());
            code_[patch_off] = handler_pc & 0xFF;
            code_[patch_off + 1] = (handler_pc >> 8) & 0xFF;
            code_[patch_off + 2] = (handler_pc >> 16) & 0xFF;
            code_[patch_off + 3] = (handler_pc >> 24) & 0xFF;

            emit_var_store(stmt.catch_var, 0);   // e := R0
            generate_block(stmt.catch_body);

            uint32_t after = static_cast<uint32_t>(code_.size());
            code_[jmp_over + 1] = after & 0xFF;
            code_[jmp_over + 2] = (after >> 8) & 0xFF;
            code_[jmp_over + 3] = (after >> 16) & 0xFF;
            code_[jmp_over + 4] = (after >> 24) & 0xFF;
            break;
        }
        case StmtKind::Block: {
            generate_block(stmt.body);
            break;
        }
        case StmtKind::Assign: {
            if (stmt.assign_target && stmt.assign_value) {
                // *p = v — dword store through the pointer (item 8):
                // WIDE + STORER [p], v. Works for boxed scalars and heap
                // objects alike (both hold VM-space addresses).
                if (stmt.assign_target->kind == DemiExpr::Kind::Unary &&
                    stmt.assign_target->unary_op == UnaryOp::Deref &&
                    stmt.assign_target->operand) {
                    int p_reg = alloc_temp();
                    generate_expr(*stmt.assign_target->operand, p_reg);
                    int val_reg = alloc_temp();
                    generate_expr(*stmt.assign_value, val_reg);
                    emit_opcode(OP_WIDE);
                    emit_opcode(0x43); emit_byte(static_cast<uint8_t>(p_reg)); emit_byte(static_cast<uint8_t>(val_reg)); // STORER [p], v
                    break;
                }
                // a[i] = v — grow-on-write then array.set. Args go through
                // real temp registers (spill-safe across the INT 0x80 flush).
                if (stmt.assign_target->kind == DemiExpr::Kind::Index &&
                    stmt.assign_target->left && stmt.assign_target->right) {
                    int arr_reg = alloc_temp();
                    int idx_reg = alloc_temp();
                    int val_reg = alloc_temp();
                    generate_expr(*stmt.assign_target->left, arr_reg);
                    generate_expr(*stmt.assign_target->right, idx_reg);
                    generate_expr(*stmt.assign_value, val_reg);
                    emit_array_set(arr_reg, idx_reg, val_reg);
                    // SYS_ARRAY_SET returns 0 for in-bounds writes, the new
                    // (moved) array address after growth, or -1 on failure —
                    // adopt only the success/growth values.
                    if (stmt.assign_target->left->kind == DemiExpr::Kind::Identifier) {
                        const std::string& arr_name = stmt.assign_target->left->literal;
                        if (has_local(arr_name)) {
                            // if (R0 > 0) arr = R0 — through the frame slot
                            // or register home as the storage model dictates.
                            int zero_reg = alloc_temp();
                            emit_load_imm(zero_reg, 0);
                            emit_opcode(OP_CMP); emit_byte(0); emit_byte(static_cast<uint8_t>(zero_reg));
                            uint32_t jle_off = static_cast<uint32_t>(code_.size());
                            emit_opcode(OP_JLE); emit_u32(0);
                            emit_var_store(arr_name, 0);
                            patch_jump(jle_off, static_cast<uint32_t>(code_.size()));
                        }
                    }
                    break;
                }
                // p.f = v — dword field store via WIDE + STORER (item 6).
                // This path was previously MISSING: Member assignment
                // targets fell through to get_var_reg("p.f") = -1 and the
                // write was silently dropped (field reads returned stale
                // values on both VM and native). A deref base
                // (`(*p).f = v`) means the struct AT p: use the pointer as
                // the store address instead of loading its pointee value.
                if (stmt.assign_target->kind == DemiExpr::Kind::Member &&
                    stmt.assign_target->left) {
                    int base_reg = alloc_temp();
                    const auto& mleft = stmt.assign_target->left;
                    if (mleft->kind == DemiExpr::Kind::Unary &&
                        mleft->unary_op == UnaryOp::Deref && mleft->operand) {
                        generate_expr(*mleft->operand, base_reg);
                    } else {
                        generate_expr(*mleft, base_reg);
                    }
                    int val_reg = alloc_temp();
                    generate_expr(*stmt.assign_value, val_reg);
                    int offset = struct_field_offset(*stmt.assign_target);
                    if (offset > 0) {
                        int off_reg = alloc_temp();
                        emit_load_imm(off_reg, static_cast<uint32_t>(offset));
                        emit_opcode(OP_ADD); emit_byte(static_cast<uint8_t>(base_reg)); emit_byte(static_cast<uint8_t>(off_reg));
                    }
                    // WIDE + STORER [base+offset], val — dword store
                    emit_opcode(OP_WIDE);
                    emit_opcode(0x43); emit_byte(static_cast<uint8_t>(base_reg)); emit_byte(static_cast<uint8_t>(val_reg)); // STORER
                    break;
                }
                if (has_local(stmt.assign_target->literal)) {
                    int val_reg = alloc_temp();
                    generate_expr(*stmt.assign_value, val_reg);
                    emit_var_store(stmt.assign_target->literal, val_reg);
                }
            }
            break;
        }
        case StmtKind::If: {
            // condition → CMP with 0, JZ to else/end. The condition temps are
            // scoped: the CMP retires before the branches generate, and the
            // branch bodies must reclaim from the pre-condition cursor —
            // otherwise every nesting level permanently raises the temp floor
            // and deeply nested loops climb out of the register window.
            if (stmt.for_cond) {
                int saved_cond_next = next_local_reg_;
                int cond_reg = alloc_temp();
                generate_expr(*stmt.for_cond, cond_reg);
                int zero_reg = alloc_temp();
                emit_load_imm(zero_reg, 0);
                emit_opcode(OP_CMP); emit_byte(static_cast<uint8_t>(cond_reg)); emit_byte(static_cast<uint8_t>(zero_reg));
                next_local_reg_ = saved_cond_next;
                // JZ to skip past then-block
                uint32_t jz_offset = static_cast<uint32_t>(code_.size());
                emit_opcode(OP_JZ);
                emit_u32(0); // placeholder
                
                // then-block (single-statement sub-stream)
                if (!stmt.body.empty() && stmt.body[0]) {
                    if (stmt.body[0]->kind == StmtKind::Block) {
                        generate_block(stmt.body[0]->body);
                    } else {
                        stmt_next_ = nullptr;
                        generate_stmt(*stmt.body[0]);
                    }
                }
                
                // else-block if present
                uint32_t jmp_over_else = static_cast<uint32_t>(code_.size());
                if (stmt.body.size() > 1) {
                    emit_opcode(OP_JMP);
                    emit_u32(0); // placeholder JMP past else
                }
                
                // patch JZ to here (after then)
                uint32_t after_then = static_cast<uint32_t>(code_.size());
                patch_jump(jz_offset, after_then);
                
                // else/elif blocks (each its own sub-stream)
                for (size_t i = 1; i < stmt.body.size(); i++) {
                    if (!stmt.body[i]) continue;
                    if (stmt.body[i]->kind == StmtKind::Block) {
                        generate_block(stmt.body[i]->body);
                    } else {
                        stmt_next_ = nullptr;
                        generate_stmt(*stmt.body[i]);
                    }
                }
                
                if (stmt.body.size() > 1) {
                    patch_jump(jmp_over_else, static_cast<uint32_t>(code_.size()));
                }
            }
            break;
        }
        case StmtKind::While: {
            uint32_t loop_start = static_cast<uint32_t>(code_.size());
            if (stmt.for_cond) {
                // Condition temps are scoped: the CMP retires before the body
                // generates, and the body must reclaim from the pre-condition
                // cursor — nested loops would otherwise compound the temp
                // floor upward every level and climb out of the window.
                int saved_cond_next = next_local_reg_;
                int cond_reg = alloc_temp();
                generate_expr(*stmt.for_cond, cond_reg);
                int zero_reg = alloc_temp();
                emit_load_imm(zero_reg, 0);
                emit_opcode(OP_CMP); emit_byte(static_cast<uint8_t>(cond_reg)); emit_byte(static_cast<uint8_t>(zero_reg));
                next_local_reg_ = saved_cond_next;
                uint32_t jz_exit = static_cast<uint32_t>(code_.size());
                emit_opcode(OP_JZ);
                emit_u32(0);
            
                // body
                generate_block(stmt.body);
            
                // loop back
                emit_opcode(OP_JMP);
                emit_u32(loop_start);
            
                patch_jump(jz_exit, static_cast<uint32_t>(code_.size()));
            }
            break;
        }
        case StmtKind::ForIn: {
            // for let v in array { body }
            //
            // Desugared to a C-style for over array.len/array.get builtins —
            // this reuses the proven For codegen path instead of hand-rolling
            // indirect memory access (LOADR is byte-wide and the native DISA
            // path had register-cache issues with the raw variant).
            //
            //   let __arr = <iterable>;
            //   let __len = array.len(__arr);
            //   for (let __i = 0; __i < __len; __i = __i + 1) {
            //       let v = array.get(__arr, __i);
            //       <body>
            //   }
            //
            // v must be mutable so the per-iteration assignment works, and
            // the iterable expression is evaluated exactly once.
            const std::string arr_name = "__forin_arr_" + std::to_string(code_.size());
            const std::string len_name = "__forin_len_" + std::to_string(code_.size());
            const std::string idx_name = "__forin_i_" + std::to_string(code_.size());

            auto arr_expr = std::make_unique<DemiExpr>();
            arr_expr->kind = DemiExpr::Kind::Identifier;
            arr_expr->literal = arr_name;

            auto mk_ident = [](const std::string& name) {
                auto e = std::make_unique<DemiExpr>();
                e->kind = DemiExpr::Kind::Identifier;
                e->literal = name;
                return e;
            };

            // let __arr = iterable
            // generate_stmt takes a const ref, so for_cond can't be moved
            // out — but the caller owns this statement and never touches
            // for_cond after dispatching, so release it via const_cast.
            {
                auto& mutable_stmt = const_cast<DemiStmt&>(stmt);
                generate_stmt(*DemiStmt::make_let(arr_name, nullptr,
                                                  std::move(mutable_stmt.for_cond), false));
            }

            // let __len = array.len(__arr)
            auto len_callee = std::make_unique<DemiExpr>();
            len_callee->kind = DemiExpr::Kind::Identifier;
            len_callee->literal = "array";
            auto len_member = std::make_unique<DemiExpr>();
            len_member->kind = DemiExpr::Kind::Member;
            len_member->left = std::move(len_callee);
            len_member->literal = "len";
            std::vector<std::unique_ptr<DemiExpr>> len_args;
            len_args.push_back(mk_ident(arr_name));
            generate_stmt(*DemiStmt::make_let(len_name, nullptr,
                                              DemiExpr::make_call(std::move(len_member), std::move(len_args)),
                                              false));

            // for (let __i = 0; __i < __len; __i = __i + 1) { let v = ...; body }
            auto for_stmt = std::make_unique<DemiStmt>();
            for_stmt->kind = StmtKind::For;
            for_stmt->for_init = DemiStmt::make_let(idx_name, nullptr,
                                                    DemiExpr::make_literal_int(0, "0"), true);

            auto cond = DemiExpr::make_binary(BinaryOp::Lt, mk_ident(idx_name), mk_ident(len_name));

            // step: __i = __i + 1
            auto step_stmt = std::make_unique<DemiStmt>();
            step_stmt->kind = StmtKind::Assign;
            step_stmt->assign_target = mk_ident(idx_name);
            step_stmt->assign_value = DemiExpr::make_binary(BinaryOp::Add, mk_ident(idx_name),
                                                            DemiExpr::make_literal_int(1, "1"));
            for_stmt->for_cond = std::move(cond);
            for_stmt->for_step = std::move(step_stmt);

            // body: let v = array.get(__arr, __i); <body statements>
            auto get_callee = std::make_unique<DemiExpr>();
            get_callee->kind = DemiExpr::Kind::Identifier;
            get_callee->literal = "array";
            auto get_member = std::make_unique<DemiExpr>();
            get_member->kind = DemiExpr::Kind::Member;
            get_member->left = std::move(get_callee);
            get_member->literal = "get";
            std::vector<std::unique_ptr<DemiExpr>> get_args;
            get_args.push_back(mk_ident(arr_name));
            get_args.push_back(mk_ident(idx_name));
            auto var_let = DemiStmt::make_let(stmt.forin_var, nullptr,
                                              DemiExpr::make_call(std::move(get_member), std::move(get_args)),
                                              true);

            std::vector<std::unique_ptr<DemiStmt>> body_stmts;
            body_stmts.push_back(std::move(var_let));
            if (!stmt.body.empty() && stmt.body[0]) {
                for (auto& inner : stmt.body[0]->body) {
                    body_stmts.push_back(std::move(inner));
                }
            }
            for_stmt->body.push_back(DemiStmt::make_block(std::move(body_stmts)));

            generate_stmt(*for_stmt);
            break;
        }
        case StmtKind::For: {
            // C-style for: for (init; cond; step) { body }
            // Layout: init; loop_start: cond → JZ end; body; step; JMP loop_start; end:
            if (stmt.for_init) generate_stmt(*stmt.for_init);

            uint32_t loop_start = static_cast<uint32_t>(code_.size());
            if (stmt.for_cond) {
                // Condition temps are scoped (same rationale as While/If).
                int saved_cond_next = next_local_reg_;
                int cond_reg = alloc_temp();
                generate_expr(*stmt.for_cond, cond_reg);
                int zero_reg = alloc_temp();
                emit_load_imm(zero_reg, 0);
                emit_opcode(OP_CMP); emit_byte(static_cast<uint8_t>(cond_reg)); emit_byte(static_cast<uint8_t>(zero_reg));
                next_local_reg_ = saved_cond_next;
                uint32_t jz_offset = static_cast<uint32_t>(code_.size());
                emit_opcode(OP_JZ);
                emit_u32(0); // patched below
                if (!stmt.body.empty() && stmt.body[0]) {
                    // Body is a Block statement — walk its inner list so the
                    // coalescer sees the full sibling stream.
                    if (stmt.body[0]->kind == StmtKind::Block) {
                        generate_block(stmt.body[0]->body);
                    } else {
                        stmt_next_ = nullptr;
                        generate_stmt(*stmt.body[0]);
                    }
                }
                if (stmt.for_step) generate_stmt(*stmt.for_step);
                emit_opcode(OP_JMP); emit_u32(loop_start);
                patch_jump(jz_offset, static_cast<uint32_t>(code_.size()));
            } else {
                // no condition → infinite loop; body only
                if (!stmt.body.empty() && stmt.body[0]) {
                    if (stmt.body[0]->kind == StmtKind::Block) {
                        generate_block(stmt.body[0]->body);
                    } else {
                        stmt_next_ = nullptr;
                        generate_stmt(*stmt.body[0]);
                    }
                }
                if (stmt.for_step) generate_stmt(*stmt.for_step);
                emit_opcode(OP_JMP); emit_u32(loop_start);
            }
            break;
        }
        default: break;
    }
done_stmt:
    // Reclaim statement temporaries — but never below the locals watermark
    // (named locals live for the whole function; temps die with the statement).
    // Under the frame model the reclaim floor is exactly the locals
    // watermark (named locals live in frame slots, so the watermark stays
    // at 8 and every statement's temps are fully transient). Including
    // stmt_start_reg in the floor made each statement inherit its own
    // cursor as the new floor — a +1-per-statement ratchet that exhausted
    // the register window after ~48 statements.
    int floor_reg = func_uses_frames_
        ? locals_watermark_
        : (stmt_start_reg > locals_watermark_ ? stmt_start_reg : locals_watermark_);
    if (next_local_reg_ > floor_reg + 1) {
        next_local_reg_ = floor_reg + 1;
        // Re-apply the reserved-band skips: floor+1 can land inside a band
        // (e.g. after the last named local of the R22-R30 range), and
        // alloc_temp's guard must not be the only defense.
        if (next_local_reg_ >= 16 && next_local_reg_ < 22) {
            next_local_reg_ = 22;
        }
        if (next_local_reg_ >= 31 && next_local_reg_ < 102) {
            next_local_reg_ = 102;
        }
    }

    // D2: map every bytecode offset this statement emitted to its source
    // line. Offsets are strictly ascending across statements (code_ only
    // grows), so the map stays sorted for the native DWARF lookup.
    if (stmt.line != 0) {
        for (size_t off = stmt_start; off < code_.size(); ++off) {
            line_map_.push_back({off, static_cast<uint32_t>(stmt.line)});
        }
    }
}

void IRGenerator::generate_expr(const DemiExpr& expr, int dest_reg) {
    switch (expr.kind) {
        case DemiExpr::Kind::LiteralString: {
            // Both targets lower strings to VM-memory byte stores: pointer
            // arguments must be VM-space offsets everywhere (the extern ABI
            // translates them with a single flat base register), so the
            // native image keeps no separate .rodata string pool for .dem
            // programs. The stores are emitted inline (they run on first
            // evaluation, preserving lazy-init semantics) with placeholder
            // addresses; generate() relocates every literal to a region
            // past the program image once the final code size is known.
            size_t slot;
            auto found = string_pool_index_.find(expr.literal);
            if (found != string_pool_index_.end()) {
                slot = found->second;
            } else {
                slot = pending_strings_.size();
                string_pool_index_.emplace(expr.literal, slot);
                PendingString ps;
                ps.content = expr.literal;
                pending_strings_.push_back(std::move(ps));
            }
            PendingString& ps = pending_strings_[slot];
            int len = static_cast<int>(expr.literal.size());

            // One fixed scratch register (R7/RDI — unused by the engine's
            // register ABI) for every character store: allocating a temp per
            // character burned through the R102-R133 window on long literals
            // and exhausted the register model inside a single statement.
            constexpr int kStrScratchReg = 7;
            for (int i = 0; i < len; i++) {
                emit_load_imm(kStrScratchReg, static_cast<uint8_t>(expr.literal[i]));
                ps.store_patches.emplace_back(static_cast<uint32_t>(code_.size() + 2), i);
                emit_opcode(0x07); emit_byte(kStrScratchReg);
                emit_u32(0);  // placeholder — patched to final address below
            }
            // Null terminator
            emit_load_imm(kStrScratchReg, 0);
            ps.store_patches.emplace_back(static_cast<uint32_t>(code_.size() + 2), len);
            emit_opcode(0x07); emit_byte(kStrScratchReg);
            emit_u32(0);  // placeholder — patched to final address below

            emit_load_imm(dest_reg, 0);  // placeholder — patched to final address below
            ps.load_patch_offsets.push_back(static_cast<uint32_t>(code_.size() - 4));
            break;
        }
        case DemiExpr::Kind::FormatString: {
            // `text !{expr}` — build the result with the stdlib string
            // helpers. Requires #include of <stdlib.text> in the program
            // (Str.concat / Str.from_int externs); a missing include is a
            // compile error naming the needed module.
            const int concat_id = find_extern_by_symbol("text_str_concat");
            const int from_int_id = find_extern_by_symbol("text_str_from_int");
            if (concat_id < 0) {
                errors_.push_back("Format strings require the string stdlib: "
                                  "add '#include Str = <stdlib.text>'");
                emit_load_imm(dest_reg, 0);
                break;
            }

            // buf = SYS_ALLOC(256); cursor tracked as an offset (cur_reg).
            int buf_reg = alloc_temp();
            emit_load_imm(3, 256);
            emit_load_imm(0, 200);                     // SYS_ALLOC
            emit_opcode(0xCD); emit_byte(0x80);
            emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(buf_reg)); emit_byte(0);
            int cur_reg = alloc_temp();
            emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(cur_reg));
            emit_byte(static_cast<uint8_t>(buf_reg));

            auto gen_concat = [&](int part_str) {
                // Str.concat-ish: call text_str_concat(dst=buf, a=cur, b=part)
                // via the extern dispatch: R0=symbol? The extern ABI is
                // R0-R3 args — emit the same sequence the Call case does:
                // save live regs (frames hold locals — no push needed under
                // the frame model), move args, R6=id, INT 0x81.
                // args: R0=dst, R1=a, R2=b
                emit_opcode(OP_MOV); emit_byte(0);
                emit_byte(static_cast<uint8_t>(buf_reg));
                emit_opcode(OP_MOV); emit_byte(1);
                emit_byte(static_cast<uint8_t>(cur_reg));
                emit_opcode(OP_MOV); emit_byte(2);
                emit_byte(static_cast<uint8_t>(part_str));
                emit_load_imm(6, static_cast<uint32_t>(concat_id));
                emit_opcode(0xCD); emit_byte(0x81);
                // new cursor = R0 (the dst, unchanged, but returned)
                emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(cur_reg)); emit_byte(0);
            };

            for (size_t p = 0; p < expr.fmt_parts.size(); ++p) {
                const bool is_literal = expr.fmt_parts[p].first;
                if (is_literal) {
                    const std::string& chunk = expr.fmt_texts[p];
                    if (chunk.empty()) continue;
                    int part_str = alloc_temp();
                    emit_pool_string_addr(chunk, part_str);
                    gen_concat(part_str);
                } else {
                    const DemiExpr* part = expr.fmt_parts[p].second.get();
                    if (!part) continue;
                    DemiType pt = part->expr_type ? *part->expr_type
                                                  : DemiType(TypeKind::Primitive, "i32");
                    if (pt.name == "string" || pt.kind == TypeKind::Slice) {
                        int part_str = alloc_temp();
                        generate_expr(*part, part_str);
                        gen_concat(part_str);
                    } else if (pt.name == "bool") {
                        // cond ? "true" : "false" — two pooled literals
                        int t_reg = alloc_temp();
                        emit_pool_string_addr("true", t_reg);
                        int f_reg = alloc_temp();
                        emit_pool_string_addr("false", f_reg);
                        int cond = alloc_temp();
                        generate_expr(*part, cond);
                        int zero = alloc_temp();
                        emit_load_imm(zero, 0);
                        emit_opcode(OP_CMP); emit_byte(static_cast<uint8_t>(cond));
                        emit_byte(static_cast<uint8_t>(zero));
                        uint32_t jz_off = static_cast<uint32_t>(code_.size());
                        emit_opcode(OP_JZ); emit_u32(0);
                        gen_concat(t_reg);                      // true path
                        uint32_t jmp_end = static_cast<uint32_t>(code_.size());
                        emit_opcode(OP_JMP); emit_u32(0);
                        uint32_t false_path = static_cast<uint32_t>(code_.size());
                        code_[jz_off + 1] = false_path & 0xFF;
                        code_[jz_off + 2] = (false_path >> 8) & 0xFF;
                        code_[jz_off + 3] = (false_path >> 16) & 0xFF;
                        code_[jz_off + 4] = (false_path >> 24) & 0xFF;
                        gen_concat(f_reg);                      // false path
                        uint32_t end = static_cast<uint32_t>(code_.size());
                        code_[jmp_end + 1] = end & 0xFF;
                        code_[jmp_end + 2] = (end >> 8) & 0xFF;
                        code_[jmp_end + 3] = (end >> 16) & 0xFF;
                        code_[jmp_end + 4] = (end >> 24) & 0xFF;
                    } else {
                        // i32/u32/char → decimal via text_str_from_int into
                        // a 16-byte scratch, then concat.
                        if (from_int_id < 0) {
                            errors_.push_back("Format-string integer interpolation "
                                              "requires the string stdlib: add "
                                              "'#include Str = <stdlib.text>'");
                            continue;
                        }
                        int scratch = alloc_temp();
                        emit_load_imm(3, 16);
                        emit_load_imm(0, 200);                 // SYS_ALLOC(16)
                        emit_opcode(0xCD); emit_byte(0x80);
                        emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(scratch));
                        emit_byte(0);
                        int val = alloc_temp();
                        generate_expr(*part, val);
                        // text_str_from_int(n, buf): R0=n, R1=buf
                        emit_opcode(OP_MOV); emit_byte(0);
                        emit_byte(static_cast<uint8_t>(val));
                        emit_opcode(OP_MOV); emit_byte(1);
                        emit_byte(static_cast<uint8_t>(scratch));
                        emit_load_imm(6, static_cast<uint32_t>(from_int_id));
                        emit_opcode(0xCD); emit_byte(0x81);
                        gen_concat(scratch);
                    }
                }
            }
            emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg));
            emit_byte(static_cast<uint8_t>(buf_reg));
            break;
        }
        case DemiExpr::Kind::LiteralInt:
            // 64-bit-typed literals (and values past 32 bits) use
            // LOAD_IMM64 (10 bytes, full 64-bit immediate); everything
            // else stays on the 6-byte LOAD_IMM.
            if (expr.expr_type &&
                (expr.expr_type->name == "i64" || expr.expr_type->name == "u64") &&
                (static_cast<uint64_t>(expr.int_value) > 0xFFFFFFFFULL ||
                 static_cast<uint64_t>(expr.int_value & 0xFFFFFFFF00000000ULL) ==
                     0xFFFFFFFF00000000ULL)) {
                emit_opcode(0x53);  // LOAD_IMM64
                emit_byte(static_cast<uint8_t>(dest_reg));
                for (int b = 0; b < 8; ++b) {
                    emit_byte(static_cast<uint8_t>(
                        (static_cast<uint64_t>(expr.int_value) >> (8 * b)) & 0xFF));
                }
            } else {
                emit_load_imm(dest_reg, static_cast<uint32_t>(expr.int_value));
            }
            break;
        
        case DemiExpr::Kind::LiteralFloat: {
            // Store float as 32-bit int pattern
            union { float f; uint32_t i; } u;
            u.f = static_cast<float>(expr.float_value);
            emit_load_imm(dest_reg, u.i);
            break;
        }
        
        case DemiExpr::Kind::LiteralBool:
            emit_load_imm(dest_reg, expr.bool_value ? 1 : 0);
            break;
        
        case DemiExpr::Kind::Identifier: {
            emit_var_load(expr.literal, dest_reg);
            break;
        }
        
        
        case DemiExpr::Kind::Unary: {
            if (expr.unary_op == UnaryOp::Neg) {
                int tmp = alloc_temp();
                generate_expr(*expr.operand, tmp);
                int zero = alloc_temp();
                emit_load_imm(zero, 0);
                emit_opcode(OP_SUB); emit_byte(static_cast<uint8_t>(zero)); emit_byte(static_cast<uint8_t>(tmp));
                emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(static_cast<uint8_t>(zero));
            }
            if (expr.unary_op == UnaryOp::Deref) {
                // *p → load the dword p points at. Pointers hold VM-space
                // addresses (heap objects: 0x10000+arena_offset; boxed
                // scalar cells; null: 0). Lowered as WIDE + LOADR on both
                // targets — the VM dword path (item 6) and the native
                // 32-bit load share the same lowering.
                int p_reg = alloc_temp();
                generate_expr(*expr.operand, p_reg);
                emit_opcode(OP_WIDE);
                emit_opcode(0x41); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(static_cast<uint8_t>(p_reg)); // LOADR dest, [p]
                break;
            }
            if (expr.unary_op == UnaryOp::Ref) {
                // &x → the address of x. Scalars are BOXED: the variable's
                // home register holds a VM-space cell address, and every
                // read/write goes through the cell so *p and x observe each
                // other. Boxing happens at function/let entry (pre-scan of
                // address-taken variables) — doing it lazily mid-body is
                // unsafe because the next call's save/restore snapshot
                // resurrects the pre-boxing register content while
                // var_boxes_ still claims a cell address.
                if (expr.operand && expr.operand->kind == DemiExpr::Kind::Identifier) {
                    const std::string& name = expr.operand->literal;
                    auto fo = frame_offsets_.find(name);
                    if (fo != frame_offsets_.end()) {
                        // Frame local: &x = the slot's stored pointer — the
                        // box cell's address for value types (the slot was
                        // boxed at declaration), or the object's address for
                        // struct/array/pointer types (stored unboxed).
                        if (!var_boxes_.count(name) &&
                            !(expr.operand->expr_type &&
                              type_holds_address(expr.operand->expr_type.get()))) {
                            // Pre-scan miss: box now so the slot holds a cell
                            // address rather than a raw value.
                            emit_box_variable(name);
                        }
                        int tmp = alloc_temp();
                        emit_frame_addr(tmp, fo->second);
                        emit_opcode(OP_WIDE);
                        emit_opcode(0x41); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(static_cast<uint8_t>(tmp)); // dest = [slot]
                    } else {
                    int src = get_var_reg(name);
                    if (src >= 0) {
                        if (!var_boxes_.count(name)) {
                            // Pre-scan miss (e.g. a Ref synthesized outside a
                            // scanned subtree): box now rather than hand out
                            // a value as an address. This fires before the
                            // enclosing call's arg registers are assigned,
                            // and the caller saves locals after arg
                            // evaluation for extern calls, so the rewrite
                            // holds there; plain VM calls snapshot first,
                            // which is why the pre-scan is authoritative.
                            // Types whose register already holds a VM address
                            // (structs, arrays, slices, pointers) pass
                            // through unboxed.
                            if (!(expr.operand->expr_type &&
                                  type_holds_address(expr.operand->expr_type.get()))) {
                                emit_box_variable(name);
                            }
                        }
                        emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(static_cast<uint8_t>(src));
                    } else {
                        emit_load_imm(dest_reg, 0);
                    }
                    }
                } else if (expr.operand) {
                    // Address-of a temporary (e.g. array element) — evaluate
                    // and pass the object address through.
                    generate_expr(*expr.operand, dest_reg);
                } else {
                    emit_load_imm(dest_reg, 0);
                }
                break;
            }
            break;
        }
        case DemiExpr::Kind::Binary: {
            // Window-temp destinations evaluate the left operand directly
            // into dest_reg: a chain of N left-associative operations then
            // holds exactly ONE live temp (the right operand) instead of one
            // per nesting level — the old shape exhausted the 49-register
            // window around ~40 terms. Window regs (R8+) are protected across
            // VM-function calls by the call save/restore, so the intermediate
            // in dest survives the right operand's evaluation. Non-window
            // destinations (R0-R7 arg registers — a VM CALL clobbers them and
            // they have no spill protection here) keep the two-temp shape.
            const bool direct_dest = dest_reg >= 8;
            // 64-bit operand types (i64/u64) select the 64-bit ALU family —
            // without this the 32-bit ops truncate the high word (big + c
            // lost bits). Bitwise/shift ops stay 32-bit (no 64-bit forms for
            // AND/OR/XOR/SHL/SHR in the VM ISA).
            const bool is_64bit_op =
                expr.expr_type &&
                (expr.expr_type->name == "i64" || expr.expr_type->name == "u64") &&
                expr.bin_op != BinaryOp::And && expr.bin_op != BinaryOp::Or &&
                expr.bin_op != BinaryOp::BitAnd && expr.bin_op != BinaryOp::BitOr &&
                expr.bin_op != BinaryOp::BitXor && expr.bin_op != BinaryOp::Shl &&
                expr.bin_op != BinaryOp::Shr;
            int left_reg = direct_dest ? dest_reg : alloc_temp();
            generate_expr(*expr.left, left_reg);
            // Evaluate right into temp reg
            int right_reg = alloc_temp();
            generate_expr(*expr.right, right_reg);
            
            // Emit the binary op into left_reg (== dest_reg when direct),
            // then copy to dest_reg when they differ. 64-bit operand types
            // (i64/u64) select the 64-bit ALU family — without this the
            // 32-bit ops truncate the high word (big + c lost bits).
            uint8_t op = OP_ADD;
            switch (expr.bin_op) {
                case BinaryOp::Add: op = is_64bit_op ? 0x50 : OP_ADD; break;   // ADD64
                case BinaryOp::Sub: op = is_64bit_op ? 0x51 : OP_SUB; break;   // SUB64
                case BinaryOp::Mul: op = is_64bit_op ? 0x54 : OP_MUL; break;   // MUL64
                case BinaryOp::Div: op = is_64bit_op ? 0x55 : OP_DIV; break;   // DIV64
                case BinaryOp::Eq: case BinaryOp::Ne:
                case BinaryOp::Lt: case BinaryOp::Gt:
                case BinaryOp::Le: case BinaryOp::Ge: {
                    // CMP sets flags, then conditional jump (CMP64 0x5C for
                    // 64-bit operand types)
                    emit_opcode(is_64bit_op ? 0x5C : OP_CMP);
                    emit_byte(static_cast<uint8_t>(left_reg)); emit_byte(static_cast<uint8_t>(right_reg));
                    // Both operands are dead after the CMP — reclaim the
                    // right subtree's temps (see the rollback note below the
                    // arithmetic op) so comparisons inside long chains don't
                    // ratchet the temp cursor upward.
                    if (right_reg > dest_reg) {
                        next_local_reg_ = right_reg;
                    }
                    
                    uint8_t jmp_op = OP_JZ;
                    switch (expr.bin_op) {
                        case BinaryOp::Eq: jmp_op = OP_JZ; break;
                        case BinaryOp::Ne: jmp_op = OP_JNZ; break;
                        case BinaryOp::Lt: jmp_op = 0x26; break; // JL
                        case BinaryOp::Gt: jmp_op = 0x25; break; // JG
                        case BinaryOp::Le: jmp_op = 0x28; break; // JLE
                        case BinaryOp::Ge: jmp_op = 0x27; break; // JGE
                        default: break;
                    }
                    
                    // Jump to true path if condition met
                    uint32_t jmp_offset = static_cast<uint32_t>(code_.size());
                    emit_opcode(jmp_op); emit_u32(0); // placeholder
                    
                    // False path: dest = 0
                    emit_load_imm(static_cast<int>(dest_reg), 0);
                    uint32_t skip_true = static_cast<uint32_t>(code_.size());
                    emit_opcode(OP_JMP); emit_u32(0);
                    
                    // True path: dest = 1
                    uint32_t true_target = static_cast<uint32_t>(code_.size());
                    emit_load_imm(static_cast<int>(dest_reg), 1);
                    
                    // Patch jumps
                    patch_jump(jmp_offset, true_target);
                    patch_jump(skip_true, static_cast<uint32_t>(code_.size()));
                    return;
                }
                case BinaryOp::And: op = OP_AND; break;
                case BinaryOp::Or: op = OP_OR; break;   // 0/1 booleans: bitwise OR == logical OR
                case BinaryOp::BitAnd: op = OP_AND; break;
                case BinaryOp::BitOr: op = OP_OR; break;
                case BinaryOp::BitXor: op = OP_XOR; break;
                case BinaryOp::Shl: op = OP_SHL; break;
                case BinaryOp::Shr: op = OP_SHR; break;
                case BinaryOp::Mod: op = is_64bit_op ? 0x5F : OP_MOD; break;   // MOD64
            }
            // Shifts are the one binary op with an asymmetric VM form:
            // SHL/SHR encode (reg, imm8) — the second byte is the shift
            // AMOUNT, not a register index (see enc_shift in the assembler
            // and handle_shl/handle_shr). Emitting right_reg there shifts
            // by the register's NUMBER. When the amount is a compile-time
            // constant, emit the imm form directly. A variable amount has
            // no VM encoding; the semantic pass flags it as an error, and
            // here a shift of 0 keeps the bytecode well-formed (value
            // unchanged) rather than shifting by a register index.
            if (expr.bin_op == BinaryOp::Shl || expr.bin_op == BinaryOp::Shr) {
                int64_t amount = 0;
                if (expr.right->kind == DemiExpr::Kind::LiteralInt) {
                    amount = expr.right->int_value;
                    if (amount < 0) amount = 0;
                    if (amount > 63) amount = 63;
                } else {
                    // Still evaluate the right subtree: it may carry side
                    // effects or a semantic error we already reported.
                    generate_expr(*expr.right, right_reg);
                    if (right_reg > dest_reg) {
                        next_local_reg_ = right_reg;
                    }
                    errors_.push_back(
                        "shift by a non-constant amount is not supported by the VM ISA "
                        "(SHL/SHR encode an immediate shift); use a constant amount");
                }
                emit_opcode(op);
                emit_byte(static_cast<uint8_t>(left_reg));
                emit_byte(static_cast<uint8_t>(amount));
                if (left_reg != dest_reg) {
                    emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(static_cast<uint8_t>(left_reg));
                }
                return;
            }
            emit_opcode(op); emit_byte(static_cast<uint8_t>(left_reg)); emit_byte(static_cast<uint8_t>(right_reg));
            // Copy result to destination
            if (left_reg != dest_reg) {
                emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(static_cast<uint8_t>(left_reg));
            }
            // The right subtree is fully consumed — reclaim its temp and
            // everything the right evaluation allocated above it. Without
            // this, an N-term chain holds N temps (one right_reg per level,
            // none reclaimed until the statement ends) and exhausts the
            // window around ~40 terms. Rolling back to right_reg keeps every
            // register the caller still holds (dest_reg, earlier operands)
            // untouched — they all live below right_reg.
            if (right_reg > dest_reg) {
                next_local_reg_ = right_reg;
            }
            break;
        }
        
        case DemiExpr::Kind::Call: {
            // Exception(name, id, reason, resolution) — the builtin exception
            // constructor — and #defineException types, whose constructors
            // take the user's custom fields. Both allocate a heap record:
            //   [+0] type_tag   [+4] name   [+8] id
            //   [+12] reason    [+16] resolution
            //   [+20...] custom fields (user-defined types only)
            // All values are VM addresses of NUL-terminated strings (0 when
            // the argument is absent). Returns the record's address.
            if (expr.left && expr.left->kind == DemiExpr::Kind::Identifier &&
                (expr.left->literal == "Exception" ||
                 exception_type_tags_.count(expr.left->literal))) {
                const bool builtin = expr.left->literal == "Exception";
                const int32_t tag = builtin
                    ? 0 : exception_type_tags_.at(expr.left->literal);
                // Custom types append their fields after the 4 standard
                // slots: [obj+20+i*4].
                const size_t custom_count = builtin ? 0 : expr.args.size();
                const size_t alloc_bytes = 24 + 4 * custom_count;

                int obj_reg = alloc_temp();
                // SYS_ALLOC(alloc_bytes): R0=200, R3=size
                emit_load_imm(3, static_cast<uint32_t>(alloc_bytes));
                emit_load_imm(0, 200);
                emit_opcode(0xCD); emit_byte(0x80);   // R0 = record base
                emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(obj_reg)); emit_byte(0);

                // type tag at [obj+0]
                int scratch = alloc_temp();
                emit_load_imm(scratch, static_cast<uint32_t>(tag));
                emit_opcode(OP_WIDE);
                emit_opcode(0x43); emit_byte(0); emit_byte(static_cast<uint8_t>(scratch));

                // Fields: name→[obj+4], id→[obj+8], reason→[obj+12],
                // resolution→[obj+16]. Named args map by field name;
                // positional args fill the slots in order; missing = 0.
                int slot_of[4] = {-1, -1, -1, -1};
                static const char* kFieldNames[4] = {"name", "id", "reason", "resolution"};
                int next_positional = 0;
                for (size_t a = 0; a < expr.args.size() && a < 4; ++a) {
                    std::string nm = (a < expr.arg_names.size())
                        ? expr.arg_names[a] : std::string();
                    int slot = -1;
                    if (!nm.empty()) {
                        for (int k = 0; k < 4; ++k) {
                            if (nm == kFieldNames[k]) { slot = k; break; }
                        }
                    }
                    if (slot < 0) slot = next_positional;
                    if (slot >= 0 && slot < 4) slot_of[slot] = static_cast<int>(a);
                    ++next_positional;
                }
                for (int f = 0; f < 4; ++f) {
                    int val_reg = alloc_temp();
                    if (slot_of[f] >= 0) {
                        generate_expr(*expr.args[slot_of[f]], val_reg);
                    } else {
                        emit_load_imm(val_reg, 0);
                    }
                    // addr = obj + 4*(f+1)
                    int addr_reg = alloc_temp();
                    emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(addr_reg));
                    emit_byte(static_cast<uint8_t>(obj_reg));
                    int off_reg = alloc_temp();
                    emit_load_imm(off_reg, static_cast<uint32_t>(4 * (f + 1)));
                    emit_opcode(OP_ADD); emit_byte(static_cast<uint8_t>(addr_reg));
                    emit_byte(static_cast<uint8_t>(off_reg));
                    emit_opcode(OP_WIDE);
                    emit_opcode(0x43); emit_byte(static_cast<uint8_t>(addr_reg));
                    emit_byte(static_cast<uint8_t>(val_reg));
                }
                // Custom fields → [obj+20+i*4]
                for (size_t c = 0; c < custom_count; ++c) {
                    int val_reg = alloc_temp();
                    generate_expr(*expr.args[c], val_reg);
                    int addr_reg = alloc_temp();
                    emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(addr_reg));
                    emit_byte(static_cast<uint8_t>(obj_reg));
                    int off_reg = alloc_temp();
                    emit_load_imm(off_reg, static_cast<uint32_t>(20 + 4 * c));
                    emit_opcode(OP_ADD); emit_byte(static_cast<uint8_t>(addr_reg));
                    emit_byte(static_cast<uint8_t>(off_reg));
                    emit_opcode(OP_WIDE);
                    emit_opcode(0x43); emit_byte(static_cast<uint8_t>(addr_reg));
                    emit_byte(static_cast<uint8_t>(val_reg));
                }
                emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg));
                emit_byte(static_cast<uint8_t>(obj_reg));
                break;
            }
            // Handle direct function calls and method calls
            std::string func_name;
            if (expr.left) {
                if (expr.left->kind == DemiExpr::Kind::Identifier) {
                    func_name = expr.left->literal;
                } else if (expr.left->kind == DemiExpr::Kind::Member) {
                    // Builtin-type methods (a.len(), "42".to_int()): the
                    // semantic pass stamps the canonical dispatch name;
                    // dispatch as an extern with the receiver as arg0.
                    if (!expr.builtin_method.empty()) {
                        // Float to_string: a receiver-call extern into the
                        // stdlib (io_f32_to_str in the .so; the native blob
                        // provides the integer-part fallback). Mirrors the
                        // int path: SYS_ALLOC'd 16-byte scratch as buf; the
                        // stdlib writes the text and returns the scratch as
                        // the string address. Other builtin methods (len(),
                        // eq(), ...) take the general receiver path below.
                        const bool float_to_string =
                            expr.builtin_method.size() > 10 &&
                            expr.builtin_method.rfind(".to_string") ==
                                expr.builtin_method.size() - 10 &&
                            expr.left->left && expr.left->left->expr_type &&
                            (expr.left->left->expr_type->name == "f32" ||
                             expr.left->left->expr_type->name == "f64");
                        auto ext_it2 = extern_ids_.find(expr.builtin_method);
                        if (float_to_string && ext_it2 != extern_ids_.end()) {
                            std::vector<int> live_regs_f = collect_saved_regs();
                            for (int reg : live_regs_f) {
                                emit_opcode(OP_PUSH); emit_byte(static_cast<uint8_t>(reg));
                            }
                            int self_f = alloc_temp();
                            generate_expr(*expr.left->left, self_f);
                            emit_load_imm(3, 16);
                            emit_load_imm(0, 200);
                            emit_opcode(0xCD); emit_byte(0x80);   // scratch = SYS_ALLOC(16)
                            int scratch_f = alloc_temp();
                            emit_mov_arg(scratch_f, 0, false);
                            emit_mov_arg(0, self_f, false);       // arg0: f32 bits
                            emit_mov_arg(1, scratch_f, false);    // arg1: buf VM addr
                            emit_load_imm(6, static_cast<uint32_t>(ext_it2->second));
                            emit_opcode(0xCD); emit_byte(0x81);
                            for (auto rit = live_regs_f.rbegin(); rit != live_regs_f.rend(); ++rit) {
                                emit_opcode(OP_POP); emit_byte(static_cast<uint8_t>(*rit));
                            }
                            if (dest_reg != 0) {
                                emit_mov_arg(dest_reg, scratch_f, false);
                            }
                            break;
                        }
                        if (ext_it2 != extern_ids_.end()) {
                            std::vector<int> live_regs2 = collect_saved_regs();
                            for (int reg : live_regs2) {
                                emit_opcode(OP_PUSH); emit_byte(static_cast<uint8_t>(reg));
                            }
                            int self_reg = alloc_temp();
                            generate_expr(*expr.left->left, self_reg);
                            // to_string() methods: the value → text_str_from_int
                            // (n, buf) needs a SYS_ALLOC'd scratch as buf, and
                            // the result is the buffer address. The value moves
                            // via MOV64: a 64-bit receiver's high word must
                            // survive the mode-aware 32-bit MOV.
                            const bool self_is64 =
                                expr.left->left->expr_type &&
                                (expr.left->left->expr_type->name == "i64" ||
                                 expr.left->left->expr_type->name == "u64");
                            const bool to_string_form =
                                expr.builtin_method.size() > 10 &&
                                expr.builtin_method.rfind(".to_string") ==
                                    expr.builtin_method.size() - 10 &&
                                expr.left->left->expr_type &&
                                expr.left->left->expr_type->name != "f32" &&
                                expr.left->left->expr_type->name != "f64";
                            if (to_string_form) {
                                // scratch = SYS_ALLOC(16)
                                emit_load_imm(3, 16);
                                emit_load_imm(0, 200);
                                emit_opcode(0xCD); emit_byte(0x80);
                                int scratch_reg = alloc_temp();
                                emit_mov_arg(scratch_reg, 0, false);   // 32-bit addr move
                                emit_mov_arg(0, self_reg, self_is64);  // n (full 64 bits)
                                emit_mov_arg(1, scratch_reg, false);   // buf addr
                                emit_load_imm(6, static_cast<uint32_t>(ext_it2->second));
                                emit_opcode(0xCD); emit_byte(0x81);
                                for (auto rit = live_regs2.rbegin(); rit != live_regs2.rend(); ++rit) {
                                    emit_opcode(OP_POP); emit_byte(static_cast<uint8_t>(*rit));
                                }
                                if (dest_reg != 0) {
                                    emit_mov_arg(dest_reg, 0, self_is64);  // result = buf
                                }
                                break;
                            }
                            emit_mov_arg(0, self_reg, self_is64);
                            for (size_t i = 0; i < expr.args.size() && i < 3; i++) {
                                int arg_reg = alloc_temp();
                                generate_expr(*expr.args[i], arg_reg);
                                bool arg64 = expr.args[i]->expr_type &&
                                    (expr.args[i]->expr_type->name == "i64" ||
                                     expr.args[i]->expr_type->name == "u64");
                                if (arg_reg != static_cast<int>(i + 1)) {
                                    emit_mov_arg(i + 1, arg_reg, arg64);
                                }
                            }
                            emit_load_imm(6, static_cast<uint32_t>(ext_it2->second));
                            emit_opcode(0xCD); emit_byte(0x81);
                            for (auto rit = live_regs2.rbegin(); rit != live_regs2.rend(); ++rit) {
                                emit_opcode(OP_POP); emit_byte(static_cast<uint8_t>(*rit));
                            }
                            if (dest_reg != 0) {
                                emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(0);
                            }
                            break;
                        }
                    }
                    // Method call like console.println — map to builtins
                    if (expr.left->left && expr.left->left->kind == DemiExpr::Kind::Identifier) {
                        std::string obj = expr.left->left->literal;
                        std::string method = expr.left->literal;
                        std::string dotted = obj + "." + method;
                        auto ext_it = extern_ids_.find(dotted);
                        if (ext_it != extern_ids_.end()) {
                            // Extern (stdlib) call: save live locals, move
                            // args into R0-R3, set R6 = id, INT 0x81.
                            // Builtin-type methods (a.len()) are receiver
                            // calls: R0 = the receiver, args start at R1.
                            const bool receiver_call = expr.left->left &&
                                expr.left->left->expr_type != nullptr;
                            std::vector<int> live_regs = collect_saved_regs();
                            for (int reg : live_regs) {
                                emit_opcode(OP_PUSH); emit_byte(static_cast<uint8_t>(reg));
                            }
                            const uint8_t arg_base = receiver_call ? 1 : 0;
                            if (receiver_call) {
                                int self_reg = alloc_temp();
                                generate_expr(*expr.left->left, self_reg);
                                emit_opcode(OP_MOV); emit_byte(0); emit_byte(static_cast<uint8_t>(self_reg));
                            }
                            std::vector<int> arg_regs;
                            for (size_t i = 0; i < expr.args.size() && i + arg_base < 4; i++) {
                                int arg_reg = alloc_temp();
                                generate_expr(*expr.args[i], arg_reg);
                                arg_regs.push_back(arg_reg);
                            }
                            for (size_t i = 0; i < arg_regs.size(); i++) {
                                if (arg_regs[i] != static_cast<int>(i + arg_base)) {
                                    // 64-bit args move via MOV64: the plain
                                    // MOV truncates to 32 bits in 32-bit mode.
                                    bool a64 = i + arg_base < static_cast<size_t>(expr.args.size()) &&
                                        expr.args[i + arg_base - arg_base] &&
                                        expr.args[i + arg_base - arg_base]->expr_type &&
                                        (expr.args[i + arg_base - arg_base]->expr_type->name == "i64" ||
                                         expr.args[i + arg_base - arg_base]->expr_type->name == "u64");
                                    emit_mov_arg(i + arg_base, arg_regs[i], a64);
                                }
                            }
                            emit_load_imm(6, static_cast<uint32_t>(ext_it->second));  // R6 = id
                            emit_opcode(0xCD); emit_byte(0x81);                        // INT 0x81
                            for (auto rit = live_regs.rbegin(); rit != live_regs.rend(); ++rit) {
                                emit_opcode(OP_POP); emit_byte(static_cast<uint8_t>(*rit));
                            }
                            if (dest_reg != 0) {
                                emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(0);
                            }
                            break;
                        }
                        // --- Compiler intrinsics (no include required) ---
                        // sys.* and array.* touch VM internals (heap,
                        // clock, array headers) and are part of the
                        // language runtime, not the DASM library. The
                        // for-in desugaring emits array.len/array.get
                        // directly. Everything else must be declared via
                        // an #include'd library header and dispatched as
                        // an extern call above.
                        if (obj == "sys" && method == "alloc") {
                            // SYS_ALLOC (200): bump allocate from VM heap
                            int size_reg = alloc_temp();
                            if (!expr.args.empty()) {
                                generate_expr(*expr.args[0], size_reg);
                            } else {
                                emit_load_imm(size_reg, 0);
                            }
                            emit_load_imm(0, 200);        // R0 = SYS_ALLOC
                            emit_opcode(OP_MOV); emit_byte(3); emit_byte(static_cast<uint8_t>(size_reg)); // R3 = size
                            emit_opcode(0xCD); emit_byte(0x80); // INT 0x80
                            if (dest_reg != 0) {
                                emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(0);
                            }
                            break;
                        }
                        if (obj == "sys" && method == "time_ms") {
                            // SYS_TIME_MS (202): get monotonic milliseconds
                            emit_load_imm(0, 202);        // R0 = SYS_TIME_MS
                            emit_opcode(0xCD); emit_byte(0x80); // INT 0x80
                            if (dest_reg != 0) {
                                emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(0);
                            }
                            break;
                        }
                        if (obj == "sys" && method == "random") {
                            // SYS_RANDOM (203): get pseudo-random u32
                            emit_load_imm(0, 203);        // R0 = SYS_RANDOM
                            emit_opcode(0xCD); emit_byte(0x80); // INT 0x80
                            if (dest_reg != 0) {
                                emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(0);
                            }
                            break;
                        }
                        if (obj == "sys" && method == "argc") {
                            // SYS_ARGC (222): host argument count
                            emit_load_imm(0, 222);
                            emit_opcode(0xCD); emit_byte(0x80);
                            if (dest_reg != 0) {
                                emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(0);
                            }
                            break;
                        }
                        if (obj == "sys" && method == "argv") {
                            // SYS_ARGV (223): argv block (NUL-terminated i32
                            // pointer array + packed strings in VM memory)
                            emit_load_imm(0, 223);
                            emit_opcode(0xCD); emit_byte(0x80);
                            if (dest_reg != 0) {
                                emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(0);
                            }
                            break;
                        }
                        if (obj == "array" && method == "new") {
                            // array.new(size) — SYS_ARRAY_NEW(208)
                            int sz_reg = alloc_temp();
                            if (!expr.args.empty()) generate_expr(*expr.args[0], sz_reg);
                            else emit_load_imm(sz_reg, 0);
                            emit_load_imm(0, 208);
                            emit_opcode(OP_MOV); emit_byte(3); emit_byte(static_cast<uint8_t>(sz_reg));
                            emit_opcode(0xCD); emit_byte(0x80);
                            if (dest_reg != 0) {
                                emit_opcode(OP_MOV);
                            }
                            emit_byte(static_cast<uint8_t>(dest_reg));
                            emit_byte(0);
                            break;
                        }
                        if (obj == "array" && method == "get") {
                            // array.get(arr, i) — SYS_ARRAY_GET(209)
                            if (expr.args.size() >= 2) {
                                int arr_reg = alloc_temp(), idx_reg = alloc_temp();
                                generate_expr(*expr.args[0], arr_reg);
                                generate_expr(*expr.args[1], idx_reg);
                                emit_load_imm(0, 209);
                                emit_opcode(OP_MOV); emit_byte(3); emit_byte(static_cast<uint8_t>(arr_reg));
                                emit_opcode(OP_MOV); emit_byte(1); emit_byte(static_cast<uint8_t>(idx_reg));
                                emit_opcode(0xCD); emit_byte(0x80);
                                if (dest_reg != 0) {
                                    emit_opcode(OP_MOV);
                                }
                                emit_byte(static_cast<uint8_t>(dest_reg));
                                emit_byte(0);
                            }
                            break;
                        }
                        if (obj == "array" && method == "set") {
                            // array.set(arr, i, val) — SYS_ARRAY_SET(210)
                            if (expr.args.size() >= 3) {
                                int arr_reg = alloc_temp(), idx_reg = alloc_temp(), val_reg = alloc_temp();
                                generate_expr(*expr.args[0], arr_reg);
                                generate_expr(*expr.args[1], idx_reg);
                                generate_expr(*expr.args[2], val_reg);
                                emit_load_imm(0, 210);
                                emit_opcode(OP_MOV); emit_byte(3); emit_byte(static_cast<uint8_t>(arr_reg));
                                emit_opcode(OP_MOV); emit_byte(1); emit_byte(static_cast<uint8_t>(idx_reg));
                                emit_opcode(OP_MOV); emit_byte(2); emit_byte(static_cast<uint8_t>(val_reg));
                                emit_opcode(0xCD); emit_byte(0x80);
                                if (dest_reg != 0) {
                                    emit_opcode(OP_MOV);
                                }
                                emit_byte(static_cast<uint8_t>(dest_reg));
                                emit_byte(0);
                            }
                            break;
                        }
                        if (obj == "array" && method == "len") {
                            // array.len(arr) — SYS_ARRAY_LEN(216)
                            if (!expr.args.empty()) {
                                int arr_reg = alloc_temp();
                                generate_expr(*expr.args[0], arr_reg);
                                emit_load_imm(0, 216);
                                emit_opcode(OP_MOV); emit_byte(3); emit_byte(static_cast<uint8_t>(arr_reg));
                                emit_opcode(0xCD); emit_byte(0x80);
                                if (dest_reg != 0) {
                                    emit_opcode(OP_MOV);
                                }
                                emit_byte(static_cast<uint8_t>(dest_reg));
                                emit_byte(0);
                            }
                            break;
                        }
                        // gfx.* intrinsics — the virtual display. Same
                        // register shape as sys.*: syscall number in R0,
                        // args in R1-R3 (RBX/RCX/RDX), INT 0x80.
                        if (obj == "gfx" && method == "open") {
                            // Native target: route to the stdlib's
                            // gfx_win_open X11 binding when the program
                            // includes <stdlib.gfx> (the INT 0x80 GFX
                            // vectors are VM-only — the engine owns the
                            // virtual display there). Without the
                            // include the extern doesn't exist; keep the
                            // VM intrinsic, which the native runtime
                            // answers with -1.
                            const int win_open_id =
                                is_native_target() ? find_extern_by_symbol("gfx_win_open") : -1;
                            if (win_open_id >= 0) {
                                std::vector<int> live_regs = collect_saved_regs();
                                for (int reg : live_regs) {
                                    emit_opcode(OP_PUSH); emit_byte(static_cast<uint8_t>(reg));
                                }
                                int w_reg = alloc_temp(), h_reg = alloc_temp();
                                if (expr.args.size() >= 2) {
                                    generate_expr(*expr.args[0], w_reg);
                                    generate_expr(*expr.args[1], h_reg);
                                } else {
                                    emit_load_imm(w_reg, 0);
                                    emit_load_imm(h_reg, 0);
                                }
                                emit_opcode(OP_MOV); emit_byte(0); emit_byte(static_cast<uint8_t>(w_reg));
                                emit_opcode(OP_MOV); emit_byte(1); emit_byte(static_cast<uint8_t>(h_reg));
                                emit_load_imm(6, static_cast<uint32_t>(win_open_id));  // R6 = id
                                emit_opcode(0xCD); emit_byte(0x81);                    // INT 0x81
                                for (auto rit = live_regs.rbegin(); rit != live_regs.rend(); ++rit) {
                                    emit_opcode(OP_POP); emit_byte(static_cast<uint8_t>(*rit));
                                }
                                if (dest_reg != 0) {
                                    emit_opcode(OP_MOV);
                                }
                                emit_byte(static_cast<uint8_t>(dest_reg));
                                emit_byte(0);
                                break;
                            }
                            // gfx.open(w, h) — SYS_GFX_OPEN(218).
                            // INT 0x80 ABI: arg1 = RBX (VM R3),
                            // arg2 = RCX (VM R1), arg3 = RDX (VM R2).
                            int w_reg = alloc_temp(), h_reg = alloc_temp();
                            if (expr.args.size() >= 2) {
                                generate_expr(*expr.args[0], w_reg);
                                generate_expr(*expr.args[1], h_reg);
                            } else {
                                emit_load_imm(w_reg, 0);
                                emit_load_imm(h_reg, 0);
                            }
                            emit_load_imm(0, 218);
                            emit_opcode(OP_MOV); emit_byte(3); emit_byte(static_cast<uint8_t>(w_reg));
                            emit_opcode(OP_MOV); emit_byte(1); emit_byte(static_cast<uint8_t>(h_reg));
                            emit_opcode(0xCD); emit_byte(0x80);
                            if (dest_reg != 0) {
                                emit_opcode(OP_MOV);
                            }
                            emit_byte(static_cast<uint8_t>(dest_reg));
                            emit_byte(0);
                            break;
                        }
                        if (obj == "gfx" && method == "present") {
                            // Native: gfx_win_present(fb, w, h). The VM
                            // intrinsic takes (fb) alone (the engine's
                            // device knows the dimensions); the X11
                            // binding needs them explicitly, so the
                            // native route also accepts the 3-arg form.
                            // A 1-arg native call keeps the VM shape and
                            // passes the buffer unchecked only when the
                            // window's recorded size is unknown — route
                            // 1-arg calls to the binding with the
                            // recorded window size? The binding validates
                            // against it and fails closed, so keep 1-arg
                            // native calls on the VM path (which the
                            // native runtime answers with -ENOSYS).
                            const int win_present_id =
                                is_native_target() ? find_extern_by_symbol("gfx_win_present") : -1;
                            if (win_present_id >= 0 && expr.args.size() >= 3) {
                                std::vector<int> live_regs = collect_saved_regs();
                                for (int reg : live_regs) {
                                    emit_opcode(OP_PUSH); emit_byte(static_cast<uint8_t>(reg));
                                }
                                int fb_reg = alloc_temp(), w_reg = alloc_temp(), h_reg = alloc_temp();
                                generate_expr(*expr.args[0], fb_reg);
                                generate_expr(*expr.args[1], w_reg);
                                generate_expr(*expr.args[2], h_reg);
                                emit_opcode(OP_MOV); emit_byte(0); emit_byte(static_cast<uint8_t>(fb_reg));
                                emit_opcode(OP_MOV); emit_byte(1); emit_byte(static_cast<uint8_t>(w_reg));
                                emit_opcode(OP_MOV); emit_byte(2); emit_byte(static_cast<uint8_t>(h_reg));
                                emit_load_imm(6, static_cast<uint32_t>(win_present_id));  // R6 = id
                                emit_opcode(0xCD); emit_byte(0x81);                       // INT 0x81
                                for (auto rit = live_regs.rbegin(); rit != live_regs.rend(); ++rit) {
                                    emit_opcode(OP_POP); emit_byte(static_cast<uint8_t>(*rit));
                                }
                                if (dest_reg != 0) {
                                    emit_opcode(OP_MOV);
                                }
                                emit_byte(static_cast<uint8_t>(dest_reg));
                                emit_byte(0);
                                break;
                            }
                            // gfx.present(fb) — SYS_GFX_PRESENT(219)
                            int fb_reg = alloc_temp();
                            if (!expr.args.empty()) generate_expr(*expr.args[0], fb_reg);
                            else emit_load_imm(fb_reg, 0);
                            emit_load_imm(0, 219);
                            emit_opcode(OP_MOV); emit_byte(3); emit_byte(static_cast<uint8_t>(fb_reg));
                            emit_opcode(0xCD); emit_byte(0x80);
                            if (dest_reg != 0) {
                                emit_opcode(OP_MOV);
                            }
                            emit_byte(static_cast<uint8_t>(dest_reg));
                            emit_byte(0);
                            break;
                        }
                        if (obj == "gfx" && method == "poll") {
                            // Native: gfx_win_poll() — X11 event pump.
                            const int win_poll_id =
                                is_native_target() ? find_extern_by_symbol("gfx_win_poll") : -1;
                            if (win_poll_id >= 0) {
                                std::vector<int> live_regs = collect_saved_regs();
                                for (int reg : live_regs) {
                                    emit_opcode(OP_PUSH); emit_byte(static_cast<uint8_t>(reg));
                                }
                                emit_load_imm(6, static_cast<uint32_t>(win_poll_id));  // R6 = id
                                emit_opcode(0xCD); emit_byte(0x81);                    // INT 0x81
                                for (auto rit = live_regs.rbegin(); rit != live_regs.rend(); ++rit) {
                                    emit_opcode(OP_POP); emit_byte(static_cast<uint8_t>(*rit));
                                }
                                if (dest_reg != 0) {
                                    emit_opcode(OP_MOV);
                                }
                                emit_byte(static_cast<uint8_t>(dest_reg));
                                emit_byte(0);
                                break;
                            }
                            // gfx.poll() or gfx.poll(state_vm) —
                            // SYS_GFX_POLL(220). With the state arg:
                            // R3 (RBX) = state address; the handler
                            // updates the state's mouse/key fields.
                            if (!expr.args.empty()) {
                                int st_reg = alloc_temp();
                                generate_expr(*expr.args[0], st_reg);
                                emit_opcode(OP_MOV); emit_byte(3); emit_byte(static_cast<uint8_t>(st_reg));
                            }
                            emit_load_imm(0, 220);
                            emit_opcode(0xCD); emit_byte(0x80);
                            if (dest_reg != 0) {
                                emit_opcode(OP_MOV);
                            }
                            emit_byte(static_cast<uint8_t>(dest_reg));
                            emit_byte(0);
                            break;
                        }
                        if (obj == "gfx" && method == "close") {
                            // Native: gfx_win_close().
                            const int win_close_id =
                                is_native_target() ? find_extern_by_symbol("gfx_win_close") : -1;
                            if (win_close_id >= 0) {
                                std::vector<int> live_regs = collect_saved_regs();
                                for (int reg : live_regs) {
                                    emit_opcode(OP_PUSH); emit_byte(static_cast<uint8_t>(reg));
                                }
                                emit_load_imm(6, static_cast<uint32_t>(win_close_id));  // R6 = id
                                emit_opcode(0xCD); emit_byte(0x81);                     // INT 0x81
                                for (auto rit = live_regs.rbegin(); rit != live_regs.rend(); ++rit) {
                                    emit_opcode(OP_POP); emit_byte(static_cast<uint8_t>(*rit));
                                }
                                if (dest_reg != 0) {
                                    emit_opcode(OP_MOV);
                                }
                                emit_byte(static_cast<uint8_t>(dest_reg));
                                emit_byte(0);
                                break;
                            }
                            // gfx.close() — SYS_GFX_CLOSE(221)
                            emit_load_imm(0, 221);
                            emit_opcode(0xCD); emit_byte(0x80);
                            if (dest_reg != 0) {
                                emit_opcode(OP_MOV);
                            }
                            emit_byte(static_cast<uint8_t>(dest_reg));
                            emit_byte(0);
                            break;
                        }
                        if (obj == "gfx" && (method == "width" || method == "height")) {
                            // Native: gfx_win_width()/gfx_win_height() —
                            // direct reads, no packed value to split (a
                            // SHR-based split in the router interacted
                            // badly with the register constant cache, and
                            // OP_DIV spills the VM's R2).
                            const char* sym = method == "width" ? "gfx_win_width"
                                                               : "gfx_win_height";
                            const int win_size_id =
                                is_native_target() ? find_extern_by_symbol(sym) : -1;
                            if (win_size_id >= 0) {
                                std::vector<int> live_regs = collect_saved_regs();
                                for (int reg : live_regs) {
                                    emit_opcode(OP_PUSH); emit_byte(static_cast<uint8_t>(reg));
                                }
                                emit_load_imm(6, static_cast<uint32_t>(win_size_id));  // R6 = id
                                emit_opcode(0xCD); emit_byte(0x81);                    // INT 0x81
                                for (auto rit = live_regs.rbegin(); rit != live_regs.rend(); ++rit) {
                                    emit_opcode(OP_POP); emit_byte(static_cast<uint8_t>(*rit));
                                }
                                if (dest_reg != 0) {
                                    emit_opcode(OP_MOV);
                                }
                                emit_byte(static_cast<uint8_t>(dest_reg));
                                emit_byte(0);
                                break;
                            }
                            // VM mode: no engine query vector yet — -1
                            if (dest_reg != 0) emit_load_imm(dest_reg, 0xFFFFFFFFu);
                            break;
                        }
                        if (obj == "gfx" && method == "resizable") {
                            // Native: gfx_win_resizable(lock).
                            const int win_resizable_id =
                                is_native_target() ? find_extern_by_symbol("gfx_win_resizable") : -1;
                            if (win_resizable_id >= 0) {
                                std::vector<int> live_regs = collect_saved_regs();
                                for (int reg : live_regs) {
                                    emit_opcode(OP_PUSH); emit_byte(static_cast<uint8_t>(reg));
                                }
                                int lock_reg = alloc_temp();
                                if (!expr.args.empty()) generate_expr(*expr.args[0], lock_reg);
                                else emit_load_imm(lock_reg, 1);
                                emit_opcode(OP_MOV); emit_byte(0); emit_byte(static_cast<uint8_t>(lock_reg));
                                emit_load_imm(6, static_cast<uint32_t>(win_resizable_id));
                                emit_opcode(0xCD); emit_byte(0x81);
                                for (auto rit = live_regs.rbegin(); rit != live_regs.rend(); ++rit) {
                                    emit_opcode(OP_POP); emit_byte(static_cast<uint8_t>(*rit));
                                }
                                if (dest_reg != 0) {
                                    emit_opcode(OP_MOV);
                                }
                                emit_byte(static_cast<uint8_t>(dest_reg));
                                emit_byte(0);
                                break;
                            }
                            // VM mode: SYS_GFX_RESIZABLE(224) — the engine's
                            // gfx device applies the size hints
                            int vm_lock_reg = alloc_temp();
                            if (!expr.args.empty()) generate_expr(*expr.args[0], vm_lock_reg);
                            else emit_load_imm(vm_lock_reg, 1);
                            emit_load_imm(0, 224);
                            emit_opcode(OP_MOV); emit_byte(1); emit_byte(static_cast<uint8_t>(vm_lock_reg));
                            emit_opcode(0xCD); emit_byte(0x80);
                            if (dest_reg != 0) {
                                emit_opcode(OP_MOV);
                            }
                            emit_byte(static_cast<uint8_t>(dest_reg));
                            emit_byte(0);
                            break;
                        }
                        // Dotted VM-function call. Two shapes:
                        //   - namespaced function:  test.Function(...)  →
                        //     the dotted name IS the function name
                        //   - instance method:      c.bump(...) →
                        //     "Class.method" where Class comes from the
                        //     instance expression's semantic type
                        // Builtin-type method (a.len()): dispatch as an
                        // extern with the receiver as argument 0.
                        if (!expr.builtin_method.empty()) {
                            auto ext_it2 = extern_ids_.find(expr.builtin_method);
                            if (ext_it2 != extern_ids_.end()) {
                                std::vector<int> live_regs = collect_saved_regs();
                                for (int reg : live_regs) {
                                    emit_opcode(OP_PUSH); emit_byte(static_cast<uint8_t>(reg));
                                }
                                int self_reg = alloc_temp();
                                generate_expr(*expr.left->left, self_reg);
                                emit_opcode(OP_MOV); emit_byte(0); emit_byte(static_cast<uint8_t>(self_reg));
                                for (size_t i = 0; i < expr.args.size() && i < 3; i++) {
                                    int arg_reg = alloc_temp();
                                    generate_expr(*expr.args[i], arg_reg);
                                    if (arg_reg != static_cast<int>(i + 1)) {
                                        emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(i + 1)); emit_byte(static_cast<uint8_t>(arg_reg));
                                    }
                                }
                                emit_load_imm(6, static_cast<uint32_t>(ext_it2->second));
                                emit_opcode(0xCD); emit_byte(0x81);
                                for (auto rit = live_regs.rbegin(); rit != live_regs.rend(); ++rit) {
                                    emit_opcode(OP_POP); emit_byte(static_cast<uint8_t>(*rit));
                                }
                                if (dest_reg != 0) {
                                    emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(0);
                                }
                                break;
                            }
                        }
                        std::string vm_name = obj + "." + method;
                        if (expr.left->left->expr_type &&
                            expr.left->left->expr_type->kind == TypeKind::Struct) {
                            vm_name = expr.left->left->expr_type->name + "." + method;
                        } else if (!symbols_.count(vm_name) && current_func_.find('.') != std::string::npos) {
                            // Relative namespace: inner.deep called from
                            // outer.mid → try each prefix of the caller's
                            // namespace chain.
                            const std::string& cfn = current_func_;
                            for (size_t pos = cfn.find('.'); pos != std::string::npos;
                                 pos = cfn.find('.', pos + 1)) {
                                std::string qualified = cfn.substr(0, pos + 1) + vm_name;
                                if (symbols_.count(qualified)) {
                                    vm_name = qualified;
                                    expr.left->left->literal = qualified.substr(0, pos);
                                    break;
                                }
                            }
                        }
                        // Semantic validated the method; emit unconditionally —
                        // pending_calls_ resolves forward references (methods
                        // are generated after main when declared later).
                        // Instance call? obj is a class-typed variable —
                        // its value (the instance address) becomes R0/self
                        // and args start at R1. Plain namespaced functions
                        // have no self: args start at R0.
                        const bool instance_call = expr.left->left->expr_type &&
                            expr.left->left->expr_type->kind == TypeKind::Struct;
                        {
                            std::vector<int> live_regs;
                            for (int reg = 8; reg < next_local_reg_; ++reg) {
                                if (valid_local_reg(reg)) {
                                    live_regs.push_back(reg);
                                }
                            }
                            for (int reg : live_regs) {
                                emit_opcode(OP_PUSH); emit_byte(static_cast<uint8_t>(reg));
                            }
                            if (instance_call) {
                                // R0 = the instance (obj evaluated first)
                                int self_reg = alloc_temp();
                                generate_expr(*expr.left->left, self_reg);
                                emit_opcode(OP_MOV); emit_byte(0); emit_byte(static_cast<uint8_t>(self_reg));
                            }
                            const uint8_t arg_base = instance_call ? 1 : 0;
                            for (size_t i = 0; i < expr.args.size(); i++) {
                                size_t slot = arg_base + i;
                                if (slot >= kMaxParamSlots) {
                                    break;  // SEM_PARAM_OVERFLOW reported in semantic analysis
                                }
                                int arg_reg = alloc_temp();
                                generate_expr(*expr.args[i], arg_reg);
                                int param_reg = param_slot_reg(slot);
                                if (arg_reg != param_reg) {
                                    emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(param_reg)); emit_byte(static_cast<uint8_t>(arg_reg));
                                }
                            }
                            auto it2 = symbols_.find(vm_name);
                            if (it2 != symbols_.end() && it2->second != 0) {
                                // Already generated (backward reference)
                                emit_opcode(OP_CALL);
                                emit_u32(it2->second);
                            } else {
                                // Forward reference — patched after all
                                // functions are generated.
                                uint32_t call_opcode_offset = static_cast<uint32_t>(code_.size());
                                emit_opcode(OP_CALL);
                                pending_calls_.emplace_back(call_opcode_offset, vm_name);
                                emit_u32(0);
                            }
                            for (auto rit = live_regs.rbegin(); rit != live_regs.rend(); ++rit) {
                                emit_opcode(OP_POP); emit_byte(static_cast<uint8_t>(*rit));
                            }
                            if (dest_reg != 0) {
                                emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(0);
                            }
                            break;
                        }

                        // Unknown namespace member: not declared via any
                        // include and not an intrinsic. Semantic analysis
                        // already reports it; emit no code here.
                        break;
                    }
                }
            }

            if (!func_name.empty()) {
                // Bare-name call inside a namespace: qualify with the
                // current function's namespace prefix (helper.secret()).
                if (!extern_ids_.count(func_name) && current_func_.find('.') != std::string::npos) {
                    std::string ns = current_func_.substr(0, current_func_.find('.') + 1);
                    if (symbols_.count(ns + func_name)) func_name = ns + func_name;
                }
                // Bare-name extern call (declared without a namespace)
                auto ext_it = extern_ids_.find(func_name);
                if (ext_it != extern_ids_.end()) {
                    std::vector<int> live_regs = collect_saved_regs();
                    for (int reg : live_regs) {
                        emit_opcode(OP_PUSH); emit_byte(static_cast<uint8_t>(reg));
                    }
                    std::vector<int> arg_regs;
                    for (size_t i = 0; i < expr.args.size() && i < 4; i++) {
                        int arg_reg = alloc_temp();
                        generate_expr(*expr.args[i], arg_reg);
                        arg_regs.push_back(arg_reg);
                    }
                    for (size_t i = 0; i < arg_regs.size(); i++) {
                        if (arg_regs[i] != static_cast<int>(i)) {
                            emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(i)); emit_byte(static_cast<uint8_t>(arg_regs[i]));
                        }
                    }
                    emit_load_imm(6, static_cast<uint32_t>(ext_it->second));
                    emit_opcode(0xCD); emit_byte(0x81);
                    for (auto rit = live_regs.rbegin(); rit != live_regs.rend(); ++rit) {
                        emit_opcode(OP_POP); emit_byte(static_cast<uint8_t>(*rit));
                    }
                    if (dest_reg != 0) {
                        emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(0);
                    }
                    break;
                }
                // The VM has a single flat register file — the callee WILL
                // clobber R8+ (its own locals and temps). Save every register
                // this function has used so far (locals + live temps) to the
                // VM stack across the call, skipping machine-state registers
                // (a saved temp landing in the RIP band is written back to PC
                // by the restore POPs).
                std::vector<int> live_regs;
                for (int reg = 8; reg < next_local_reg_; ++reg) {
                    if (valid_local_reg(reg)) {
                        live_regs.push_back(reg);
                    }
                }
                for (int reg : live_regs) {
                    emit_opcode(OP_PUSH); emit_byte(static_cast<uint8_t>(reg));
                }

                // Evaluate args into temp regs first (to avoid clobbering params)
                std::vector<int> arg_regs;
                for (size_t i = 0; i < expr.args.size() && i < kMaxParamSlots; i++) {
                    int arg_reg = alloc_temp();
                    generate_expr(*expr.args[i], arg_reg);
                    arg_regs.push_back(arg_reg);
                }
                // Copy temps to parameter registers (R0-R3, R6-R7; R4/R5
                // are SP/FP and must never receive arguments)
                for (size_t i = 0; i < arg_regs.size() && i < kMaxParamSlots; i++) {
                    int param_reg = param_slot_reg(i);
                    if (arg_regs[i] != param_reg) {
                        emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(param_reg)); emit_byte(static_cast<uint8_t>(arg_regs[i]));
                    }
                }
                // CALL to function label — func_name may have been
                // namespace-qualified above; do not clobber it with the raw
                // source name.
                auto it = symbols_.find(func_name);
                if (it != symbols_.end() && it->second != 0) {
                    // Already generated (backward reference) — direct address
                    emit_opcode(OP_CALL);
                    emit_u32(it->second);
                } else {
                    // Forward reference — emit placeholder, patch after all
                    // functions are generated (supports mutual recursion).
                    // Record the OPCODE offset — patch_jump expects it.
                    uint32_t call_opcode_offset = static_cast<uint32_t>(code_.size());
                    emit_opcode(OP_CALL);
                    pending_calls_.emplace_back(call_opcode_offset, func_name);
                    emit_u32(0);
                }

                // Restore the caller's live locals (reverse of push order).
                // Done BEFORE moving the result so a dest that is a local
                // gets overwritten with the result afterwards.
                for (auto rit = live_regs.rbegin(); rit != live_regs.rend(); ++rit) {
                    emit_opcode(OP_POP); emit_byte(static_cast<uint8_t>(*rit));
                }

                // Result is in R0 — move to dest_reg
                if (static_cast<int>(dest_reg) != 0) {
                    emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(0);
                }
            }
            break;
        }
        
        case DemiExpr::Kind::Member: {
            // p.x: load a 4-byte field from the struct at [base + offset].
            // Emitted as WIDE + LOADR (dword indirect load) on both targets.
            // Field offsets come from the struct's field list when known
            // (expr_type carries the struct name; the semantic pass binds
            // field order) — the x/y/z/w fallback matches the legacy demo
            // layout. A deref base (`(*p).x`) means the struct AT p: p
            // already holds the address, so use it directly instead of
            // loading the value it points at.
            int base_reg = alloc_temp();
            if (expr.left && expr.left->kind == DemiExpr::Kind::Unary &&
                expr.left->unary_op == UnaryOp::Deref && expr.left->operand) {
                generate_expr(*expr.left->operand, base_reg);
            } else {
                generate_expr(*expr.left, base_reg);
            }

            int offset = struct_field_offset(expr);
            if (offset > 0) {
                int offset_reg = alloc_temp();
                emit_load_imm(offset_reg, static_cast<uint32_t>(offset));
                emit_opcode(OP_ADD); emit_byte(static_cast<uint8_t>(base_reg)); emit_byte(static_cast<uint8_t>(offset_reg));
            }
            // WIDE + LOADR: dword load from computed address
            emit_opcode(OP_WIDE);
            emit_opcode(0x41); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(static_cast<uint8_t>(base_reg)); // LOADR
            break;
        }
        
        case DemiExpr::Kind::StructLiteral: {
            // Allocate the struct via SYS_ALLOC (200) — real bump-heap
            // memory, no collision with the string heap at 0xC0 (the old
            // hardcoded 0x80 base overlapped it). Fields stored with
            // WIDE + STORE (dword, item 6) at base + i*4.
            int size_reg = alloc_temp();
            emit_load_imm(size_reg, static_cast<uint32_t>(expr.fields.size() * 4 + 4));
            emit_load_imm(0, 200);                       // SYS_ALLOC
            emit_opcode(OP_MOV); emit_byte(3); emit_byte(static_cast<uint8_t>(size_reg)); // R3 = size
            emit_opcode(0xCD); emit_byte(0x80);          // INT 0x80 → R0 = base
            // Keep base in a dedicated temp for the field stores
            int base_reg = alloc_temp();
            emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(base_reg)); emit_byte(0);

            for (size_t i = 0; i < expr.fields.size(); i++) {
                int field_off = static_cast<int>(i * 4);
                int val_reg = alloc_temp();
                generate_expr(*expr.fields[i].second, val_reg);
                // addr_reg = base + field_off
                int addr_reg = alloc_temp();
                emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(addr_reg)); emit_byte(static_cast<uint8_t>(base_reg));
                if (field_off > 0) {
                    int off_reg = alloc_temp();
                    emit_load_imm(off_reg, static_cast<uint32_t>(field_off));
                    emit_opcode(OP_ADD); emit_byte(static_cast<uint8_t>(addr_reg)); emit_byte(static_cast<uint8_t>(off_reg));
                }
                // WIDE + STORER [addr], val — dword field store
                emit_opcode(OP_WIDE);
                emit_opcode(0x43); emit_byte(static_cast<uint8_t>(addr_reg)); emit_byte(static_cast<uint8_t>(val_reg)); // STORER
            }

            // The struct's base address is the result
            emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(static_cast<uint8_t>(base_reg));
            break;
        }
        
        case DemiExpr::Kind::Index: {
            // a[i] as an rvalue → array.get; for strings, plain byte load.
            // Args go through real temps (spill-safe across INT 0x80).
            int arr_reg = alloc_temp();
            int idx_reg = alloc_temp();
            generate_expr(*expr.left, arr_reg);
            generate_expr(*expr.right, idx_reg);
            if (is_string_expr(*expr.left)) {
                // string[i] → u8: LOADR (byte) at [arr + i]
                emit_opcode(OP_ADD); emit_byte(static_cast<uint8_t>(arr_reg)); emit_byte(static_cast<uint8_t>(idx_reg));
                emit_opcode(0x41); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(static_cast<uint8_t>(arr_reg));
            } else {
                emit_array_get(dest_reg, arr_reg, idx_reg);
            }
            break;
        }

        case DemiExpr::Kind::LiteralArray: {
            // `[a, b, c]` → array.new(n) + array.set for each element.
            // Bare `[]` → array.new(0): a valid handle that grows on the
            // first indexed write (array.set handles the grow).
            int size_reg = alloc_temp();
            emit_load_imm(size_reg, static_cast<uint32_t>(expr.args.size()));
            emit_array_new(dest_reg, size_reg);
            for (size_t i = 0; i < expr.args.size(); i++) {
                int elem_reg = alloc_temp();
                generate_expr(*expr.args[i], elem_reg);
                int idx_reg = alloc_temp();
                emit_load_imm(idx_reg, static_cast<uint32_t>(i));
                emit_array_set(dest_reg, idx_reg, elem_reg);
            }
            break;
        }

        default:
            emit_load_imm(dest_reg, 0);
            break;
    }
}

// === Array syscall helpers (SYS_ARRAY_* — native backend implements these too) ===

void IRGenerator::emit_array_new(int dest_reg, int size_reg) {
    if (size_reg != 3) {
        emit_opcode(OP_MOV); emit_byte(3); emit_byte(static_cast<uint8_t>(size_reg));
    }
    emit_load_imm(0, 208);                       // SYS_ARRAY_NEW — last, so no
    emit_opcode(0xCD); emit_byte(0x80);          // MOV evicts it before INT80
    if (dest_reg != 0) {
        emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(0);
    }
}

void IRGenerator::emit_array_get(int dest_reg, int arr_reg, int idx_reg) {
    if (arr_reg != 3) {
        emit_opcode(OP_MOV); emit_byte(3); emit_byte(static_cast<uint8_t>(arr_reg));
    }
    if (idx_reg != 1) {
        emit_opcode(OP_MOV); emit_byte(1); emit_byte(static_cast<uint8_t>(idx_reg));
    }
    emit_load_imm(0, 209);                       // SYS_ARRAY_GET
    emit_opcode(0xCD); emit_byte(0x80);          // INT 0x80
    if (dest_reg != 0) {
        emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(0);
    }
}

void IRGenerator::emit_array_set(int arr_reg, int idx_reg, int val_reg) {
    if (arr_reg != 3) {
        emit_opcode(OP_MOV); emit_byte(3); emit_byte(static_cast<uint8_t>(arr_reg));
    }
    if (idx_reg != 1) {
        emit_opcode(OP_MOV); emit_byte(1); emit_byte(static_cast<uint8_t>(idx_reg));
    }
    if (val_reg != 2) {
        emit_opcode(OP_MOV); emit_byte(2); emit_byte(static_cast<uint8_t>(val_reg));
    }
    emit_load_imm(0, 210);                       // SYS_ARRAY_SET
    emit_opcode(0xCD); emit_byte(0x80);          // INT 0x80
    // R0 = 0 on success, or the (possibly moved) array address when the
    // write triggered growth (see SYS_ARRAY_SET in cpu.cpp).
}

bool IRGenerator::is_string_expr(const DemiExpr& expr) const {
    return expr.kind == DemiExpr::Kind::LiteralString ||
           (expr.expr_type && expr.expr_type->kind == TypeKind::Slice &&
            expr.expr_type->name == "string");
}

} // namespace DemiLanguage
