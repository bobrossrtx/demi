#include <algorithm>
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

Symbol* SymbolTable::lookup_unique_suffix(const std::string& name, std::string* qualified) {
    if (scopes_.empty()) return nullptr;
    const std::string suffix = "." + name;
    Symbol* found = nullptr;
    for (auto& entry : scopes_[0]) {
        if (entry.second.kind != SymbolKind::Function) continue;
        const std::string& key = entry.first;
        if (key.size() > suffix.size() &&
            key.compare(key.size() - suffix.size(), suffix.size(), suffix) == 0) {
            if (found) return nullptr;  // ambiguous — more than one candidate
            found = &entry.second;
            if (qualified) *qualified = key;
        }
    }
    return found;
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

    // Builtin-type methods — always available, no include needed. Each
    // entry maps to a stdlib export; the receiver becomes argument 0.
    auto prim = [](const std::string& n) {
        return std::make_unique<DemiType>(TypeKind::Primitive, n);
    };
    auto str_t = []() { return std::make_unique<DemiType>(TypeKind::Slice, "string"); };

    // string.len() -> i32
    {
        BuiltinMethod m;
        m.return_type = prim("i32");
        m.library = "stdlib";
        m.symbol = "text_str_len";
        builtin_methods_["string.len"] = std::move(m);
    }
    // string.eq(other) -> i32
    {
        BuiltinMethod m;
        m.params.emplace_back("other", str_t());
        m.return_type = prim("i32");
        m.library = "stdlib";
        m.symbol = "text_str_eq";
        builtin_methods_["string.eq"] = std::move(m);
    }
    // string.cmp(other) -> i32
    {
        BuiltinMethod m;
        m.params.emplace_back("other", str_t());
        m.return_type = prim("i32");
        m.library = "stdlib";
        m.symbol = "text_str_cmp";
        builtin_methods_["string.cmp"] = std::move(m);
    }
    // string.copy() -> str (a fresh copy needs a destination — copy into
    // a caller-provided buffer instead: copy_into(dst))
    {
        BuiltinMethod m;
        m.params.emplace_back("dst", str_t());
        m.return_type = str_t();
        m.library = "stdlib";
        m.symbol = "text_str_copy";
        builtin_methods_["string.copy_into"] = std::move(m);
    }
    // string.concat_into(dst, other) -> str
    {
        BuiltinMethod m;
        m.params.emplace_back("dst", str_t());
        m.params.emplace_back("other", str_t());
        m.return_type = str_t();
        m.library = "stdlib";
        m.symbol = "text_str_concat";
        builtin_methods_["string.concat_into"] = std::move(m);
    }
    // string.char_at(i) -> i32
    {
        BuiltinMethod m;
        m.params.emplace_back("i", prim("i32"));
        m.return_type = prim("i32");
        m.library = "stdlib";
        m.symbol = "text_str_char_at";
        builtin_methods_["string.char_at"] = std::move(m);
    }
    // string.to_int() -> i32
    {
        BuiltinMethod m;
        m.return_type = prim("i32");
        m.library = "stdlib";
        m.symbol = "text_str_to_int";
        builtin_methods_["string.to_int"] = std::move(m);
    }
    // string.index_of(needle) -> i32
    {
        BuiltinMethod m;
        m.params.emplace_back("needle", str_t());
        m.return_type = prim("i32");
        m.library = "stdlib";
        m.symbol = "text_str_index_of";
        builtin_methods_["string.index_of"] = std::move(m);
    }
    // string.contains(needle) -> i32
    {
        BuiltinMethod m;
        m.params.emplace_back("needle", str_t());
        m.return_type = prim("i32");
        m.library = "stdlib";
        m.symbol = "text_str_contains";
        builtin_methods_["string.contains"] = std::move(m);
    }
    // string.count(needle) -> i32
    {
        BuiltinMethod m;
        m.params.emplace_back("needle", str_t());
        m.return_type = prim("i32");
        m.library = "stdlib";
        m.symbol = "text_str_count";
        builtin_methods_["string.count"] = std::move(m);
    }
    // string.starts_with(prefix) -> i32
    {
        BuiltinMethod m;
        m.params.emplace_back("prefix", str_t());
        m.return_type = prim("i32");
        m.library = "stdlib";
        m.symbol = "text_str_starts_with";
        builtin_methods_["string.starts_with"] = std::move(m);
    }
    // string.ends_with(suffix) -> i32
    {
        BuiltinMethod m;
        m.params.emplace_back("suffix", str_t());
        m.return_type = prim("i32");
        m.library = "stdlib";
        m.symbol = "text_str_ends_with";
        builtin_methods_["string.ends_with"] = std::move(m);
    }
    // string.trim_into(dst) -> string
    {
        BuiltinMethod m;
        m.params.emplace_back("dst", str_t());
        m.return_type = str_t();
        m.library = "stdlib";
        m.symbol = "text_str_trim";
        builtin_methods_["string.trim_into"] = std::move(m);
    }
    // int.to_string() -> string — special codegen: a SYS_ALLOC'd scratch
    // buffer receives text_str_from_int's output. Registered for i32/i64/
    // u32/u64 receivers; the semantic stamps the method and the codegen
    // allocates the 16-byte scratch before the extern call.
    {
        BuiltinMethod m;
        m.return_type = str_t();
        m.library = "stdlib";
        m.symbol = "text_str_from_int";
        builtin_methods_["i32.to_string"] = std::move(m);
        builtin_methods_["i64.to_string"] = std::move(m);
        builtin_methods_["u32.to_string"] = std::move(m);
        builtin_methods_["u64.to_string"] = std::move(m);
        builtin_methods_["int.to_string"] = std::move(m);
        // float receivers: dispatched to the stdlib's io_f32_to_str (an
        // ABI-block caller with an integer-part fallback for native
        // builds). m was moved-from above, so re-register each entry from
        // a fresh copy — a moved-from std::string leaves the later
        // entries with empty symbol/library fields.
        auto float_method = [this, &str_t]{
            BuiltinMethod fm;
            fm.return_type = str_t();
            fm.library = "stdlib";
            fm.symbol = "io_f32_to_str";
            return fm;
        };
        builtin_methods_["f32.to_string"] = float_method();
        builtin_methods_["f64.to_string"] = float_method();
        builtin_methods_["float.to_string"] = float_method();
        builtin_methods_["double.to_string"] = float_method();
    }
}

