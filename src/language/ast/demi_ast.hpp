#pragma once
#include "../token.hpp"
#include <memory>
#include <string>
#include <vector>
#include <variant>

namespace DemiLanguage {

// Forward declarations
struct DemiExpr;
struct DemiStmt;
struct DemiType;
struct DemiFunction;
struct DemiModule;

// === Types ===

enum class TypeKind { Primitive, Pointer, Array, Slice, Struct, Enum, Void };

struct DemiType {
    TypeKind kind;
    std::string name;
    std::unique_ptr<DemiType> inner;

    explicit DemiType(TypeKind k = TypeKind::Primitive, std::string n = "")
        : kind(k), name(std::move(n)) {}
    
    // Copy constructor (deep copy inner pointer)
    DemiType(const DemiType& other)
        : kind(other.kind), name(other.name),
          inner(other.inner ? std::make_unique<DemiType>(*other.inner) : nullptr) {}
    
    // Copy assignment
    DemiType& operator=(const DemiType& other) {
        if (this != &other) {
            kind = other.kind;
            name = other.name;
            inner = other.inner ? std::make_unique<DemiType>(*other.inner) : nullptr;
        }
        return *this;
    }
    
    // Move constructor and assignment (default)
    DemiType(DemiType&&) = default;
    DemiType& operator=(DemiType&&) = default;
};

// === Expressions ===

enum class BinaryOp {
    Add, Sub, Mul, Div, Mod,
    Eq, Ne, Lt, Gt, Le, Ge,
    And, Or,
    BitAnd, BitOr, BitXor,
    Shl, Shr
};

enum class UnaryOp { Neg, Not, Ref, Deref, Intrinsic };

struct DemiExpr {
    enum class Kind {
        LiteralInt, LiteralFloat, LiteralString, LiteralChar,
        LiteralBool, LiteralNull, LiteralArray,
        Identifier, Binary, Unary, Call, Index,
        Member, StructLiteral, FieldInit, Cast,
        RegisterRead,
        FormatString  // `text !{expr}` — fmt_parts hold chunks + exprs
    };

    Kind kind;
    size_t line = 0;    // 1-based source position (0 = unknown); stamped by
    size_t column = 0;  // the parser for diagnostics.
    // Builtin-type method calls (a.len() on a string): the semantic pass
    // sets this to the canonical dispatch name ("string.len"); the codegen
    // routes the call as an extern with the receiver as argument 0.
    std::string builtin_method;
    std::unique_ptr<DemiType> expr_type; // inferred by semantic analysis

    // LiteralInt
    std::string literal;  // raw text
    int64_t int_value = 0;
    double float_value = 0.0;
    bool bool_value = false;

    // Binary
    BinaryOp bin_op;
    std::unique_ptr<DemiExpr> left;
    std::unique_ptr<DemiExpr> right;

    // Unary
    UnaryOp unary_op;
    std::unique_ptr<DemiExpr> operand;

    // Call/Index/Member
    std::vector<std::unique_ptr<DemiExpr>> args;

    // FormatString: ordered parts — a literal chunk (text in fmt_texts) or
    // an interpolated expression (owned in fmt_parts). is_literal picks.
    std::vector<std::pair<bool, std::unique_ptr<DemiExpr>>> fmt_parts;
    std::vector<std::string> fmt_texts;
    // Named-argument names, parallel to `args` (empty string = positional).
    // Only Exception(...) accepts them today (name/id/reason/resolution);
    // the constructor maps each name to its canonical field slot.
    std::vector<std::string> arg_names;

    // StructLiteral
    std::string struct_name;
    std::vector<std::pair<std::string, std::unique_ptr<DemiExpr>>> fields;

    DemiExpr() = default;

