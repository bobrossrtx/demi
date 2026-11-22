#include "semantic.hpp"
#include <sstream>

namespace DemiLanguage {

// === SymbolTable ===

void SymbolTable::push_scope() {
    scopes_.push_back({});
}

void SymbolTable::pop_scope() {
    if (scopes_.size() > 1) scopes_.pop_back();
}

bool SymbolTable::declare(const std::string& name, Symbol sym) {
    if (exists_in_current_scope(name)) return false;
    sym.name = name;
    scopes_.back()[name] = std::move(sym);
    return true;
}

Symbol* SymbolTable::lookup(const std::string& name) {
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
        auto found = it->find(name);
        if (found != it->end()) return &found->second;
    }
    return nullptr;
}

bool SymbolTable::exists(const std::string& name) const {
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
        if (it->find(name) != it->end()) return true;
    }
    return false;
}

bool SymbolTable::exists_in_current_scope(const std::string& name) const {
    return scopes_.back().find(name) != scopes_.back().end();
}

Symbol* SymbolTable::lookup_module_level(const std::string& name) {
    if (!scopes_.empty()) {
        auto found = scopes_[0].find(name);
        if (found != scopes_[0].end()) return &found->second;
    }
    return nullptr;
}

// === Builtins ===

void populate_builtins(SymbolTable& symbols) {
    // Primitive types as "functions" for type resolution
    auto declare_type = [&](const std::string& name, TypeKind kind) {
        Symbol s;
        s.kind = SymbolKind::Struct; // types are struct-like
        s.name = name;
        s.type = std::make_unique<DemiType>(kind, name);
        symbols.declare(name, std::move(s));
    };
    
    declare_type("i8",   TypeKind::Primitive);
    declare_type("i16",  TypeKind::Primitive);
    declare_type("i32",  TypeKind::Primitive);
    declare_type("i64",  TypeKind::Primitive);
    declare_type("u8",   TypeKind::Primitive);
    declare_type("u16",  TypeKind::Primitive);
    declare_type("u32",  TypeKind::Primitive);
    declare_type("u64",  TypeKind::Primitive);
    declare_type("f32",  TypeKind::Primitive);
    declare_type("f64",  TypeKind::Primitive);
    declare_type("bool", TypeKind::Primitive);
    declare_type("void", TypeKind::Void);
    declare_type("string", TypeKind::Slice);
}

// === SemanticAnalyzer ===

SemanticAnalyzer::SemanticAnalyzer() {
    populate_builtins(symbols_);
}

bool SemanticAnalyzer::analyze(DemiModule& module) {
    module_ = &module;
    errors_.clear();
    
    declare_module_symbols(module);
    
    for (auto& func : module.functions) {
        analyze_function(*func);
    }
    
    return !has_errors();
}

void SemanticAnalyzer::error(size_t line, size_t col, const std::string& msg) {
    // Message text stays position-free; the engine renders file:line:col
    // from the structured fields (unknown positions stay silent).
    errors_.push_back({msg, line, col});
}

// === Module-level declarations ===