bool SemanticAnalyzer::analyze(DemiModule& module) {
    module_ = &module;
    errors_.clear();
    
    resolve_dynamic_overrides(module);
    declare_module_symbols(module);


    
    // Exception failsafe bodies (#defineException) analyze like any other
    // function — their params are the user's custom fields. The type names
    // become callable constructors.
    exception_type_names_.clear();
    for (auto& ex : module.exception_types) {
        exception_type_names_.push_back(ex->name.substr(
            ex->name.rfind("_") + 1));  // strip the __exception_failsafe_ prefix
        analyze_function(*ex);
    }

    for (auto& func : module.functions) {
        // VM calling convention: parameters arrive in R0-R3 and R6-R7
        // (R4/R5 are SP/FP and are reserved). 6 slots total; instance
        // methods spend slot 0 on self.
        bool is_method = func->name.rfind('.') != std::string::npos &&
            struct_table_.count(func->name.substr(0, func->name.rfind('.')));
        size_t max_params = is_method ? 5 : 6;
        if (func->params.size() > max_params) {
            error(func->line, func->column,
                  "function '" + func->name + "' takes " +
                  std::to_string(func->params.size()) +
                  " parameter(s) — the VM calling convention passes at most " +
                  std::to_string(max_params) +
                  (is_method ? " (instance methods use slot 0 for self)" : ""));
        }
        // Track the enclosing class for private-member visibility: methods
        // are named "Class.method".
        auto dot = func->name.rfind('.');
        current_class_ = (dot != std::string::npos && dot > 0)
            ? func->name.substr(0, dot) : "";
        analyze_function(*func);
    }
    current_class_.clear();
    
    return !has_errors();
}

void SemanticAnalyzer::error(size_t line, size_t col, const std::string& msg) {
    // Message text stays position-free; the engine renders file:line:col
    // from the structured fields (unknown positions stay silent).
    errors_.push_back({msg, line, col});
}

// === Module-level declarations ===

