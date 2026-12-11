#pragma once
#include "../token.hpp"
#include "../ast/demi_ast.hpp"
#include <functional>
#include <vector>
#include <string>
#include <memory>
#include <unordered_map>
#include <unordered_set>

namespace DemiLanguage {

class Parser {
public:
    explicit Parser(std::vector<Token> tokens);

    std::unique_ptr<DemiModule> parse();
    const std::vector<std::string>& get_errors() const { return errors_; }
    bool has_errors() const { return !errors_.empty(); }

    // Include resolution: receives the filename from `include "x.demh";` and
    // returns the file's contents (or empty on failure). main.cpp installs
    // one that searches the source file's directory + ./stdlib.
    using IncludeResolver = std::function<std::string(const std::string&)>;
    void set_include_resolver(IncludeResolver resolver) {
        include_resolver_ = std::move(resolver);
    }

    // Library resolution for `#include Alias = <lib.module>`: receives the
    // library name and dotted module path, returns the header's source and
    // fills *version from the library's library.conf (or empty on failure).
    // main.cpp installs one that searches ./stdlib, $DEMI_LIBRARY_PATH and
    // ~/.local/lib/demi/libraries.
    using LibraryResolver = std::function<std::string(
        const std::string& library, const std::string& module_path, std::string* version)>;
    void set_library_resolver(LibraryResolver resolver) {
        library_resolver_ = std::move(resolver);
    }

private:
    std::vector<Token> tokens_;
    size_t pos_;
    bool suppress_struct_literal_ = false; // for-in iterable context: `ident {` is a block, not a struct literal
    std::vector<std::string> errors_;

    // Token navigation
    const Token& peek() const;
    const Token& peek_next() const;
    const Token& advance();
    const Token& previous() const;
    bool is_at_end() const;
    bool check(TokenType type) const;
    bool match(TokenType type);
    bool match_any(std::initializer_list<TokenType> types);
    Token consume_ident_like(const std::string& error_msg);
    Token consume(TokenType type, const std::string& error_msg);
    void synchronize();  // panic mode recovery

    // Active program-level namespace prefix ("Ns." when inside
    // `namespace Ns { ... }`), applied to function/class/struct names.
    std::string namespace_prefix_;

    // Types parsed from the current header (type/struct/class decls) —
    // parse_hash_include moves them into the module's struct list.
    std::vector<std::unique_ptr<DemiStruct>> header_types_out_;
    // Function DEFINITIONS parsed from the current header — parse_hash_include
    // moves them into the module's function list.
    std::vector<std::unique_ptr<DemiFunction>> header_fns_out_;

    // Pending [dynamic] / [override] attributes, captured by
    // parse_attributes() and consumed by parse_function().
    bool pending_is_dynamic_ = false;
    bool pending_is_override_ = false;
    std::string pending_extern_library_;

    // [dynamic] / [override] / [dynamic(lib)] before a function
    // declaration. Attributes stack across declaration contexts: each
    // declaration context (program, namespace, class body) calls this
    // before dispatching to `pub`/`fn`.
    void parse_attributes();

    // Include resolution (see set_include_resolver)
    IncludeResolver include_resolver_;
    LibraryResolver library_resolver_;
    std::vector<std::string> included_files_;  // cycle guard

