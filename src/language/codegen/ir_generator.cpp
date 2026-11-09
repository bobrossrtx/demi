#include "ir_generator.hpp"
#include <algorithm>
#include <cstdlib>
#include <sstream>
#include <iostream>

namespace DemiLanguage {

// Demi VM opcodes (match opcodes.hpp)
enum : uint8_t {
    OP_NOP = 0x00,
    OP_LOAD_IMM = 0x01,
    OP_ADD = 0x02,
    OP_SUB = 0x03,
    OP_MOV = 0x04,
    OP_JMP = 0x05,
    OP_LOAD = 0x06,
    OP_STORE = 0x07,
    OP_PUSH = 0x08,
    OP_POP = 0x09,
    OP_CMP = 0x0A,
    OP_JZ = 0x0B,
    OP_JNZ = 0x0C,
    OP_JS = 0x0D,
    OP_JNS = 0x0E,
    OP_JC = 0x0F,
    OP_JNC = 0x22,
    OP_JG = 0x25,
    OP_JL = 0x26,
    OP_JGE = 0x27,
    OP_JLE = 0x28,
    OP_CALL = 0x1A,
    OP_RET = 0x1B,
    OP_MUL = 0x10,
    OP_DIV = 0x11,
    OP_MOD = 0x29,
    OP_INC = 0x12,
    OP_DEC = 0x13,
    OP_AND = 0x14,
    OP_OR = 0x15,
    OP_XOR = 0x16,
    OP_NOT = 0x17,
    OP_SHL = 0x18,
    OP_SHR = 0x19,
    OP_LEA_RODATA = 0xDE,  // native-only: reg ← &rodata[imm32]
    OP_WIDE = 0xDF,        // prefix: next LOAD/STORE/LOADR/STORER/SWAP is a dword access
    OP_HALT = 0xFF,
};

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
    if (next_local_reg_ == 16) {
        next_local_reg_ = 22;
    }
    if (next_local_reg_ == 31) {
        next_local_reg_ = 102;
    }
    if (next_local_reg_ > 133) {
        errors_.push_back("Too many simultaneous temporaries (register model limit)");
        return 0;
    }
    return next_local_reg_++;
}