// Resolve [dynamic] / [override] function pairs:
//   [dynamic] with a body  — the replaceable default implementation
//   [dynamic] without one  — an extern bound to extern_library's .so
//   [override]             — its body replaces the dynamic base's
// Rules enforced:
//   * [override] with no matching [dynamic] base → error 0xE209
//   * [override] must not change the signature → error 0xE20A
//   * redefining a function without [override] → duplicate (existing rule)
//   * multiple [override]s chain: the LAST one wins
// After this pass the module contains exactly one entry per name: the
// winning implementation (override body, dynamic body, or the body-less
// extern declaration).
void SemanticAnalyzer::resolve_dynamic_overrides(DemiModule& mod) {
    std::unordered_map<std::string, size_t> dynamic_index;  // name → mod.functions idx
    std::unordered_map<std::string, size_t> override_count;

    for (size_t i = 0; i < mod.functions.size(); ++i) {
        auto& fn = mod.functions[i];
        if (fn->is_override) {
            auto it = dynamic_index.find(fn->name);
            if (it == dynamic_index.end()) {
                // Overriding a library extern: the program's body replaces
                // the .so dispatch. Match by declared name OR by the
                // library's export symbol (namespace console + fn print →
                // console_print), so an override written in the library's
                // own namespace hits the extern even when the program used
                // a different include alias.
                std::string fn_symbol = fn->name;
                for (auto& c : fn_symbol) {
                    if (c == '.') c = '_';
                }
                // The override may be written in the function's LAST
                // namespace (namespace console { [override] print } for the
                // library's io.console.print) — match the extern's tail.
                auto lower = [](std::string v) {
                    for (auto& c : v) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    return v;
                };
                std::string fn_tail = lower(fn->name);
                {
                    size_t seg = fn->name.rfind('.');
                    size_t prev = (seg == std::string::npos)
                        ? std::string::npos : fn->name.rfind('.', seg - 1);
                    if (prev != std::string::npos) fn_tail = lower(fn->name.substr(prev + 1));
                }
                bool replaced_ext = false;
                for (size_t e = 0; e < mod.extern_functions.size(); ++e) {
                    const auto& ext = mod.extern_functions[e];
                    std::string ext_tail = lower(ext->name);
                    {
                        size_t seg = ext->name.rfind('.');
                        size_t prev = (seg == std::string::npos)
                            ? std::string::npos : ext->name.rfind('.', seg - 1);
                        if (prev != std::string::npos) ext_tail = lower(ext->name.substr(prev + 1));
                    }
                    if (ext->name == fn->name || ext->symbol == fn_symbol ||
                        ext_tail == fn_tail) {
                        fn->extern_library = ext->library;
                        // Existing call sites (using the extern's aliased
                        // name) route to this implementation through the
                        // override-alias map; the extern's .so dispatch is
                        // removed — the original is unreachable (pure
                        // replacement semantics).
                        override_aliases_[ext->name] = fn->name;
                        mod.extern_functions.erase(mod.extern_functions.begin() + e);
                        replaced_ext = true;
                        break;
                    }
                }
                if (replaced_ext) {
                    fn->is_override = false;
                    fn->is_dynamic = false;   // now an ordinary function
                    fn->has_body = true;
                    continue;
                }
                error(fn->line, fn->column,
                      "[override] function '" + fn->name +
                      "' has no [dynamic] base to replace — only dynamic "
                      "functions can be overridden");
                continue;
            }
            auto& base = mod.functions[it->second];
            // Signature compatibility: same parameter count + names.
            if (base->params.size() != fn->params.size()) {
                error(fn->line, fn->column,
                      "[override] signature mismatch for '" + fn->name +
                      "': the [dynamic] base takes " +
                      std::to_string(base->params.size()) + " parameter(s)");
                continue;
            }
            // Chain: this override becomes the new base (last one wins).
            fn->is_override = false;
            fn->is_dynamic = true;
            fn->extern_library = base->extern_library;
            dynamic_index[fn->name] = i;
            override_count[fn->name]++;
            // Remove the replaced base (keep the module one-entry-per-name).
            base->name += ".__removed__" + std::to_string(i);
            base->is_override = false;
            base->is_dynamic = false;
            base->has_body = false;   // dropped from codegen below
            continue;
        }
        if (fn->is_dynamic) {
            if (dynamic_index.count(fn->name)) {
                error(fn->line, fn->column,
                      "[dynamic] function '" + fn->name + "' declared twice");
                continue;
            }
            dynamic_index[fn->name] = i;
        }
    }

    // Body-less [dynamic] functions become externs: registered on the
    // module so the engine binds them from their shared object at load.
    for (auto& fn : mod.functions) {
        if (fn->is_dynamic && !fn->has_body &&
            fn->name.find(".__removed__") == std::string::npos) {
            auto ext = std::make_unique<DemiExternFunction>();
            ext->name = fn->name;
            // Export symbol: Demi libraries use ns_function; bare shared
            // objects (system libraries, arbitrary .so paths) export the
            // plain C symbol — the unqualified function name.
            const bool bare_so = !fn->extern_library.empty() &&
                (fn->extern_library.find('/') != std::string::npos ||
                 fn->extern_library.find(".so") != std::string::npos);
            ext->symbol = bare_so
                ? fn->name.substr(fn->name.rfind('.') + 1)
                : fn->name;
            for (auto& c : ext->symbol) {
                if (c == '.') c = '_';
            }
            ext->library = fn->extern_library;
            ext->line = fn->line;
            ext->column = fn->column;
            if (fn->params.size() > 4) {
                error(fn->line, fn->column,
                      "extern function '" + fn->name + "' takes " +
                      std::to_string(fn->params.size()) +
                      " parameter(s) — the native ABI passes at most 4");
            }
            for (auto& p : fn->params) {
                ext->params.emplace_back(p.first, std::make_unique<DemiType>(*p.second));
            }
            ext->return_type = fn->return_type
                ? std::make_unique<DemiType>(*fn->return_type)
                : std::make_unique<DemiType>(TypeKind::Void);
            mod.extern_functions.push_back(std::move(ext));
        }
    }

    // Drop removed bases + body-less dynamic functions from the codegen set.
    mod.functions.erase(
        std::remove_if(mod.functions.begin(), mod.functions.end(),
                       [](const std::unique_ptr<DemiFunction>& f) {
                           return (!f->has_body && f->is_dynamic) ||
                                  f->name.find(".__removed__") != std::string::npos;
                       }),
        mod.functions.end());
}