void SemanticAnalyzer::declare_module_symbols(DemiModule& mod) {
    // Compiler-intrinsic namespaces (sys, array): backed by VM syscalls and
    // the for-in machinery, always available without an include. Their
    // signatures mirror stdlib's sys.demh / array.demh declarations.
    static const std::vector<std::pair<std::string, std::pair<std::vector<std::string>, std::string>>> intrinsics = {
        {"sys.alloc", {{"bytes"}, "i32"}},
        {"sys.time_ms", {{}, "i32"}},
        {"sys.random", {{}, "i32"}},
        {"sys.exit", {{"code"}, "void"}},
        {"array.new", {{"size"}, "i32"}},
        {"array.get", {{"arr", "i"}, "i32"}},
        {"array.set", {{"arr", "i", "val"}, "void"}},
        {"array.len", {{"arr"}, "i32"}},
    };
    for (const auto& [name, sig] : intrinsics) {
        Symbol s;
        s.kind = SymbolKind::Function;
        s.name = name;
        for (const auto& p : sig.first) {
            s.params.emplace_back(p, std::make_unique<DemiType>(TypeKind::Primitive, "i32"));
        }
        s.return_type = std::make_unique<DemiType>(TypeKind::Primitive, sig.second);
        symbols_.declare(name, std::move(s));
    }

    // Declare structs
    for (auto& st : mod.structs) {
        Symbol s;
        s.kind = SymbolKind::Struct;
        s.name = st->name;
        s.is_public = st->is_public;
        s.type = std::make_unique<DemiType>(TypeKind::Struct, st->name);
        if (!symbols_.declare(st->name, std::move(s))) {
            error(st->line, st->column, "Duplicate struct: " + st->name);
        }
    }
    
    // Declare enums
    for (auto& en : mod.enums) {
        Symbol s;
        s.kind = SymbolKind::Enum;
        s.name = en->name;
        s.is_public = en->is_public;
        symbols_.declare(en->name, std::move(s));
    }
    
    // Declare extern functions from .demh includes — keyed by their dotted
    // namespace path so `console.print(...)` resolves like a normal call.
    for (auto& ext : mod.extern_functions) {
        Symbol s;
        s.kind = SymbolKind::Function;
        s.name = ext->name;
        s.is_public = false;
        for (auto& p : ext->params) {
            s.params.emplace_back(p.first, std::make_unique<DemiType>(*p.second));
        }
        s.return_type = std::make_unique<DemiType>(*ext->return_type);
        if (!symbols_.declare(ext->name, std::move(s))) {
            error(ext->line, ext->column, "Duplicate function: " + ext->name);
        }
    }

    // Declare function signatures (for forward references)
    for (auto& func : mod.functions) {
        Symbol s;
        s.kind = SymbolKind::Function;
        s.name = func->name;
        s.is_public = func->is_public;
        for (auto& p : func->params) {
            s.params.emplace_back(p.first, std::make_unique<DemiType>(*p.second));
        }
        if (func->return_type) {
            s.return_type = std::make_unique<DemiType>(*func->return_type);
        } else {
            s.return_type = std::make_unique<DemiType>(TypeKind::Void);
        }
        if (!symbols_.declare(func->name, std::move(s))) {
            error(func->line, func->column, "Duplicate function: " + func->name);
        }
    }
}

// === Per-function analysis ===

void SemanticAnalyzer::analyze_function(DemiFunction& func) {
    current_function_ = &func;
    symbols_.push_scope();
    
    // Declare parameters
    for (auto& p : func.params) {
        Symbol s;
        s.kind = SymbolKind::Parameter;
        s.name = p.first;
        s.type = std::make_unique<DemiType>(*p.second);
        s.is_mutable = false;
        symbols_.declare(p.first, std::move(s));
    }
    
    // Analyze body
    analyze_block(func.body);
    
    symbols_.pop_scope();
    current_function_ = nullptr;
}

void SemanticAnalyzer::analyze_block(std::vector<std::unique_ptr<DemiStmt>>& stmts) {
    symbols_.push_scope();
    for (auto& stmt : stmts) {
        analyze_stmt(*stmt);
    }
    symbols_.pop_scope();
}

void SemanticAnalyzer::analyze_stmt(DemiStmt& stmt) {
    switch (stmt.kind) {
        case StmtKind::Let: analyze_let(stmt); break;
        case StmtKind::If: analyze_if(stmt); break;
        case StmtKind::While: analyze_while(stmt); break;
        case StmtKind::For: analyze_for(stmt); break;
        case StmtKind::Return: analyze_return(stmt); break;
        case StmtKind::Block: analyze_block(stmt.body); break;
        case StmtKind::Expr:
            if (stmt.return_expr) analyze_expr(*stmt.return_expr);
            break;
        case StmtKind::RegisterWrite: analyze_register_write(stmt); break;
        case StmtKind::Assign:
            if (stmt.assign_target) analyze_expr(*stmt.assign_target);
            if (stmt.assign_value) {
                DemiType val_type = analyze_expr(*stmt.assign_value);
                // `a[i] = v` / `p.f = v`: the target's type stays what it was
                // (an array or struct) — only mark that it's been written.
                if (stmt.assign_target->kind == DemiExpr::Kind::Index ||
                    stmt.assign_target->kind == DemiExpr::Kind::Member) {
                    analyze_expr(*stmt.assign_target);
                } else {
                    stmt.assign_target->expr_type = std::make_unique<DemiType>(val_type);
                }
            }
            break;
        default: break;
    }
}