    // Declarations
    void parse_import(DemiModule& mod);
    void parse_include(DemiModule& mod, int depth);
    void parse_hash_include(DemiModule& mod, int depth);
    void parse_namespace(DemiModule& mod);
    // Program-level namespace: `namespace N { fn f() {} }` prefixes every
    // contained item's name (N.f) so calls resolve as N.f(...).
    void parse_program_namespace(DemiModule& mod);
    // `class C { fields; methods; }` — a DemiStruct with is_class set.
    std::unique_ptr<DemiStruct> parse_class(bool is_pub);
    // `type T { field: <i32>; ... }` — a data-only type (fields, no
    // methods); identical to a struct after parsing.
    std::unique_ptr<DemiStruct> parse_type_decl(bool is_pub);
    // Header-body parser: namespace blocks + bodyless fn declarations
    std::vector<std::unique_ptr<DemiExternFunction>> parse_header();
    std::unique_ptr<DemiExternFunction> parse_extern_fn(const std::string& ns_prefix);
    std::unique_ptr<DemiFunction> parse_function(bool is_pub);
    std::unique_ptr<DemiStruct> parse_struct(bool is_pub);
    std::unique_ptr<DemiEnum> parse_enum(bool is_pub);
    std::pair<std::string, std::unique_ptr<DemiType>> parse_param();
    std::unique_ptr<DemiType> parse_type();
    std::unique_ptr<DemiType> parse_type_suffix(std::unique_ptr<DemiType> base);

    // True when an identifier names a primitive alias (int, long, float,
    // size_t, int32_t, ...). Multi-word forms start with these words too.
    static bool is_primitive_alias(const std::string& name);
    // Normalize a primitive alias to its canonical type name: int → i32,
    // long → i64, float → f32, size_t → u64, ... Unaliased names pass
    // through (char stays char, string stays string).
    static std::string canonical_type_name(const std::string& alias);

    // Statements
    std::unique_ptr<DemiStmt> parse_statement();
    std::unique_ptr<DemiStmt> parse_block();
    std::unique_ptr<DemiStmt> parse_let();
    std::unique_ptr<DemiStmt> parse_if();
    std::unique_ptr<DemiStmt> parse_while();
    std::unique_ptr<DemiStmt> parse_for();
    std::unique_ptr<DemiStmt> parse_return();
    std::unique_ptr<DemiExpr> parse_format_string(const std::string& raw);
    std::unique_ptr<DemiStmt> parse_throw();
    std::unique_ptr<DemiStmt> parse_try();
    void parse_exception_def(DemiModule& mod);
    std::unique_ptr<DemiStmt> parse_asm_block();
    std::unique_ptr<DemiStmt> parse_register_write();
    std::unique_ptr<DemiStmt> parse_expr_stmt();

    // Expressions (Pratt parser)
    std::unique_ptr<DemiExpr> parse_expression();
    std::unique_ptr<DemiExpr> parse_precedence(int min_precedence);
    std::unique_ptr<DemiExpr> parse_primary();
    std::unique_ptr<DemiExpr> parse_struct_literal(const std::string& name);
    std::unique_ptr<DemiExpr> parse_struct_literal_fields(std::unique_ptr<DemiExpr> expr);
    std::unique_ptr<DemiExpr> parse_array_literal();

    // RL-001/RL-002: parenthesized expressions recurse through
    // parse_precedence -> parse_primary -> parse_expression. Deep nesting
    // exhausts the host stack (crash measured at ~6k parens). Cap depth.
    static constexpr int kMaxExpressionDepth = 1000;
    int expression_depth_ = 0;

    // Pratt parser helpers
    struct ParseRule {
        std::function<std::unique_ptr<DemiExpr>()> prefix;
        std::function<std::unique_ptr<DemiExpr>(std::unique_ptr<DemiExpr>)> infix;
        int precedence;
    };
    ParseRule get_rule(TokenType type);
    
    // Precedence levels
    public:
    enum Precedence {
        PREC_NONE = 0,
        PREC_ASSIGNMENT = 1,
        PREC_OR = 2,
        PREC_AND = 3,
        PREC_EQUALITY = 4,
        PREC_COMPARISON = 5,
        PREC_BIT_OR = 6,
        PREC_BIT_XOR = 7,
        PREC_BIT_AND = 8,
        PREC_SHIFT = 9,
        PREC_TERM = 10,
        PREC_FACTOR = 11,
        PREC_UNARY = 12,
        PREC_POSTFIX = 13,
        PREC_PRIMARY = 14
    };
    private:
};

} // namespace DemiLanguage