void SemanticAnalyzer::declare_module_symbols(DemiModule& mod) {
    // Compiler-intrinsic namespaces (sys, array): backed by VM syscalls and
    // the for-in machinery, always available without an include. Their
    // signatures mirror stdlib's sys.demh / array.demh declarations.
    static const std::vector<std::pair<std::string, std::pair<std::vector<std::string>, std::string>>> intrinsics = {
        {"sys.alloc", {{"bytes"}, "i32"}},
        {"sys.time_ms", {{}, "i32"}},
        {"sys.random", {{}, "i32"}},
        {"sys.exit", {{"code"}, "void"}},
        {"sys.argc", {{}, "i32"}},
        {"sys.argv", {{}, "i32"}},
        {"array.new", {{"size"}, "i32"}},
        {"array.get", {{"arr", "i"}, "i32"}},
        {"array.set", {{"arr", "i", "val"}, "void"}},
        {"array.len", {{"arr"}, "i32"}},
        // Virtual display (GFX syscalls 218-221; VM mode only — native
        // builds route gfx.open/present/poll/close to the stdlib's
        // gfx_win_* X11 bindings when <stdlib.gfx> is included).
        // present takes (fb, w, h): the VM handler reads only fb, the
        // X11 binding needs the dimensions.
        {"gfx.open", {{"w", "h"}, "i32"}},
        {"gfx.present", {{"fb", "w", "h"}, "i32"}},
        {"gfx.poll", {{}, "i32"}},
        {"gfx.close", {{}, "i32"}},
        {"gfx.width", {{}, "i32"}},
        {"gfx.height", {{}, "i32"}},
        {"gfx.resizable", {{"lock"}, "i32"}},
    };
    for (const auto& [name, sig] : intrinsics) {
        Symbol s;
        s.kind = SymbolKind::Function;
        s.name = name;
        s.is_public = true;   // intrinsics are always callable
        for (const auto& p : sig.first) {
            s.params.emplace_back(p, std::make_unique<DemiType>(TypeKind::Primitive, "i32"));
        }
        s.return_type = std::make_unique<DemiType>(TypeKind::Primitive, sig.second);
        symbols_.declare(name, std::move(s));
    }

    // Declare structs/classes + record their field tables for Member
    // access typing and visibility checks.
    for (auto& st : mod.structs) {
        Symbol s;
        s.kind = SymbolKind::Struct;
        s.name = st->name;
        s.is_public = st->is_public;
        s.type = std::make_unique<DemiType>(TypeKind::Struct, st->name);
        if (!symbols_.declare(st->name, std::move(s))) {
            error(st->line, st->column, "Duplicate struct: " + st->name);
        }
        auto& table = struct_table_[st->name];
        for (auto& f : st->fields) {
            table.emplace_back(std::get<0>(f),
                               std::make_unique<DemiType>(*std::get<1>(f)),
                               std::get<2>(f));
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
    
    // Declare class methods as "Class.method" functions so instance calls
    // (c.inc()) and type-qualified calls resolve like normal functions.
    for (auto& st : mod.structs) {
        for (auto& method : st->methods) {
            if (!method) continue;
            Symbol s;
            s.kind = SymbolKind::Function;
            s.name = method->name;   // already "Class.method" from the parser
            s.is_public = method->is_public;
            for (auto& p : method->params) {
                s.params.emplace_back(p.first, std::make_unique<DemiType>(*p.second));
            }
            s.return_type = method->return_type
                ? std::make_unique<DemiType>(*method->return_type)
                : std::make_unique<DemiType>(TypeKind::Void);
            if (!symbols_.declare(s.name, std::move(s))) {
                error(method->line, method->column, "Duplicate function: " + s.name);
            }
        }
    }

    // Builtin-type methods ("string.len") become extern declarations so
    // the IR assigns dispatch ids and the engine binds them from their
    // library. The receiver travels as argument 0 at the call site.
    for (const auto& [name, bm] : builtin_methods_) {
        auto ext = std::make_unique<DemiExternFunction>();
        ext->name = name;
        ext->symbol = bm.symbol;
        ext->library = bm.library;
        for (auto& p : bm.params) {
            ext->params.emplace_back(p.first, std::make_unique<DemiType>(*p.second));
        }
        ext->return_type = bm.return_type
            ? std::make_unique<DemiType>(*bm.return_type)
            : std::make_unique<DemiType>(TypeKind::Void);
        mod.extern_functions.push_back(std::move(ext));
    }

    // Declare extern functions from .demh includes — keyed by their dotted
    // namespace path so `console.print(...)` resolves like a normal call.
    for (auto& ext : mod.extern_functions) {
        Symbol s;
        s.kind = SymbolKind::Function;
        s.name = ext->name;
        s.is_public = true;   // library externs are always callable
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
        case StmtKind::Throw:
            // The thrown expression must exist; Exception(...) calls and
            // variable references both type-check through analyze_expr.
            if (stmt.throw_expr) analyze_expr(*stmt.throw_expr);
            break;
        case StmtKind::Try:
            analyze_block(stmt.body);
            // The catch variable is an i32 holding the exception object's
            // VM address; bind it in a scope covering the handler.
            symbols_.push_scope();
            if (!stmt.catch_var.empty()) {
                Symbol s;
                s.kind = SymbolKind::Variable;
                s.name = stmt.catch_var;
                s.type = std::make_unique<DemiType>(TypeKind::Primitive, "i32");
                s.is_mutable = false;
                symbols_.declare(stmt.catch_var, std::move(s));
            }
            for (auto& st : stmt.catch_body) analyze_stmt(*st);
            symbols_.pop_scope();
            break;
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
    // Annotation hint: an int literal adopts the declared type BEFORE its
    // own analysis, so `let i: int64 = 10` analyzes the literal as i64 (the
    // codegen then emits 64-bit loads/ops for it).
    if (stmt.var_type && stmt.var_init &&
        stmt.var_init->kind == DemiExpr::Kind::LiteralInt &&
        stmt.var_type->kind == TypeKind::Primitive) {
        const std::string& tn = stmt.var_type->name;
        if (tn == "i8" || tn == "i16" || tn == "i32" || tn == "i64" ||
            tn == "u8" || tn == "u16" || tn == "u32" || tn == "u64") {
            stmt.var_init->expr_type =
                std::make_unique<DemiType>(TypeKind::Primitive, tn);
        }
    }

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
    
    // Literal range check: the value must fit the declared width.
    if (stmt.var_type && stmt.var_type->kind == TypeKind::Primitive &&
        stmt.var_init && stmt.var_init->kind == DemiExpr::Kind::LiteralInt) {
        const std::string& tn = var_type.name;
        const int64_t v = stmt.var_init->int_value;
        bool fits = true;
        if (tn == "i8")  fits = v >= -128 && v <= 127;
        else if (tn == "i16") fits = v >= -32768 && v <= 32767;
        else if (tn == "i32") fits = v >= -2147483648LL && v <= 2147483647LL;
        else if (tn == "u8")  fits = v >= 0 && v <= 255;
        else if (tn == "u16") fits = v >= 0 && v <= 65535;
        else if (tn == "u32") fits = v >= 0 && v <= 4294967295LL;
        // i64/u64: the literal itself is int64 — u64 values above INT64_MAX
        // cannot be written as a positive decimal literal; no check.
        if (!fits) {
            error(stmt.line, stmt.column, "Literal " + std::to_string(v) +
                  " does not fit in declared type '" + tn + "' for variable '" +
                  stmt.var_name + "'");
        }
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

        case DemiExpr::Kind::FormatString:
            // Interpolated expressions may be anything the formatters
            // support (i32/i64/u32/bool/char/string); the result is string.
            for (auto& [is_literal, part] : expr.fmt_parts) {
                if (!is_literal && part) analyze_expr(*part);
            }
            expr.expr_type = std::make_unique<DemiType>(TypeKind::Slice, "string");
            return *expr.expr_type;

        case DemiExpr::Kind::StructLiteral:
            // Counter { ... } → the class/struct's type
            expr.expr_type = std::make_unique<DemiType>(TypeKind::Struct, expr.struct_name);
            return DemiType(TypeKind::Struct, expr.struct_name);
        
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
        
        case DemiExpr::Kind::Member: {
            // Field access: base.expr_type names the struct/class; look up
            // the field for its offset + visibility. `self.field` inside a
            // method always has access; private fields elsewhere are an
            // error. A pointer base (`pp.field`) is the C arrow sugar: it
            // means (*pp).field.
            DemiType base = analyze_expr(*expr.left);
            if (base.kind == TypeKind::Pointer && base.inner &&
                base.inner->kind == TypeKind::Struct) {
                base = *base.inner;
            }
            if (base.kind != TypeKind::Struct) {
                error(expr.left->line, expr.left->column,
                      "Cannot access member '" + expr.literal + "' on non-struct type " + base.name);
                return DemiType(TypeKind::Primitive, "i32");
            }
            auto it = struct_table_.find(base.name);
            if (it == struct_table_.end()) {
                error(expr.line, expr.column,
                      "Unknown struct/class: " + base.name);
                return DemiType(TypeKind::Primitive, "i32");
            }
            if (getenv("DASI_DEBUG")) {
                std::string fl;
                for (const auto& [fname, ftype, fpublic] : it->second) fl += " " + fname;
                fprintf(stderr, "[fields] %s:%s\n", base.name.c_str(), fl.c_str());
            }
            (void)0;
            bool found_field = false;
            for (const auto& [fname, ftype, fpublic] : it->second) {
                if (fname == expr.literal) {
                    found_field = true;
                    if (!fpublic && base.name != current_class_) {
                        error(expr.line, expr.column,
                              "Field '" + fname + "' is private in class " + base.name);
                        return DemiType(TypeKind::Primitive, "i32");
                    }
                    expr.expr_type = std::make_unique<DemiType>(*ftype);
                    return *ftype;
                }
            }
            if (!found_field && getenv("DASI_DEBUG")) {
                fprintf(stderr, "[field-miss] %s in %s (self-type=%s)\n", expr.literal.c_str(),
                        base.name.c_str(), expr.left->left->expr_type ? expr.left->left->expr_type->name.c_str() : "?");
            }
            error(expr.line, expr.column,
                  "Unknown field '" + expr.literal + "' in " + base.name);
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

    // Dotted calls (e.g. console.println, test.Function, c.inc, and the
    // multi-segment outer.inner.deep): flatten the left chain to a dotted
    // path, resolve in order — (1) declared dotted function (library
    // extern, namespaced function, or class method), (2) instance method
    // on a class-typed variable, (3) error. The flattened obj is written
    // back as a single Identifier so codegen sees obj.method.
    if (expr.left->kind == DemiExpr::Kind::Member) {
        // Literal receivers: "abc".len(), 42.to_string() — the literal's
        // own builtin type applies; dispatched as a builtin method.
        if (expr.left->left && expr.left->left->kind == DemiExpr::Kind::LiteralString) {
            expr.left->left->expr_type =
                std::make_unique<DemiType>(TypeKind::Slice, "string");
            auto bm = builtin_methods_.find("string." + expr.left->literal);
            if (bm != builtin_methods_.end()) {
                expr.builtin_method = bm->first;
                for (auto& arg : expr.args) analyze_expr(*arg);
                if (bm->second.return_type) {
                    expr.expr_type = std::make_unique<DemiType>(*bm->second.return_type);
                    return *bm->second.return_type;
                }
                return DemiType(TypeKind::Void);
            }
        }
        // Numeric literal receivers: 42.to_string(), 3.14.to_string() —
        // typed by analyze_literal on the receiver (i32/f64/...).
        if (expr.left->left && (expr.left->left->kind == DemiExpr::Kind::LiteralInt ||
                                expr.left->left->kind == DemiExpr::Kind::LiteralFloat)) {
            DemiType rt = analyze_literal(*expr.left->left);
            auto bm = builtin_methods_.find(rt.name + "." + expr.left->literal);
            if (bm != builtin_methods_.end()) {
                expr.builtin_method = bm->first;
                for (auto& arg : expr.args) analyze_expr(*arg);
                if (bm->second.return_type) {
                    expr.expr_type = std::make_unique<DemiType>(*bm->second.return_type);
                    return *bm->second.return_type;
                }
                return DemiType(TypeKind::Void);
            }
        }
        // Flatten: walk to the leftmost identifier collecting segments.
        std::vector<std::string> segments;
        DemiExpr* node = expr.left.get();
        while (node && node->kind == DemiExpr::Kind::Member) {
            segments.push_back(node->literal);
            node = node->left.get();
        }
        if (node && node->kind == DemiExpr::Kind::Identifier) {
            segments.push_back(node->literal);
            std::string obj_name;
            for (size_t i = segments.size(); i-- > 1;) {
                obj_name += segments[i];
                if (i > 1) obj_name += ".";
            }
            // Rewrite to a ONE-LEVEL member: Identifier(flattened obj)
            // . method — the codegen and the resolution below both expect
            // the obj.method shape. make_identifier puts its argument in
            // `literal`, so reuse it for both nodes.
            auto obj_node = DemiExpr::make_identifier(obj_name);
            obj_node->line = expr.left->line;
            obj_node->column = expr.left->column;
            auto member_node = DemiExpr::make_identifier(segments[0]);
            member_node->kind = DemiExpr::Kind::Member;
            member_node->left = std::move(obj_node);
            expr.left = std::move(member_node);
        }
        if (expr.left->left && expr.left->left->kind == DemiExpr::Kind::Identifier) {
            const std::string& obj_name = expr.left->left->literal;
            std::string dotted = obj_name + "." + expr.left->literal;
            Symbol* sym = symbols_.lookup(dotted);
            // Relative namespace resolution: `inner.deep()` called from
            // outer.mid() resolves to outer.inner.deep — try each prefix of
            // the current function's namespace chain.
            if ((!sym || sym->kind != SymbolKind::Function) && current_function_) {
                const std::string& cfn = current_function_->name;
                for (size_t pos = cfn.find('.'); pos != std::string::npos;
                     pos = cfn.find('.', pos + 1)) {
                    std::string qualified = cfn.substr(0, pos + 1) + dotted;
                    Symbol* q = symbols_.lookup(qualified);
                    if (q && q->kind == SymbolKind::Function) {
                        dotted = qualified;
                        // Split the qualified name back into obj + method
                        // so the codegen's member path reconstructs it.
                        size_t split = qualified.rfind('.');
                        expr.left->left->literal = qualified.substr(0, split);
                        expr.left->literal = qualified.substr(split + 1);
                        sym = q;
                        break;
                    }
                }
            }
            // Overridden extern: the aliased name routes to the program's
            // replacement implementation.
            {
                auto alias = override_aliases_.find(dotted);
                if (alias != override_aliases_.end()) {
                    // alias->second = the full program function name
                    // ("console.print"); split it back into obj + method.
                    const std::string& target = alias->second;
                    size_t split = target.rfind('.');
                    expr.left->left->literal = target.substr(0, split);
                    expr.left->literal = target.substr(split + 1);
                    dotted = target;
                    sym = symbols_.lookup(dotted);
                }
            }
            // Instance-method shape first: obj is a class-typed variable —
            // method visibility follows `pub`/`private` on the method.
            Symbol* inst = symbols_.lookup(obj_name);
            // Literal receivers ("42".to_int(), 42.to_string()): the
            // literal's own builtin type applies.
            if (!inst && expr.left->left->kind == DemiExpr::Kind::LiteralString) {
                // The codegen reads the receiver's TYPE from expr_type.
                expr.left->left->expr_type =
                    std::make_unique<DemiType>(TypeKind::Slice, "string");
                auto bm = builtin_methods_.find("string." + expr.left->literal);
                if (bm != builtin_methods_.end()) {
                    expr.builtin_method = bm->first;
                    for (auto& arg : expr.args) analyze_expr(*arg);
                    if (bm->second.return_type) {
                        expr.expr_type = std::make_unique<DemiType>(*bm->second.return_type);
                        return *bm->second.return_type;
                    }
                    return DemiType(TypeKind::Void);
                }
                inst = nullptr;  // not a builtin method after all
            }
            if (!inst && (expr.left->left->kind == DemiExpr::Kind::LiteralInt ||
                          expr.left->left->kind == DemiExpr::Kind::LiteralFloat)) {
                DemiType rt = analyze_literal(*expr.left->left);
                expr.left->left->expr_type =
                    std::make_unique<DemiType>(rt);
                auto bm = builtin_methods_.find(rt.name + "." + expr.left->literal);
                if (bm != builtin_methods_.end()) {
                    expr.builtin_method = bm->first;
                    for (auto& arg : expr.args) analyze_expr(*arg);
                    if (bm->second.return_type) {
                        expr.expr_type = std::make_unique<DemiType>(*bm->second.return_type);
                        return *bm->second.return_type;
                    }
                    return DemiType(TypeKind::Void);
                }
                inst = nullptr;
            }
            // Builtin-type methods (a.len() on a string): resolved through
            // builtin_methods_ and dispatched as library externs with the
            // receiver as argument 0.
            if (inst && inst->type && !inst->type->name.empty()) {
                auto bm = builtin_methods_.find(inst->type->name + "." + expr.left->literal);
                if (bm != builtin_methods_.end()) {
                    // Mark the canonical dispatch name for the codegen and
                    // bind the receiver's type (self = R0).
                    expr.builtin_method = bm->first;
                    expr.left->left->expr_type =
                        std::make_unique<DemiType>(*inst->type);
                    for (auto& arg : expr.args) analyze_expr(*arg);
                    if (bm->second.return_type) {
                        expr.expr_type = std::make_unique<DemiType>(*bm->second.return_type);
                        return *bm->second.return_type;
                    }
                    return DemiType(TypeKind::Void);
                }
            }
            bool instance_call = inst && inst->type && inst->type->kind == TypeKind::Struct;
            if (sym && sym->kind == SymbolKind::Function && !instance_call) {
                // Declared dotted function: library extern or namespaced
                // function. Namespace privacy: a non-pub function inside
                // `namespace N` is callable only from within N.
                if (!sym->is_public && current_function_) {
                    std::string callee_ns = dotted.substr(0, dotted.find('.'));
                    // Caller's namespace = the prefix of the current
                    // function's qualified name ("" at file scope).
                    std::string caller_ns;
                    auto cdot = current_function_->name.find('.');
                    if (cdot != std::string::npos)
                        caller_ns = current_function_->name.substr(0, cdot);
                    if (caller_ns != callee_ns) {
                        error(expr.left->left->line, expr.left->left->column,
                              "Function '" + dotted + "' is private to namespace " + callee_ns);
                        return DemiType(TypeKind::Primitive, "i32");
                    }
                }
                for (auto& arg : expr.args) analyze_expr(*arg);
                if (sym->return_type) {
                    expr.expr_type = std::make_unique<DemiType>(*sym->return_type);
                    return *sym->return_type;
                }
                return DemiType(TypeKind::Void);
            }
            // Instance method: obj must be a variable of class type and the
            // method must exist on that class.
            if (inst && inst->type && inst->type->kind == TypeKind::Struct) {
                Symbol* method = symbols_.lookup(inst->type->name + "." + expr.left->literal);
                if (method && method->kind == SymbolKind::Function) {
                    // Private methods are callable only inside their class.
                    if (!method->is_public && inst->type->name != current_class_) {
                        error(expr.left->left->line, expr.left->left->column,
                              "Method '" + expr.left->literal + "' is private in class "
                              + inst->type->name);
                        return DemiType(TypeKind::Primitive, "i32");
                    }
                    // Bind the instance's class type so codegen resolves the
                    // method's mangled name (Class.method).
                    expr.left->left->expr_type =
                        std::make_unique<DemiType>(*inst->type);
                    for (auto& arg : expr.args) analyze_expr(*arg);
                    if (method->return_type) {
                        expr.expr_type = std::make_unique<DemiType>(*method->return_type);
                        return *method->return_type;
                    }
                    return DemiType(TypeKind::Void);
                }
                error(expr.left->left->line, expr.left->left->column,
                      "Unknown method '" + expr.left->literal + "' on class " + inst->type->name);
                return DemiType(TypeKind::Primitive, "i32");
            }
            error(expr.left->left->line, expr.left->left->column,
                  "Unknown library call: " + dotted +
                  " (missing #include or not a compiler intrinsic)");
            return DemiType(TypeKind::Primitive, "i32");
        }
        for (auto& arg : expr.args) analyze_expr(*arg);
        return DemiType(TypeKind::Void);
    }

    if (expr.left->kind != DemiExpr::Kind::Identifier) {
        error(expr.left->line, expr.left->column, "Invalid function call target");
        return DemiType(TypeKind::Primitive, "i32");
    }
    
    std::string func_name = expr.left->literal;
    bool is_custom_exc = std::find(exception_type_names_.begin(),
                                   exception_type_names_.end(),
                                   func_name) != exception_type_names_.end();
    // Exception(...) — the builtin exception constructor — and
    // #defineException constructors. All builtin fields are strings (name,
    // id, reason, resolution); the result is the exception object's
    // address, typed i32 (a VM address). Custom types take the user's
    // declared fields (i32 values for now).
    if (func_name == "Exception" || is_custom_exc) {
        for (auto& arg : expr.args) {
            DemiType t = analyze_expr(*arg);
            if (func_name == "Exception" && t.kind != TypeKind::Slice) {
                error(expr.line, expr.column,
                      "Exception fields must be strings (got '" + t.name + "')");
            }
        }
        if (func_name == "Exception" && expr.args.size() > 4) {
            error(expr.line, expr.column, "Exception takes at most 4 fields "
                  "(name, id, reason, resolution)");
        }
        expr.expr_type = std::make_unique<DemiType>(TypeKind::Primitive, "i32");
        return *expr.expr_type;
    }
    Symbol* sym = symbols_.lookup(func_name);
    if ((!sym || sym->kind != SymbolKind::Function) && current_function_) {
        // Inside `namespace N`, a bare call resolves to N.func — the parser
        // prefixed the declaration.
        auto dot = current_function_->name.find('.');
        if (dot != std::string::npos) {
            std::string qualified = current_function_->name.substr(0, dot + 1) + func_name;
            sym = symbols_.lookup(qualified);
            if (sym && sym->kind == SymbolKind::Function) func_name = qualified;
        }
    }
    if (!sym || sym->kind != SymbolKind::Function) {
        // Program functions shadow library externs: prefer a match from
        // module.functions (e.g. the program's console.print over the
        // aliased extern Console.print).
        if (module_) {
            for (auto& f : module_->functions) {
                if (f && f->name.size() > func_name.size() + 1 &&
                    f->name.compare(f->name.size() - func_name.size() - 1,
                                    func_name.size() + 1, "." + func_name) == 0) {
                    func_name = f->name;
                    expr.left->literal = f->name;
                    sym = symbols_.lookup(func_name);
                    break;
                }
            }
        }
        // Unique dotted declaration: bare `print` → `console.print` when
        // exactly one namespace declares it. Rewriting the call target
        // makes codegen emit the qualified name.
        std::string qualified;
        if (symbols_.lookup_unique_suffix(func_name, &qualified)) {
            func_name = qualified;
            expr.left->literal = qualified;
            sym = symbols_.lookup(func_name);
        }
    }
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
            t.name == "f32" || t.name == "f64" ||
            t.name == "char");   // a char is a small integer (codepoint)
}

bool SemanticAnalyzer::is_comparable(const DemiType& t) {
    return is_arithmetic(t) || t.name == "bool";
}

} // namespace DemiLanguage
