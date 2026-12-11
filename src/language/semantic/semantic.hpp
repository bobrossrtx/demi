#pragma once
#include "../ast/demi_ast.hpp"
#include <string>
#include <algorithm>
#include <tuple>
#include <unordered_map>
#include <vector>
#include <memory>

namespace DemiLanguage {

enum class SymbolKind { Variable, Function, Struct, Enum, Parameter };

struct Symbol {
    SymbolKind kind;
    std::string name;
    std::unique_ptr<DemiType> type;
    bool is_mutable = false;
    bool is_public = false;
    // For functions: parameter types, return type
    std::vector<std::pair<std::string, std::unique_ptr<DemiType>>> params;
    std::unique_ptr<DemiType> return_type;
};

class SymbolTable {
public:
    SymbolTable() { push_scope(); } // module scope
    
    void push_scope();
    void pop_scope();
    
    // Declare a symbol in the current scope
    bool declare(const std::string& name, Symbol sym);
    
    // Look up a symbol from innermost scope outward
    Symbol* lookup(const std::string& name);
    bool exists(const std::string& name) const;
    bool exists_in_current_scope(const std::string& name) const;
    
    // For module-level lookups (skip local scopes)
    Symbol* lookup_module_level(const std::string& name);

    // Resolve a bare name to a unique dotted declaration: `print` →
    // `console.print` when exactly one scope entry ends with ".print".
    // Returns nullptr when zero or multiple candidates exist; on success
    // *qualified (if set) receives the full declared name.
    Symbol* lookup_unique_suffix(const std::string& name, std::string* qualified = nullptr);
    
    size_t scope_depth() const { return scopes_.size(); }

private:
    std::vector<std::unordered_map<std::string, Symbol>> scopes_;
};

// Built-in types and functions
void populate_builtins(SymbolTable& symbols);

// === Semantic Analyzer ===

struct SemanticError {
    std::string message;
    size_t line;
    size_t column;
};

class SemanticAnalyzer {
public:
    SemanticAnalyzer();
    
    bool analyze(DemiModule& module);
    const std::vector<SemanticError>& get_errors() const { return errors_; }
    bool has_errors() const { return !errors_.empty(); }
    
private:
    SymbolTable symbols_;
    DemiModule* module_ = nullptr;
    DemiFunction* current_function_ = nullptr;
    std::vector<SemanticError> errors_;
    // struct/class name → ordered field names + types (for Member access)
    std::unordered_map<std::string,
        std::vector<std::tuple<std::string, std::unique_ptr<DemiType>, bool>>> struct_table_;
    // The class whose method is currently being analyzed ('' = none) — used
    // to enforce private member visibility.
    std::string current_class_;
    // Overridden extern call names → the program function replacing them
    // ([override] of a library function).
    std::unordered_map<std::string, std::string> override_aliases_;
    // Builtin-type method declarations: "string.len" → params/return +
    // the owning library + native export. Resolved through the same
    // instance-method path as class methods; dispatched as externs.
    struct BuiltinMethod {
        std::vector<std::pair<std::string, std::unique_ptr<DemiType>>> params;
        std::unique_ptr<DemiType> return_type;
        std::string library;
        std::string symbol;
    };
    std::unordered_map<std::string, BuiltinMethod> builtin_methods_;
    // #defineException type names (custom exception constructors)
    std::vector<std::string> exception_type_names_;
    
    void error(size_t line, size_t col, const std::string& msg);
    
    // Module-level pass: declare structs, enums, function signatures
    void declare_module_symbols(DemiModule& mod);

    // Merge [override] bodies into their [dynamic] bases and register
    // body-less [dynamic] functions as externs (see definition).
    void resolve_dynamic_overrides(DemiModule& mod);
    
    // Per-function pass: type-check body
    void analyze_function(DemiFunction& func);
    
    // Statement analysis
    void analyze_stmt(DemiStmt& stmt);
    void analyze_let(DemiStmt& stmt);
    void analyze_if(DemiStmt& stmt);
    void analyze_while(DemiStmt& stmt);
    void analyze_for(DemiStmt& stmt);
    void analyze_return(DemiStmt& stmt);
    void analyze_block(std::vector<std::unique_ptr<DemiStmt>>& stmts);
    void analyze_register_write(DemiStmt& stmt);
    
    // Expression analysis — returns the inferred type
    DemiType analyze_expr(DemiExpr& expr);
    DemiType analyze_binary(DemiExpr& expr);
    DemiType analyze_call(DemiExpr& expr);
    DemiType analyze_literal(DemiExpr& expr);
    
    // Type helpers
    DemiType type_from_typename(const std::string& name);
    DemiType resolve_type(const DemiType& t);
    bool types_compatible(const DemiType& a, const DemiType& b);
    DemiType common_type(const DemiType& a, const DemiType& b);
    bool is_arithmetic(const DemiType& t);
    bool is_comparable(const DemiType& t);
};

} // namespace DemiLanguage