void SemanticAnalyzer::analyze_let(DemiStmt& stmt) {
    DemiType init_type = analyze_expr(*stmt.var_init);
    
    DemiType var_type;
    if (stmt.var_type) {
        var_type = *stmt.var_type;
        if (!types_compatible(var_type, init_type)) {
            error(stmt.line, stmt.column, "Type mismatch in variable '" + stmt.var_name +
                  "': declared " + var_type.name + " but initialized with " + init_type.name);
        }
    } else {
        var_type = init_type;
    }
    
    Symbol s;
    s.kind = SymbolKind::Variable;
    s.name = stmt.var_name;
    s.type = std::make_unique<DemiType>(var_type);
    s.is_mutable = stmt.is_mut;
    
    if (!symbols_.declare(stmt.var_name, std::move(s))) {
        error(stmt.line, stmt.column, "Variable '" + stmt.var_name + "' already declared in this scope");
    }
    
    stmt.var_init->expr_type = std::make_unique<DemiType>(var_type);
}

void SemanticAnalyzer::analyze_if(DemiStmt& stmt) {
    if (stmt.for_cond) analyze_expr(*stmt.for_cond);
    for (auto& b : stmt.body) analyze_stmt(*b);
}

void SemanticAnalyzer::analyze_while(DemiStmt& stmt) {
    if (stmt.for_cond) analyze_expr(*stmt.for_cond);
    for (auto& b : stmt.body) analyze_stmt(*b);
}

void SemanticAnalyzer::analyze_for(DemiStmt& stmt) {
    symbols_.push_scope();
    if (stmt.for_init) analyze_stmt(*stmt.for_init);
    if (stmt.for_cond) analyze_expr(*stmt.for_cond);
    if (stmt.for_step) analyze_stmt(*stmt.for_step);
    for (auto& b : stmt.body) analyze_stmt(*b);
    symbols_.pop_scope();
}

void SemanticAnalyzer::analyze_return(DemiStmt& stmt) {
    DemiType return_type(TypeKind::Void);
    if (stmt.return_expr) {
        return_type = analyze_expr(*stmt.return_expr);
    }
    
    if (current_function_ && current_function_->return_type) {
        DemiType expected = *current_function_->return_type;
        if (expected.kind != TypeKind::Void && !types_compatible(expected, return_type)) {
            error(stmt.line, stmt.column, "Return type mismatch: expected " + expected.name +
                  " but got " + return_type.name);
        }
    }
}

void SemanticAnalyzer::analyze_register_write(DemiStmt& stmt) {
    if (stmt.var_init) {
        analyze_expr(*stmt.var_init);
    }
}

// === Expression analysis ===