    static std::unique_ptr<DemiExpr> make_literal_int(int64_t v, const std::string& raw) {
        auto e = std::make_unique<DemiExpr>();
        e->kind = Kind::LiteralInt; e->int_value = v; e->literal = raw;
        return e;
    }
    static std::unique_ptr<DemiExpr> make_literal_float(double v, const std::string& raw) {
        auto e = std::make_unique<DemiExpr>();
        e->kind = Kind::LiteralFloat; e->float_value = v; e->literal = raw;
        return e;
    }
    // `text !{expr}` — chunks + interpolations, in source order.
    static std::unique_ptr<DemiExpr> make_format_string(
            std::vector<std::pair<bool, std::unique_ptr<DemiExpr>>> parts,
            std::vector<std::string> texts) {
        auto e = std::make_unique<DemiExpr>();
        e->kind = Kind::FormatString;
        e->fmt_parts = std::move(parts);
        e->fmt_texts = std::move(texts);
        return e;
    }
    static std::unique_ptr<DemiExpr> make_literal_string(const std::string& v) {
        auto e = std::make_unique<DemiExpr>();
        e->kind = Kind::LiteralString; e->literal = v;
        return e;
    }
    static std::unique_ptr<DemiExpr> make_literal_char(char v) {
        auto e = std::make_unique<DemiExpr>();
        e->kind = Kind::LiteralChar; e->int_value = static_cast<int64_t>(static_cast<unsigned char>(v));
        return e;
    }
    static std::unique_ptr<DemiExpr> make_literal_bool(bool v) {
        auto e = std::make_unique<DemiExpr>();
        e->kind = Kind::LiteralBool; e->bool_value = v;
        return e;
    }
    static std::unique_ptr<DemiExpr> make_identifier(const std::string& name) {
        auto e = std::make_unique<DemiExpr>();
        e->kind = Kind::Identifier; e->literal = name;
        return e;
    }
    static std::unique_ptr<DemiExpr> make_binary(BinaryOp op, std::unique_ptr<DemiExpr> l, std::unique_ptr<DemiExpr> r) {
        auto e = std::make_unique<DemiExpr>();
        e->kind = Kind::Binary; e->bin_op = op; e->left = std::move(l); e->right = std::move(r);
        return e;
    }
    static std::unique_ptr<DemiExpr> make_call(std::unique_ptr<DemiExpr> callee, std::vector<std::unique_ptr<DemiExpr>> a) {
        auto e = std::make_unique<DemiExpr>();
        e->kind = Kind::Call; e->left = std::move(callee); e->args = std::move(a);
        return e;
    }
};

// === Statements ===

enum class StmtKind {
    Let, Assign, If, While, For, ForIn, Return, Expr, Block, AsmBlock, RegisterWrite,
    Throw,   // throw Exception(...); — raise the exception object in expr
    Try      // try { body } catch (e) { handler }
};

struct DemiStmt {
    StmtKind kind;
    size_t line = 0;    // 1-based source position (0 = unknown); stamped by
    size_t column = 0;  // the parser for diagnostics.

    // Let: name, type_annot, initializer, is_mut
    std::string var_name;
    std::unique_ptr<DemiType> var_type;
    std::unique_ptr<DemiExpr> var_init;
    bool is_mut = false;

    // If: condition, then_body, else_ifs (condition+body pairs), else_body
    std::vector<std::unique_ptr<DemiStmt>> body; // for Block, If branches, While body, etc.

    // Return
    std::unique_ptr<DemiExpr> return_expr;

    // Assign: target, value
    std::unique_ptr<DemiExpr> assign_target;
    std::unique_ptr<DemiExpr> assign_value;

    // For: init, cond, step
    std::unique_ptr<DemiStmt> for_init;
    std::unique_ptr<DemiExpr> for_cond;
    std::unique_ptr<DemiStmt> for_step;

    // ForIn: iterator name, iterable expr
    std::string forin_var;

    // Throw: the exception object expression (Exception(...) call or
    // a variable holding one).
    std::unique_ptr<DemiExpr> throw_expr;

    // Try: catch variable name. body = try block; the catch block lives
    // in body[0] when present (body holds only the try statements).
    std::string catch_var;
    std::vector<std::unique_ptr<DemiStmt>> catch_body;

    // Asm: raw tokens or string
    std::string asm_code;

    DemiStmt() = default;