int IRGenerator::alloc_local(const std::string& name) {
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

int IRGenerator::struct_field_offset(const DemiExpr& member) const {
    // member: `.field` applied to base. Resolve the base's struct type:
    // the semantic pass stamps expr_type on identifiers; fall back to the
    // legacy demo layout when the type is unknown.
    std::string struct_name;
    if (member.left && member.left->expr_type) {
        struct_name = member.left->expr_type->name;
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

CodegenResult IRGenerator::generate(const DemiModule& module) {
    code_.clear();
    symbols_.clear();
    pending_calls_.clear();
    var_regs_.clear();
    rodata_pool_.clear();
    string_pool_offsets_.clear();
    struct_fields_.clear();
    next_local_reg_ = 8;
    locals_watermark_ = 8;

    // Record struct layouts for Member read/write lowering (item 6):
    // field i of a struct sits at byte offset i*4.
    for (auto& st : module.structs) {
        std::vector<std::string> fields;
        for (auto& f : st->fields) fields.push_back(f.first);
        struct_fields_[st->name] = std::move(fields);
    }
    
    // Emit entry trampoline: CALL main, then HALT
    emit_opcode(OP_CALL);
    emit_u32(0); // placeholder — patched later
    emit_opcode(OP_HALT);
    
    // Pre-register all function names so calls resolve regardless of
    // definition order (main is usually first but calls later functions).
    for (auto& func : module.functions) {
        symbols_[func->name] = 0; // offset filled in by emit_label
    }

    // Generate all functions
    for (auto& func : module.functions) {
        generate_function(*func);
    }

    // Patch entry CALL to main
    uint32_t entry_call_offset = 0;  // CALL is at offset 0
    auto main_it = symbols_.find("main");
    if (main_it != symbols_.end()) {
        patch_jump(entry_call_offset, main_it->second);
    }

    // Patch forward-declared calls
    for (const auto& [offset, name] : pending_calls_) {
        auto it = symbols_.find(name);
        if (it != symbols_.end()) {
            patch_jump(offset, it->second);
        } else {
            errors_.push_back("Call to undefined function: " + name);
        }
    }
    
    CodegenResult result;
    result.bytecode = std::move(code_);
    result.entry_label = "main";
    result.symbol_offsets = std::move(symbols_);
    result.rodata = std::move(rodata_pool_);
    return result;
}

// === Function generation ===

void IRGenerator::generate_function(const DemiFunction& func) {
    current_func_ = func.name;
    func_start_offset_ = static_cast<uint32_t>(code_.size());
    emit_label(func.name);
    var_regs_.clear();
    var_boxes_.clear();
    next_local_reg_ = 8;
    locals_watermark_ = 8;
    
    // Map parameters to local registers (not R0-R7, which are used for returns/temps)
    // Prologue: PUSH R5, MOV R5, R4, then save params to locals
    emit_opcode(OP_PUSH); emit_byte(5);
    emit_opcode(OP_MOV); emit_byte(5); emit_byte(4);
    
    for (size_t i = 0; i < func.params.size() && i < 8; i++) {
        int local_reg = alloc_temp();
        var_regs_[func.params[i].first] = local_reg;
        // MOV local_reg, R(i) — save param from call reg to local
        emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(local_reg)); emit_byte(static_cast<uint8_t>(i));
    }
    
    // Generate body
    generate_block(func.body);

    // Function epilogue: POP R5, RET
    emit_opcode(OP_POP); emit_byte(5);
    emit_opcode(OP_RET);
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

    // Coalesce runs of console.print_i32(<int literal>) statements into a
    // single OUTSTR of the composed bytes: one write() syscall per run
    // instead of one per character. Only adjacent statements with nothing
    // between them are merged (a non-literal or other statement flushes).
    if (stmt.kind == StmtKind::Expr && stmt.return_expr &&
        stmt.return_expr->kind == DemiExpr::Kind::Call &&
        stmt.return_expr->left && stmt.return_expr->left->kind == DemiExpr::Kind::Member &&
        stmt.return_expr->left->left &&
        stmt.return_expr->left->left->kind == DemiExpr::Kind::Identifier &&
        stmt.return_expr->left->left->literal == "console" &&
        stmt.return_expr->left->literal == "print_i32" &&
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
                next->return_expr->left->left->literal != "console" ||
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
        case StmtKind::Let: {
            if (getenv("DASM_TRACE")) fprintf(stderr, "[let] %s\n", stmt.var_name.c_str());
            int reg = alloc_local(stmt.var_name);
            if (stmt.var_init) {
                generate_expr(*stmt.var_init, reg);
            } else {
                emit_load_imm(reg, 0);
            }
            break;
        }
        case StmtKind::Return: {
            if (stmt.return_expr) {
                generate_expr(*stmt.return_expr, 0); // return value in R0
            }
            // Epilogue: POP R5, RET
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
                        int var_reg = get_var_reg(stmt.assign_target->left->literal);
                        if (var_reg > 0) {
                            // if (R0 > 0) var = R0
                            int zero_reg = alloc_temp();
                            emit_load_imm(zero_reg, 0);
                            emit_opcode(OP_CMP); emit_byte(0); emit_byte(static_cast<uint8_t>(zero_reg));
                            uint32_t jle_off = static_cast<uint32_t>(code_.size());
                            emit_opcode(OP_JLE); emit_u32(0);
                            emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(var_reg)); emit_byte(0);
                            patch_jump(jle_off, static_cast<uint32_t>(code_.size()));
                        }
                    }
                    break;
                }
                // p.f = v — dword field store via WIDE + STORER (item 6).
                // This path was previously MISSING: Member assignment
                // targets fell through to get_var_reg("p.f") = -1 and the
                // write was silently dropped (field reads returned stale
                // values on both VM and native).
                if (stmt.assign_target->kind == DemiExpr::Kind::Member &&
                    stmt.assign_target->left) {
                    int base_reg = alloc_temp();
                    generate_expr(*stmt.assign_target->left, base_reg);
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
                int reg = get_var_reg(stmt.assign_target->literal);
                if (reg >= 0) {
                    int val_reg = alloc_temp();
                    generate_expr(*stmt.assign_value, val_reg);
                    emit_var_store(stmt.assign_target->literal, val_reg);
                }
            }
            break;
        }
        case StmtKind::If: {
            // condition → CMP with 0, JZ to else/end
            if (stmt.for_cond) {
                int cond_reg = alloc_temp();
                generate_expr(*stmt.for_cond, cond_reg);
                int zero_reg = alloc_temp();
                emit_load_imm(zero_reg, 0);
                emit_opcode(OP_CMP); emit_byte(static_cast<uint8_t>(cond_reg)); emit_byte(static_cast<uint8_t>(zero_reg));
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
                int cond_reg = alloc_temp();
                generate_expr(*stmt.for_cond, cond_reg);
                int zero_reg = alloc_temp();
                emit_load_imm(zero_reg, 0);
                emit_opcode(OP_CMP); emit_byte(static_cast<uint8_t>(cond_reg)); emit_byte(static_cast<uint8_t>(zero_reg));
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
                int cond_reg = alloc_temp();
                generate_expr(*stmt.for_cond, cond_reg);
                int zero_reg = alloc_temp();
                emit_load_imm(zero_reg, 0);
                emit_opcode(OP_CMP); emit_byte(static_cast<uint8_t>(cond_reg)); emit_byte(static_cast<uint8_t>(zero_reg));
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
    int floor_reg = stmt_start_reg > locals_watermark_ ? stmt_start_reg : locals_watermark_;
    if (next_local_reg_ > floor_reg + 1) {
        next_local_reg_ = floor_reg + 1;
    }
}

void IRGenerator::generate_expr(const DemiExpr& expr, int dest_reg) {
    switch (expr.kind) {
        case DemiExpr::Kind::LiteralString: {
            // NATIVE target: strings live in the .rodata blob appended after
            // the compiled image — LEA_RODATA resolves to its real address.
            // Pool layout: length-prefixed, NUL-terminated.
            // VM target: no rodata section — keep the byte-store lowering.
            if (native_target_) {
                auto it = string_pool_offsets_.find(expr.literal);
                uint32_t offset;
                if (it != string_pool_offsets_.end()) {
                    offset = it->second;
                } else {
                    // Pool entry: NUL-terminated data. The offset map points
                    // at the DATA (not a length prefix) so LEA_RODATA targets
                    // are directly OUTSTR-compatible.
                    offset = static_cast<uint32_t>(rodata_pool_.size());
                    for (char c : expr.literal) rodata_pool_.push_back(static_cast<uint8_t>(c));
                    rodata_pool_.push_back(0);
                    string_pool_offsets_[expr.literal] = offset;
                }
                emit_opcode(OP_LEA_RODATA);
                emit_byte(static_cast<uint8_t>(dest_reg));
                emit_u32(offset);
                break;
            }
            // VM lowering: write bytes into VM memory via STORE instructions.
            // Heap-based allocation so strings don't overlap.
            int addr = string_heap_;
            int len = static_cast<int>(expr.literal.size());

            for (int i = 0; i < len; i++) {
                int char_reg = alloc_temp();
                emit_load_imm(char_reg, static_cast<uint8_t>(expr.literal[i]));
                uint32_t a = static_cast<uint32_t>(addr + i);
                emit_opcode(0x07); emit_byte(static_cast<uint8_t>(char_reg));
                emit_byte(a & 0xFF); emit_byte((a>>8)&0xFF); emit_byte((a>>16)&0xFF); emit_byte((a>>24)&0xFF);
            }
            // Null terminator
            int nul_reg = alloc_temp();
            emit_load_imm(nul_reg, 0);
            uint32_t null_addr = static_cast<uint32_t>(addr + len);
            emit_opcode(0x07); emit_byte(static_cast<uint8_t>(nul_reg));
            emit_byte(null_addr & 0xFF); emit_byte((null_addr>>8)&0xFF); emit_byte((null_addr>>16)&0xFF); emit_byte((null_addr>>24)&0xFF);

            emit_load_imm(dest_reg, static_cast<uint32_t>(addr));
            string_heap_ += len + 1;
            break;
        }
        case DemiExpr::Kind::LiteralInt:
            emit_load_imm(dest_reg, static_cast<uint32_t>(expr.int_value));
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
                // &x → the address of x. Item 8: scalars are BOXED on first
                // address-take — SYS_ALLOC(8) allocates a cell, the value
                // moves into it, and the variable's home is rewritten to
                // the cell (var_boxes_[name] = true). Every later read or
                // write of the variable goes through the cell, so `*p = v`
                // and plain `x = v` observe each other. Objects that
                // already live at VM addresses (arrays, alloc results,
                // structs) are passed through unboxed.
                if (expr.operand && expr.operand->kind == DemiExpr::Kind::Identifier) {
                    const std::string& name = expr.operand->literal;
                    int src = get_var_reg(name);
                    if (src >= 0) {
                        if (var_boxes_.count(name)) {
                            // Already boxed — the variable's register holds
                            // the cell address; that IS the pointer.
                            emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(static_cast<uint8_t>(src));
                        } else {
                            // Box it: cell = SYS_ALLOC(8); [cell] = value
                            int size_reg = alloc_temp();
                            emit_load_imm(size_reg, 8);
                            emit_load_imm(0, 200);                       // SYS_ALLOC
                            emit_opcode(OP_MOV); emit_byte(3); emit_byte(static_cast<uint8_t>(size_reg));
                            emit_opcode(0xCD); emit_byte(0x80);          // R0 = cell
                            // Store the current value into the cell:
                            // WIDE + STORER [cell], value (dword store)
                            int val_reg = alloc_temp();
                            emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(val_reg)); emit_byte(static_cast<uint8_t>(src));
                            emit_opcode(OP_WIDE);
                            emit_opcode(0x43); emit_byte(0); emit_byte(static_cast<uint8_t>(val_reg)); // STORER R0(cell), val
                            // Rewrite the variable's home to the cell
                            emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(src)); emit_byte(0);
                            var_boxes_.insert(name);
                            emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(static_cast<uint8_t>(src));
                        }
                    } else {
                        emit_load_imm(dest_reg, 0);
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
            // Evaluate left into temp (not dest_reg — CALL clobbers R0)
            int left_reg = alloc_temp();
            generate_expr(*expr.left, left_reg);
            // Evaluate right into temp reg
            int right_reg = alloc_temp();
            generate_expr(*expr.right, right_reg);
            
            // Emit binary op into left_reg, then copy to dest_reg
            uint8_t op = OP_ADD;
            switch (expr.bin_op) {
                case BinaryOp::Add: op = OP_ADD; break;
                case BinaryOp::Sub: op = OP_SUB; break;
                case BinaryOp::Mul: op = OP_MUL; break;
                case BinaryOp::Div: op = OP_DIV; break;
                case BinaryOp::Eq: case BinaryOp::Ne:
                case BinaryOp::Lt: case BinaryOp::Gt:
                case BinaryOp::Le: case BinaryOp::Ge: {
                    // CMP sets flags, then conditional jump
                    emit_opcode(OP_CMP); emit_byte(static_cast<uint8_t>(left_reg)); emit_byte(static_cast<uint8_t>(right_reg));
                    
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
                case BinaryOp::And: case BinaryOp::Or: op = OP_AND; break; // simplified
                case BinaryOp::BitAnd: op = OP_AND; break;
                case BinaryOp::BitOr: op = OP_OR; break;
                case BinaryOp::BitXor: op = OP_XOR; break;
                case BinaryOp::Shl: op = OP_SHL; break;
                case BinaryOp::Shr: op = OP_SHR; break;
                case BinaryOp::Mod: op = OP_MOD; break;
            }
            emit_opcode(op); emit_byte(static_cast<uint8_t>(left_reg)); emit_byte(static_cast<uint8_t>(right_reg));
            // Copy result to destination
            if (left_reg != dest_reg) {
                emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(static_cast<uint8_t>(left_reg));
            }
            break;
        }
        
        case DemiExpr::Kind::Call: {
            // Handle direct function calls and method calls
            std::string func_name;
            if (expr.left) {
                if (expr.left->kind == DemiExpr::Kind::Identifier) {
                    func_name = expr.left->literal;
                } else if (expr.left->kind == DemiExpr::Kind::Member) {
                    // Method call like console.println — map to builtins
                    if (expr.left->left && expr.left->left->kind == DemiExpr::Kind::Identifier) {
                        std::string obj = expr.left->left->literal;
                        std::string method = expr.left->literal;
                        if (obj == "console" && method == "println") {
                            // print string arg + newline
                            if (!expr.args.empty()) {
                                generate_expr(*expr.args[0], 0); // arg into R0
                            }
                            emit_opcode(0x39); emit_byte(0); emit_byte(1); // OUTSTR R0, port 1
                            // newline
                            int nl_reg = alloc_temp();
                            emit_load_imm(nl_reg, '\n');
                            emit_opcode(0x31); emit_byte(static_cast<uint8_t>(nl_reg)); emit_u32(1); // OUT R_nl, 1
                            emit_load_imm(dest_reg, 0);
                            break;
                        }
                        if (obj == "console" && method == "print") {
                            if (!expr.args.empty()) {
                                // String arg: generate code to get string address in R0
                                // For string literals, store string data inline and return address
                                int str_reg = alloc_temp();
                                generate_expr(*expr.args[0], str_reg);
                                emit_opcode(OP_MOV); emit_byte(0); emit_byte(static_cast<uint8_t>(str_reg));
                            }
                            emit_opcode(0x39); emit_byte(0); emit_byte(1); // OUTSTR R0, port 1
                            emit_load_imm(dest_reg, 0);
                            break;
                        }
                        if (obj == "console" && method == "print_i32") {
                            if (!expr.args.empty()) {
                                if (expr.args[0]->kind == DemiExpr::Kind::Identifier) {
                                    int var_reg = get_var_reg(expr.args[0]->literal);
                                    if (var_reg >= 0) {
                                        emit_opcode(0x31); emit_byte(static_cast<uint8_t>(var_reg)); emit_byte(1);
                                    } else {
                                        generate_expr(*expr.args[0], 0);
                                        emit_opcode(0x31); emit_byte(0); emit_byte(1);
                                    }
                                } else {
                                    generate_expr(*expr.args[0], 0);
                                    emit_opcode(0x31); emit_byte(0); emit_byte(1);
                                }
                            } else {
                                emit_opcode(0x31); emit_byte(0); emit_byte(1);
                            }
                            emit_load_imm(dest_reg, 0);
                            break;
                        }
                        if (obj == "console" && method == "print_hex") {
                            // Print 32-bit integer as 8 hex digits
                            // SHR uses 8-bit immediate shift (not register), so hardcode each shift
                            if (!expr.args.empty()) {
                                int val_reg = alloc_temp();
                                generate_expr(*expr.args[0], val_reg);
                                int nibble_reg = alloc_temp();
                                int mask10_reg = alloc_temp();
                                int ascA_reg = alloc_temp();
                                int asc0_reg = alloc_temp();
                                int result_reg = alloc_temp();
                                emit_load_imm(mask10_reg, 10);
                                emit_load_imm(ascA_reg, 'A');
                                emit_load_imm(asc0_reg, '0');
                                int shifts[] = {28, 24, 20, 16, 12, 8, 4, 0};
                                for (int shift : shifts) {
                                    // Copy val to nibble_reg
                                    emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(nibble_reg)); emit_byte(static_cast<uint8_t>(val_reg));
                                    // SHR nibble, shift (immediate 8-bit)
                                    emit_opcode(OP_SHR); emit_byte(static_cast<uint8_t>(nibble_reg)); emit_byte(static_cast<uint8_t>(shift));
                                    // AND nibble, 0xF
                                    emit_load_imm(result_reg, 0xF);
                                    emit_opcode(OP_AND); emit_byte(static_cast<uint8_t>(nibble_reg)); emit_byte(static_cast<uint8_t>(result_reg));
                                    // Convert to ASCII
                                    emit_opcode(OP_CMP); emit_byte(static_cast<uint8_t>(nibble_reg)); emit_byte(static_cast<uint8_t>(mask10_reg));
                                    uint32_t jl_off = static_cast<uint32_t>(code_.size());
                                    emit_opcode(OP_JL); emit_u32(0);
                                    // nibble >= 10
                                    emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(result_reg)); emit_byte(static_cast<uint8_t>(nibble_reg));
                                    emit_opcode(OP_SUB); emit_byte(static_cast<uint8_t>(result_reg)); emit_byte(static_cast<uint8_t>(mask10_reg));
                                    emit_opcode(OP_ADD); emit_byte(static_cast<uint8_t>(result_reg)); emit_byte(static_cast<uint8_t>(ascA_reg));
                                    uint32_t jmp_off = static_cast<uint32_t>(code_.size());
                                    emit_opcode(OP_JMP); emit_u32(0);
                                    // nibble < 10
                                    uint32_t lt10_target = static_cast<uint32_t>(code_.size());
                                    patch_jump(jl_off, lt10_target);
                                    emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(result_reg)); emit_byte(static_cast<uint8_t>(nibble_reg));
                                    emit_opcode(OP_ADD); emit_byte(static_cast<uint8_t>(result_reg)); emit_byte(static_cast<uint8_t>(asc0_reg));
                                    uint32_t done_target = static_cast<uint32_t>(code_.size());
                                    patch_jump(jmp_off, done_target);
                                    // OUT result, 1
                                    emit_opcode(0x31); emit_byte(static_cast<uint8_t>(result_reg)); emit_byte(1);
                                }
                            }
                            emit_load_imm(dest_reg, 0);
                            break;
                        }
                        if (obj == "math" && method == "abs") {
                            int val_reg = alloc_temp();
                            generate_expr(*expr.args[0], val_reg);
                            // if val >= 0, skip; else val = 0 - val (SUB from zero)
                            int zero_reg = alloc_temp();
                            emit_load_imm(zero_reg, 0);
                            emit_opcode(OP_CMP); emit_byte(static_cast<uint8_t>(val_reg)); emit_byte(static_cast<uint8_t>(zero_reg));
                            uint32_t jge_off = static_cast<uint32_t>(code_.size());
                            emit_opcode(OP_JGE); emit_u32(0);
                            // negate: result = 0 - val  (load 0 into temp, SUB val from it)
                            int tmp_reg = alloc_temp();
                            emit_load_imm(tmp_reg, 0);
                            emit_opcode(OP_SUB); emit_byte(static_cast<uint8_t>(tmp_reg)); emit_byte(static_cast<uint8_t>(val_reg));
                            emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(val_reg)); emit_byte(static_cast<uint8_t>(tmp_reg));
                            uint32_t skip_off = static_cast<uint32_t>(code_.size());
                            patch_jump(jge_off, skip_off);
                            emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(static_cast<uint8_t>(val_reg));
                            break;
                        }
                        if (obj == "math" && method == "min") {
                            int a_reg = alloc_temp();
                            int b_reg = alloc_temp();
                            generate_expr(*expr.args[0], a_reg);
                            generate_expr(*expr.args[1], b_reg);
                            emit_opcode(OP_CMP); emit_byte(static_cast<uint8_t>(a_reg)); emit_byte(static_cast<uint8_t>(b_reg));
                            uint32_t jle_off = static_cast<uint32_t>(code_.size());
                            emit_opcode(OP_JLE); emit_u32(0);
                            emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(a_reg)); emit_byte(static_cast<uint8_t>(b_reg));
                            uint32_t min_skip = static_cast<uint32_t>(code_.size());
                            patch_jump(jle_off, min_skip);
                            emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(static_cast<uint8_t>(a_reg));
                            break;
                        }
                        if (obj == "math" && method == "max") {
                            int a_reg = alloc_temp();
                            int b_reg = alloc_temp();
                            generate_expr(*expr.args[0], a_reg);
                            generate_expr(*expr.args[1], b_reg);
                            emit_opcode(OP_CMP); emit_byte(static_cast<uint8_t>(a_reg)); emit_byte(static_cast<uint8_t>(b_reg));
                            uint32_t jge_off = static_cast<uint32_t>(code_.size());
                            emit_opcode(OP_JGE); emit_u32(0);
                            emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(a_reg)); emit_byte(static_cast<uint8_t>(b_reg));
                            uint32_t max_skip = static_cast<uint32_t>(code_.size());
                            patch_jump(jge_off, max_skip);
                            emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(static_cast<uint8_t>(a_reg));
                            break;
                        }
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
                        if (obj == "math" && method == "clamp") {
                            // math.clamp(x, lo, hi) = min(max(x, lo), hi)
                            if (expr.args.size() >= 3) {
                                int x_reg = alloc_temp();
                                int lo_reg = alloc_temp();
                                int hi_reg = alloc_temp();
                                generate_expr(*expr.args[0], x_reg);
                                generate_expr(*expr.args[1], lo_reg);
                                generate_expr(*expr.args[2], hi_reg);
                                // x = max(x, lo)
                                emit_opcode(OP_CMP); emit_byte(static_cast<uint8_t>(x_reg)); emit_byte(static_cast<uint8_t>(lo_reg));
                                uint32_t jge1 = static_cast<uint32_t>(code_.size());
                                emit_opcode(OP_JGE); emit_u32(0);
                                emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(x_reg)); emit_byte(static_cast<uint8_t>(lo_reg));
                                uint32_t s1 = static_cast<uint32_t>(code_.size());
                                patch_jump(jge1, s1);
                                // x = min(x, hi)
                                emit_opcode(OP_CMP); emit_byte(static_cast<uint8_t>(x_reg)); emit_byte(static_cast<uint8_t>(hi_reg));
                                uint32_t jle1 = static_cast<uint32_t>(code_.size());
                                emit_opcode(OP_JLE); emit_u32(0);
                                emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(x_reg)); emit_byte(static_cast<uint8_t>(hi_reg));
                                uint32_t s2 = static_cast<uint32_t>(code_.size());
                                patch_jump(jle1, s2);
                                emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(static_cast<uint8_t>(x_reg));
                            }
                            break;
                        }
                        if (obj == "math" && method == "sqrt_f") {
                            // math.sqrt_f(x) — SYS_SQRT_F(215)
                            if (!expr.args.empty()) {
                                int v_reg = alloc_temp();
                                generate_expr(*expr.args[0], v_reg);
                                emit_load_imm(0, 215);
                                emit_opcode(OP_MOV); emit_byte(3); emit_byte(static_cast<uint8_t>(v_reg));
                                emit_opcode(0xCD); emit_byte(0x80);
                                if (dest_reg != 0) emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(0);
                            }
                            break;
                        }
                        if (obj == "mem" && method == "copy") {
                            // mem.copy(dst, src, n): SYS_MEMCPY(204)
                            if (expr.args.size() >= 3) {
                                int dst_reg = alloc_temp(), src_reg = alloc_temp(), n_reg = alloc_temp();
                                generate_expr(*expr.args[0], dst_reg);
                                generate_expr(*expr.args[1], src_reg);
                                generate_expr(*expr.args[2], n_reg);
                                emit_load_imm(0, 204);
                                emit_opcode(OP_MOV); emit_byte(3); emit_byte(static_cast<uint8_t>(dst_reg));
                                emit_opcode(OP_MOV); emit_byte(1); emit_byte(static_cast<uint8_t>(src_reg));
                                emit_opcode(OP_MOV); emit_byte(2); emit_byte(static_cast<uint8_t>(n_reg));
                                emit_opcode(0xCD); emit_byte(0x80);
                                if (dest_reg != 0) emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(0);
                            }
                            break;
                        }
                        if (obj == "mem" && method == "zero") {
                            // mem.zero(addr, n): SYS_MEMSET(205) with val=0
                            if (expr.args.size() >= 2) {
                                int addr_reg = alloc_temp(), n_reg = alloc_temp();
                                generate_expr(*expr.args[0], addr_reg);
                                generate_expr(*expr.args[1], n_reg);
                                emit_load_imm(0, 205);
                                emit_opcode(OP_MOV); emit_byte(3); emit_byte(static_cast<uint8_t>(addr_reg));
                                emit_load_imm(1, 0);
                                emit_opcode(OP_MOV); emit_byte(2); emit_byte(static_cast<uint8_t>(n_reg));
                                emit_opcode(0xCD); emit_byte(0x80);
                                if (dest_reg != 0) emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(0);
                            }
                            break;
                        }
                        if (obj == "str" && method == "len") {
                            // str.len(addr): SYS_STRLEN(206)
                            if (!expr.args.empty()) {
                                int addr_reg = alloc_temp();
                                generate_expr(*expr.args[0], addr_reg);
                                emit_load_imm(0, 206);
                                emit_opcode(OP_MOV); emit_byte(3); emit_byte(static_cast<uint8_t>(addr_reg));
                                emit_opcode(0xCD); emit_byte(0x80);
                                if (dest_reg != 0) emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(0);
                            }
                            break;
                        }
                        if (obj == "console" && method == "print_int") {
                            // console.print_int(n) — SYS_PRINT_INT(207) via INT 0x80
                            if (!expr.args.empty()) {
                                int val_reg = alloc_temp();
                                generate_expr(*expr.args[0], val_reg);
                                emit_load_imm(0, 207);
                                emit_opcode(OP_MOV); emit_byte(3); emit_byte(static_cast<uint8_t>(val_reg));
                                emit_opcode(0xCD); emit_byte(0x80);
                            }
                            emit_load_imm(dest_reg, 0);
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
                            if (dest_reg != 0) emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(0);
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
                                if (dest_reg != 0) emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(0);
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
                                if (dest_reg != 0) emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(0);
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
                                if (dest_reg != 0) emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(0);
                            }
                            break;
                        }
                        if (obj == "file" && method == "open") {
                            // file.open(path_addr, flags) — SYS_FILE_OPEN(211)
                            if (expr.args.size() >= 2) {
                                int p_reg = alloc_temp(), f_reg = alloc_temp();
                                generate_expr(*expr.args[0], p_reg);
                                generate_expr(*expr.args[1], f_reg);
                                emit_load_imm(0, 211);
                                emit_opcode(OP_MOV); emit_byte(3); emit_byte(static_cast<uint8_t>(p_reg));
                                emit_opcode(OP_MOV); emit_byte(1); emit_byte(static_cast<uint8_t>(f_reg));
                                emit_opcode(0xCD); emit_byte(0x80);
                                if (dest_reg != 0) emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(0);
                            }
                            break;
                        }
                        if (obj == "file" && method == "read") {
                            // file.read(fd, buf, n) — SYS_FILE_READ(212)
                            if (expr.args.size() >= 3) {
                                int f_reg = alloc_temp(), b_reg = alloc_temp(), n_reg = alloc_temp();
                                generate_expr(*expr.args[0], f_reg);
                                generate_expr(*expr.args[1], b_reg);
                                generate_expr(*expr.args[2], n_reg);
                                emit_load_imm(0, 212);
                                emit_opcode(OP_MOV); emit_byte(3); emit_byte(static_cast<uint8_t>(f_reg));
                                emit_opcode(OP_MOV); emit_byte(1); emit_byte(static_cast<uint8_t>(b_reg));
                                emit_opcode(OP_MOV); emit_byte(2); emit_byte(static_cast<uint8_t>(n_reg));
                                emit_opcode(0xCD); emit_byte(0x80);
                                if (dest_reg != 0) emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(0);
                            }
                            break;
                        }
                        if (obj == "file" && method == "write") {
                            // file.write(fd, buf, n) — SYS_FILE_WRITE(213)
                            if (expr.args.size() >= 3) {
                                int f_reg = alloc_temp(), b_reg = alloc_temp(), n_reg = alloc_temp();
                                generate_expr(*expr.args[0], f_reg);
                                generate_expr(*expr.args[1], b_reg);
                                generate_expr(*expr.args[2], n_reg);
                                emit_load_imm(0, 213);
                                emit_opcode(OP_MOV); emit_byte(3); emit_byte(static_cast<uint8_t>(f_reg));
                                emit_opcode(OP_MOV); emit_byte(1); emit_byte(static_cast<uint8_t>(b_reg));
                                emit_opcode(OP_MOV); emit_byte(2); emit_byte(static_cast<uint8_t>(n_reg));
                                emit_opcode(0xCD); emit_byte(0x80);
                                if (dest_reg != 0) emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(dest_reg)); emit_byte(0);
                            }
                            break;
                        }
                        if (obj == "file" && method == "close") {
                            if (!expr.args.empty()) {
                                int f_reg = alloc_temp();
                                generate_expr(*expr.args[0], f_reg);
                                emit_load_imm(0, 214);
                                emit_opcode(OP_MOV); emit_byte(3); emit_byte(static_cast<uint8_t>(f_reg));
                                emit_opcode(0xCD); emit_byte(0x80);
                            }
                            break;
                        }
                    }
                    emit_load_imm(dest_reg, 0);
                    break;
                }
            }
            
            if (!func_name.empty()) {
                // The VM has a single flat register file — the callee WILL
                // clobber R8+ (its own locals and temps). Save every register
                // this function has used so far (locals + live temps) to the
                // VM stack across the call.
                std::vector<int> live_regs;
                for (int reg = 8; reg < next_local_reg_; ++reg) {
                    live_regs.push_back(reg);
                }
                for (int reg : live_regs) {
                    emit_opcode(OP_PUSH); emit_byte(static_cast<uint8_t>(reg));
                }

                // Evaluate args into temp regs first (to avoid clobbering params)
                std::vector<int> arg_regs;
                for (size_t i = 0; i < expr.args.size() && i < 8; i++) {
                    int arg_reg = alloc_temp();
                    generate_expr(*expr.args[i], arg_reg);
                    arg_regs.push_back(arg_reg);
                }
                // Copy temps to parameter registers R0-R7
                for (size_t i = 0; i < arg_regs.size(); i++) {
                    if (arg_regs[i] != static_cast<int>(i)) {
                        emit_opcode(OP_MOV); emit_byte(static_cast<uint8_t>(i)); emit_byte(static_cast<uint8_t>(arg_regs[i]));
                    }
                }
                // CALL to function label
                func_name = expr.left->literal;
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
            // layout.
            int base_reg = alloc_temp();
            generate_expr(*expr.left, base_reg);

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