DemiType SemanticAnalyzer::analyze_expr(DemiExpr& expr) {
    switch (expr.kind) {
        case DemiExpr::Kind::LiteralInt:
        case DemiExpr::Kind::LiteralFloat:
        case DemiExpr::Kind::LiteralString:
        case DemiExpr::Kind::LiteralChar:
        case DemiExpr::Kind::LiteralBool:
            return analyze_literal(expr);
        
        case DemiExpr::Kind::Identifier: {
            Symbol* sym = symbols_.lookup(expr.literal);
            if (!sym) {
                error(expr.line, expr.column, "Undefined variable: " + expr.literal);
                return DemiType(TypeKind::Primitive, "i32");
            }
            if (sym->type) {
                expr.expr_type = std::make_unique<DemiType>(*sym->type);
                return *sym->type;
            }
            return DemiType(TypeKind::Primitive, "i32");
        }
        
        case DemiExpr::Kind::Binary:
            return analyze_binary(expr);
        
        case DemiExpr::Kind::Call:
            return analyze_call(expr);
        
        case DemiExpr::Kind::Unary:
            if (expr.operand) {
                DemiType t = analyze_expr(*expr.operand);
                if (expr.unary_op == UnaryOp::Not) return DemiType(TypeKind::Primitive, "bool");
                if (expr.unary_op == UnaryOp::Ref) {
                    // &x → *T. Address-of works on any lvalue with a type.
                    auto ptr = DemiType(TypeKind::Pointer, "*" + t.name);
                    ptr.inner = std::make_unique<DemiType>(t);
                    expr.expr_type = std::make_unique<DemiType>(ptr);
                    return ptr;
                }
                if (expr.unary_op == UnaryOp::Deref) {
                    // *p → T, requiring p : *T
                    if (t.kind != TypeKind::Pointer || !t.inner) {
                        error(expr.line, expr.column, "Cannot dereference non-pointer type '" + t.name + "'");
                        return DemiType(TypeKind::Primitive, "i32");
                    }
                    expr.expr_type = std::make_unique<DemiType>(*t.inner);
                    return *t.inner;
                }
                return t;
            }
            return DemiType(TypeKind::Primitive, "i32");
        
        case DemiExpr::Kind::RegisterRead:
            // Register reads are always i64
            return DemiType(TypeKind::Primitive, "i64");

        case DemiExpr::Kind::LiteralArray: {
            // `[]` → empty dynamic array; `[e0, e1, ...]` → array of the
            // common element type. Elements are analyzed here.
            if (expr.args.empty()) {
                auto t = DemiType(TypeKind::Slice, "i32[]");
                expr.expr_type = std::make_unique<DemiType>(t);
                return t;
            }
            DemiType elem = DemiType(TypeKind::Primitive, "i32");
            for (auto& e : expr.args) {
                DemiType et = analyze_expr(*e);
                if (et.kind == TypeKind::Slice) elem = et; // e.g. string elements
            }
            auto t = DemiType(TypeKind::Slice, elem.name + "[]");
            expr.expr_type = std::make_unique<DemiType>(t);
            return t;
        }

        case DemiExpr::Kind::Index: {
            // a[i] — type is the element type of the indexed expression
            if (!expr.left) {
                error(expr.line, expr.column, "Invalid index target");
                return DemiType(TypeKind::Primitive, "i32");
            }
            DemiType base = analyze_expr(*expr.left);
            if (expr.right) analyze_expr(*expr.right);
            DemiType elem(TypeKind::Primitive, "i32");
            if (base.inner) elem = *base.inner;
            else if (base.kind == TypeKind::Slice && base.name.size() > 2 &&
                     base.name.substr(base.name.size() - 2) == "[]") {
                elem = DemiType(TypeKind::Primitive, base.name.substr(0, base.name.size() - 2));
            }
            expr.expr_type = std::make_unique<DemiType>(elem);
            return elem;
        }

        default:
            return DemiType(TypeKind::Primitive, "i32"); // fallback
    }
}

DemiType SemanticAnalyzer::analyze_literal(DemiExpr& expr) {
    DemiType t;
    switch (expr.kind) {
        case DemiExpr::Kind::LiteralInt:
            t = DemiType(TypeKind::Primitive, "i32");
            break;
        case DemiExpr::Kind::LiteralFloat:
            t = DemiType(TypeKind::Primitive, "f64");
            break;
        case DemiExpr::Kind::LiteralString:
            t = DemiType(TypeKind::Slice, "string");
            break;
        case DemiExpr::Kind::LiteralChar:
            t = DemiType(TypeKind::Primitive, "u8");
            break;
        case DemiExpr::Kind::LiteralBool:
            t = DemiType(TypeKind::Primitive, "bool");
            break;
        default:
            t = DemiType(TypeKind::Primitive, "i32");
    }
    expr.expr_type = std::make_unique<DemiType>(t);
    return t;
}

DemiType SemanticAnalyzer::analyze_binary(DemiExpr& expr) {
    DemiType left_t = analyze_expr(*expr.left);
    DemiType right_t = analyze_expr(*expr.right);
    
    DemiType result;
    switch (expr.bin_op) {
        case BinaryOp::Add: case BinaryOp::Sub:
        case BinaryOp::Mul: case BinaryOp::Div: case BinaryOp::Mod:
            result = common_type(left_t, right_t);
            break;
        case BinaryOp::Eq: case BinaryOp::Ne:
        case BinaryOp::Lt: case BinaryOp::Gt:
        case BinaryOp::Le: case BinaryOp::Ge:
            result = DemiType(TypeKind::Primitive, "bool");
            break;
        case BinaryOp::And: case BinaryOp::Or:
            result = DemiType(TypeKind::Primitive, "bool");
            break;
        case BinaryOp::BitAnd: case BinaryOp::BitOr: case BinaryOp::BitXor:
        case BinaryOp::Shl: case BinaryOp::Shr:
            result = common_type(left_t, right_t);
            break;
    }
    
    expr.expr_type = std::make_unique<DemiType>(result);
    return result;
}