    static std::unique_ptr<DemiStmt> make_let(std::string name, std::unique_ptr<DemiType> ty,
                                               std::unique_ptr<DemiExpr> init, bool mut) {
        auto s = std::make_unique<DemiStmt>();
        s->kind = StmtKind::Let; s->var_name = std::move(name);
        s->var_type = std::move(ty); s->var_init = std::move(init); s->is_mut = mut;
        return s;
    }
    static std::unique_ptr<DemiStmt> make_return(std::unique_ptr<DemiExpr> expr) {
        auto s = std::make_unique<DemiStmt>();
        s->kind = StmtKind::Return; s->return_expr = std::move(expr);
        return s;
    }
    static std::unique_ptr<DemiStmt> make_block(std::vector<std::unique_ptr<DemiStmt>> stmts) {
        auto s = std::make_unique<DemiStmt>();
        s->kind = StmtKind::Block; s->body = std::move(stmts);
        return s;
    }
    static std::unique_ptr<DemiStmt> make_throw(std::unique_ptr<DemiExpr> expr) {
        auto s = std::make_unique<DemiStmt>();
        s->kind = StmtKind::Throw; s->throw_expr = std::move(expr);
        return s;
    }
    // try { body } catch (var) { catch_body }
    static std::unique_ptr<DemiStmt> make_try(std::vector<std::unique_ptr<DemiStmt>> try_body,
                                              std::string var,
                                              std::vector<std::unique_ptr<DemiStmt>> handler_body) {
        auto s = std::make_unique<DemiStmt>();
        s->kind = StmtKind::Try;
        s->body = std::move(try_body);
        s->catch_var = std::move(var);
        s->catch_body = std::move(handler_body);
        return s;
    }
    static std::unique_ptr<DemiStmt> make_expr(std::unique_ptr<DemiExpr> e) {
        auto s = std::make_unique<DemiStmt>();
        s->kind = StmtKind::Expr; s->return_expr = std::move(e);
        return s;
    }
};

// === Functions ===

struct DemiFunction {
    std::string name;
    size_t line = 0;    // 1-based source position (0 = unknown)
    size_t column = 0;
    std::vector<std::pair<std::string, std::unique_ptr<DemiType>>> params;
    std::unique_ptr<DemiType> return_type;
    std::vector<std::unique_ptr<DemiStmt>> body;
    bool is_public = false;
    // [dynamic] / [override] attributes:
    //   [dynamic] fn f { body }   — replaceable default implementation
    //   [dynamic] fn f;           — extern bound to a shared object at
    //                               load time (extern_library names it)
    //   [override] fn f { body }  — replaces the [dynamic] base's body
    bool is_dynamic = false;
    bool is_override = false;
    bool has_body = false;
    std::string extern_library;   // [dynamic(lib)] — owning shared object
};

// === Struct ===

struct DemiStruct {
    std::string name;
    size_t line = 0;    // 1-based source position (0 = unknown)
    size_t column = 0;
    // Fields with visibility (classes default private; structs public).
    std::vector<std::tuple<std::string, std::unique_ptr<DemiType>, bool>> fields; // name, type, is_public
    bool is_public = false;
    // Class support: a `class` declaration is a DemiStruct with methods.
    // Methods are DemiFunctions named "ClassName.method"; `self` binds the
    // instance address as the implicit first parameter.
    std::vector<std::unique_ptr<struct DemiFunction>> methods;
    bool is_class = false;
};

// === Enum ===

struct DemiEnum {
    std::string name;
    std::vector<std::pair<std::string, std::unique_ptr<DemiType>>> variants; // name + optional payload type
    bool is_public = false;
};

// === Extern function ===
// A function declared by a .demh header: signature only, implemented in the
// stdlib shared object. `name` is the dotted namespace path ("console.print");
// `symbol` is the native export name ("console_print").

struct DemiExternFunction {
    std::string name;      // dotted path, e.g. "console.print"
    std::string symbol;    // native export name, e.g. "console_print"
    std::string library;   // owning library name (empty = file include with
                           // no library backend — declarations only)
    size_t line = 0;       // 1-based source position (0 = unknown)
    size_t column = 0;
    std::vector<std::pair<std::string, std::unique_ptr<DemiType>>> params;
    std::unique_ptr<DemiType> return_type;
};

// One resolved #include directive:
//   #include Console = <stdlib.io.console>   (library module)
//   #include Config = ("config/app.demh")    (standalone header file)
struct DemiLibraryInclude {
    std::string alias;        // code-facing prefix: Console.println(...)
    std::string library;      // library_name from library.conf (module form)
    std::string module_path;  // dotted module path: io.console (module form)
    std::string file_path;    // header file (file form)
    bool is_file = false;
    // Metadata read from the library's library.conf (module form only)
    std::string library_version;
};

// === Module ===

struct DemiModule {
    std::string name;
    std::vector<std::string> imports;
    std::vector<std::unique_ptr<DemiFunction>> functions;
    std::vector<std::unique_ptr<DemiStruct>> structs;
    std::vector<std::unique_ptr<DemiEnum>> enums;
    // #defineException declarations: custom exception types with failsafe
    // bodies. Order defines the type_tag (first declaration = 1).
    std::vector<std::unique_ptr<DemiFunction>> exception_types;
    // Functions declared through #include'd library headers. Order defines
    // the EXTCALL id. `name` carries the alias-dotted path the program
    // writes (Console.println); `symbol` is the library's native export
    // (console_print); `library` names the owning library for .so loading.
    std::vector<std::unique_ptr<DemiExternFunction>> extern_functions;
    // The resolved #include directives, for diagnostics and metadata.
    std::vector<DemiLibraryInclude> library_includes;
};

} // namespace DemiLanguage