DemiType SemanticAnalyzer::analyze_call(DemiExpr& expr) {
    if (!expr.left) {
        error(0, 0, "Invalid function call target");
        return DemiType(TypeKind::Primitive, "i32");
    }

    // Method calls (e.g. console.println): the object must be a namespace
    // declared through an #include'd library header, or one of the two
    // intrinsic namespaces (sys, array) backed by VM syscalls. Anything
    // else is an error — there is no hidden builtin stdlib.
    if (expr.left->kind == DemiExpr::Kind::Member) {
        if (expr.left->left && expr.left->left->kind == DemiExpr::Kind::Identifier) {
            const std::string& ns_name = expr.left->left->literal;
            const std::string dotted = ns_name + "." + expr.left->literal;
            Symbol* sym = symbols_.lookup(dotted);
            if (!sym || sym->kind != SymbolKind::Function) {
                error(expr.left->left->line, expr.left->left->column,
                      "Unknown library call: " + dotted +
                      " (missing #include or not a compiler intrinsic)");
                return DemiType(TypeKind::Primitive, "i32");
            }
        }
        for (auto& arg : expr.args) analyze_expr(*arg);
        return DemiType(TypeKind::Void);
    }

    if (expr.left->kind != DemiExpr::Kind::Identifier) {
        error(expr.left->line, expr.left->column, "Invalid function call target");
        return DemiType(TypeKind::Primitive, "i32");
    }
    
    std::string func_name = expr.left->literal;
    Symbol* sym = symbols_.lookup(func_name);
    if (!sym || sym->kind != SymbolKind::Function) {
        error(expr.left->line, expr.left->column, "Undefined function: " + func_name);
        return DemiType(TypeKind::Primitive, "i32");
    }
    
    // Analyze arguments
    for (auto& arg : expr.args) {
        analyze_expr(*arg);
    }
    
    if (sym->return_type) {
        expr.expr_type = std::make_unique<DemiType>(*sym->return_type);
        return *sym->return_type;
    }
    return DemiType(TypeKind::Void);
}

// === Type helpers ===

DemiType SemanticAnalyzer::type_from_typename(const std::string& name) {
    Symbol* sym = symbols_.lookup(name);
    if (sym && sym->type) return *sym->type;
    return DemiType(TypeKind::Primitive, "i32");
}

bool SemanticAnalyzer::types_compatible(const DemiType& a, const DemiType& b) {
    if (a.kind == TypeKind::Void || b.kind == TypeKind::Void) return true;
    if (a.kind == b.kind && a.name == b.name) return true;
    // Pointer compatibility: *T vs *U where inner types are compatible;
    // a null literal (0) assigns to any pointer.
    if (a.kind == TypeKind::Pointer && b.kind == TypeKind::Pointer) {
        if (a.inner && b.inner) return types_compatible(*a.inner, *b.inner);
        return a.name == b.name;
    }
    if (a.kind == TypeKind::Pointer && b.kind == TypeKind::Primitive && b.name == "i32") {
        // int literal 0 = null pointer
        return true;
    }
    if (a.kind == TypeKind::Pointer || b.kind == TypeKind::Pointer) return false;
    // Numeric promotion: allow any arithmetic → arithmetic
    if (is_arithmetic(a) && is_arithmetic(b)) return true;
    return false;
}

DemiType SemanticAnalyzer::common_type(const DemiType& a, const DemiType& b) {
    // For arithmetic, prefer the wider type
    if (a.name == "f64" || b.name == "f64") return DemiType(TypeKind::Primitive, "f64");
    if (a.name == "f32" || b.name == "f32") return DemiType(TypeKind::Primitive, "f32");
    if (a.name == "i64" || b.name == "i64") return DemiType(TypeKind::Primitive, "i64");
    if (a.name == "u64" || b.name == "u64") return DemiType(TypeKind::Primitive, "u64");
    return DemiType(TypeKind::Primitive, "i32");
}

bool SemanticAnalyzer::is_arithmetic(const DemiType& t) {
    return t.kind == TypeKind::Primitive && 
           (t.name == "i8" || t.name == "i16" || t.name == "i32" || t.name == "i64" ||
            t.name == "u8" || t.name == "u16" || t.name == "u32" || t.name == "u64" ||
            t.name == "f32" || t.name == "f64");
}

bool SemanticAnalyzer::is_comparable(const DemiType& t) {
    return is_arithmetic(t) || t.name == "bool";
}

} // namespace DemiLanguage
