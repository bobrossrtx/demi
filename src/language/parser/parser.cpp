#include "parser.hpp"
#include "../codegen/library_manager.hpp"
#include "../../config.hpp"
#include "../lexer/lexer.hpp"
#include <algorithm>
#include <functional>
#include <stdexcept>
#include <sstream>
#include <fstream>
#include <sstream>
#include <filesystem>

namespace DemiLanguage {

Parser::Parser(std::vector<Token> tokens)
    : tokens_(std::move(tokens)), pos_(0) {}

// === Token navigation ===
const Token& Parser::peek() const { return tokens_[pos_]; }
const Token& Parser::peek_next() const { return tokens_[pos_ + 1]; }
const Token& Parser::advance() { return tokens_[pos_++]; }
const Token& Parser::previous() const { return tokens_[pos_ - 1]; }
bool Parser::is_at_end() const { return peek().type == TokenType::END_OF_FILE; }
bool Parser::check(TokenType type) const { return peek().type == type; }
bool Parser::match(TokenType type) {
    if (check(type)) { advance(); return true; }
    return false;
}
bool Parser::match_any(std::initializer_list<TokenType> types) {
    for (auto t : types) if (check(t)) { advance(); return true; }
    return false;
}

Token Parser::consume_ident_like(const std::string& error_msg) {
    // Identifiers plus keyword tokens that the stdlib headers use as names
    // (sys.alloc, sys.free).
    if (check(TokenType::IDENTIFIER) || check(TokenType::KW_ALLOC) ||
        check(TokenType::KW_FREE)) {
        return advance();
    }
    std::stringstream ss;
    ss << error_msg << " at line " << peek().line << ":" << peek().column
       << " (got '" << peek().lexeme << "')";
    errors_.push_back(ss.str());
    return peek();
}

Token Parser::consume(TokenType type, const std::string& error_msg) {
    if (check(type)) return advance();
    std::stringstream ss;
    ss << error_msg << " at line " << peek().line << ":" << peek().column
       << " (got '" << peek().lexeme << "')";
    errors_.push_back(ss.str());
    return peek(); // return current token so parsing can continue
}

void Parser::synchronize() {
    advance();
    while (!is_at_end()) {
        if (previous().type == TokenType::OP_SEMI) return;
        switch (peek().type) {
            case TokenType::KW_FN:
            case TokenType::KW_LET:
            case TokenType::KW_IF:
            case TokenType::KW_WHILE:
            case TokenType::KW_FOR:
            case TokenType::KW_RETURN:
            case TokenType::KW_STRUCT:
            case TokenType::KW_ENUM:
            case TokenType::KW_IMPORT:
            case TokenType::KW_PUB:
                return;
            default: break;
        }
        advance();
    }
}

// === Module ===

std::unique_ptr<DemiModule> Parser::parse() {
    auto mod = std::make_unique<DemiModule>();
    while (!is_at_end()) {
        try {
            parse_attributes();
            if (match(TokenType::KW_IMPORT)) {
                parse_import(*mod);
            } else if (match(TokenType::DELIM_HASH)) {
                if (check(TokenType::IDENTIFIER) && peek().lexeme == "defineException") {
                    advance(); // consume 'defineException'
                    parse_exception_def(*mod);
                } else {
                    parse_hash_include(*mod, 0);
                }
            } else if (match(TokenType::KW_NAMESPACE)) {
                parse_program_namespace(*mod);
            } else if (match(TokenType::KW_PUB)) {
                if (check(TokenType::KW_FN))
                    mod->functions.push_back(parse_function(true));
                else if (check(TokenType::KW_STRUCT))
                    mod->structs.push_back(parse_struct(true));
                else if (check(TokenType::KW_CLASS))
                    mod->structs.push_back(parse_class(true));
                else if (check(TokenType::KW_ENUM))
                    mod->enums.push_back(parse_enum(true));
                else {
                    errors_.push_back("Expected fn/struct/enum after pub at line "
                                      + std::to_string(peek().line) + ":" + std::to_string(peek().column)
                                      + " (got '" + peek().lexeme + "')");
                    synchronize();
                }
            } else if (check(TokenType::KW_FN)) {
                mod->functions.push_back(parse_function(false));
            } else if (check(TokenType::KW_STRUCT)) {
                mod->structs.push_back(parse_struct(false));
            } else if (check(TokenType::KW_CLASS)) {
                mod->structs.push_back(parse_class(false));
            } else if (check(TokenType::KW_TYPE)) {
                mod->structs.push_back(parse_type_decl(false));
            } else if (check(TokenType::KW_ENUM)) {
                mod->enums.push_back(parse_enum(false));
            } else {
                errors_.push_back("Unexpected token " + std::string(token_type_name(peek().type))
                                  + " '" + peek().lexeme + "' at line "
                                  + std::to_string(peek().line) + ":" + std::to_string(peek().column));
                advance();
            }
        } catch (const std::runtime_error&) {
            synchronize();
        }
    }
    // Class methods are functions: hoist them into the module function
    // list so semantic/codegen treat them like any other function. Their
    // names are already "Class.method".
    for (auto& st : mod->structs) {
        for (auto& method : st->methods) {
            if (method) mod->functions.push_back(std::move(method));
        }
        st->methods.clear();
    }
    return mod;
}

void Parser::parse_import(DemiModule& mod) {
    Token str = consume(TokenType::LIT_STRING, "Expected string after import");
    mod.imports.push_back(str.string_value);
    consume(TokenType::OP_SEMI, "Expected ';' after import");
}

// #defineException Name(param: type, ...) { failsafe body }
// Declares a custom exception type. The body is the user's failsafe: it
// runs when an exception of this type escapes uncaught (data-shutdown
// handlers etc.). The body compiles into a hidden VM function named
// "__exception_failsafe_<Name>" whose parameters are the declared ones.
// The declaration order assigns the type tag (first = 1).
void Parser::parse_exception_def(DemiModule& mod) {
    Token name = consume(TokenType::IDENTIFIER, "Expected exception type name after defineException");
    auto fn = std::make_unique<DemiFunction>();
    fn->name = "__exception_failsafe_" + name.lexeme;
    fn->is_public = false;
    fn->has_body = true;
    consume(TokenType::DELIM_LPAREN, "Expected '(' after exception type name");
    if (!check(TokenType::DELIM_RPAREN)) {
        do {
            Token pname = consume(TokenType::IDENTIFIER, "Expected parameter name");
            consume(TokenType::OP_COLON, "Expected ':' after parameter name");
            auto ptype = parse_type();
            fn->params.emplace_back(pname.lexeme, std::move(ptype));
        } while (match(TokenType::OP_COMMA));
    }
    consume(TokenType::DELIM_RPAREN, "Expected ')' after parameters");
    auto body_block = parse_block();   // consumes '{' itself
    if (body_block) fn->body = std::move(body_block->body);
    mod.exception_types.push_back(std::move(fn));
}

// include "name.demh"; — parse a header file and collect its declarations.
// The header's functions become extern (stdlib) functions with dotted
// namespace paths ("console.print") and native export symbols
// ("console_print"). Includes nest: a header may include others; a cycle
// guard prevents re-entry.
// #include Alias = <library.module.path>   — installed library module
// #include Alias = ("path/to/header.demh") — standalone header file
// The alias becomes the code-facing prefix for everything the header
// declares: a header namespace `console` with alias `Console` is called as
// Console.println(...) and dispatched to the console_print export.
void Parser::parse_hash_include(DemiModule& mod, int depth) {
    if (depth > 8) {
        errors_.push_back("#include nesting too deep (possible include cycle) at line "
                          + std::to_string(peek().line) + ":" + std::to_string(peek().column));
        synchronize();
        return;
    }
    consume(TokenType::KW_INCLUDE, "Expected 'include' after '#'");
    Token alias = consume(TokenType::IDENTIFIER, "Expected alias name after #include");
    consume(TokenType::OP_ASSIGN, "Expected '=' after alias name");

    DemiLibraryInclude inc;
    inc.alias = alias.lexeme;

    std::string source;
    if (match(TokenType::OP_LT)) {
        // Library module: <library.module.path>
        inc.library = consume(TokenType::IDENTIFIER, "Expected library name in <...>").lexeme;
        while (match(TokenType::OP_DOT)) {
            if (!inc.module_path.empty()) inc.module_path += ".";
            inc.module_path += consume_ident_like("Expected module path segment after '.'").lexeme;
        }
        consume(TokenType::OP_GT, "Expected '>' to close the module path");
        match(TokenType::OP_SEMI);  // trailing ';' optional
        inc.is_file = false;
        if (!library_resolver_) {
            errors_.push_back("#include <" + inc.library + "." + inc.module_path + "> failed: no library resolver installed at line "
                              + std::to_string(alias.line) + ":" + std::to_string(alias.column));
            return;
        }
        source = library_resolver_(inc.library, inc.module_path, &inc.library_version);
        if (source.empty()) {
            errors_.push_back("#include <" + inc.library + "." + inc.module_path + "> failed: library module not found at line "
                              + std::to_string(alias.line) + ":" + std::to_string(alias.column));
            return;
        }
    } else if (match(TokenType::DELIM_LPAREN)) {
        // File form: ("path/to/header.demh")
        Token str = consume(TokenType::LIT_STRING, "Expected header path string");
        consume(TokenType::DELIM_RPAREN, "Expected ')' after header path");
        match(TokenType::OP_SEMI);  // trailing ';' optional
        inc.is_file = true;
        inc.file_path = str.string_value;
        // If the header's directory carries a library.conf, bind the
        // declarations to that library so the engine can load its native
        // shared object. Otherwise they are declarations-only.
        {
            std::vector<std::filesystem::path> candidates;
            candidates.emplace_back(str.string_value);
            if (!Config::assembly_file.empty()) {
                candidates.emplace_back(
                    std::filesystem::path(Config::assembly_file).parent_path() / str.string_value);
            }
            // The header may sit in a module subdirectory (e.g. stdlib/io/)
            // while library.conf lives at the library root — walk up a few
            // levels to find it.
            for (const auto& header : candidates) {
                std::filesystem::path dir = header.parent_path();
                for (int up = 0; up < 4 && !dir.empty(); ++up) {
                    auto conf = read_library_conf((dir / "library.conf").string());
                    if (conf) {
                        inc.library = conf->name;
                        inc.library_version = conf->version;
                        break;
                    }
                    dir = dir.parent_path();
                }
                if (!inc.library.empty()) break;
            }

        }
        if (!include_resolver_) {
            errors_.push_back("#include (\"" + str.string_value + "\") failed: no include resolver installed at line "
                              + std::to_string(alias.line) + ":" + std::to_string(alias.column));
            return;
        }
        source = include_resolver_(str.string_value);
        if (source.empty()) {
            errors_.push_back("#include (\"" + str.string_value + "\") failed: file not found or empty at line "
                              + std::to_string(alias.line) + ":" + std::to_string(alias.column));
            return;
        }
    } else {
        errors_.push_back("Expected <library.module> or (\"path\") after '=' in #include at line "
                          + std::to_string(peek().line) + ":" + std::to_string(peek().column));
        synchronize();
        return;
    }

    // C-header semantics: each header is processed once per module.
    std::string dedup_key = inc.is_file ? inc.file_path : (inc.library + "/" + inc.module_path);
    if (std::find(included_files_.begin(), included_files_.end(), dedup_key)
        != included_files_.end()) {
        return;
    }
    included_files_.push_back(dedup_key);

    Lexer lexer(source);
    auto toks = lexer.tokenize();
    if (lexer.has_errors()) {
        for (auto& e : lexer.get_errors()) errors_.push_back("include lexer: " + e);
        return;
    }
    Parser sub(std::move(toks));
    sub.set_include_resolver(include_resolver_);
    sub.set_library_resolver(library_resolver_);
    sub.included_files_ = included_files_;
    auto header = sub.parse_header();
    for (auto& e : sub.errors_) errors_.push_back("include parse: " + e);
    // Types from the header keep their declared names (they are
    // program-side types, not library exports).
    for (auto& st : sub.header_types_out_) {
        if (st) mod.structs.push_back(std::move(st));
    }
    sub.header_types_out_.clear();
    // Function definitions from the header compile like normal functions.
    for (auto& fn : sub.header_fns_out_) {
        if (fn) mod.functions.push_back(std::move(fn));
    }
    sub.header_fns_out_.clear();

    // Rewrite declarations under the alias: the header's namespace path is
    // internal to the library; the program only ever sees alias.method.
    // The native export symbol keeps the library's own naming.
    for (auto& fn : header) {
        // The declared name is "ns.method" (ns may itself be dotted, e.g.
        // "crypto.hash.crc32"). The program sees alias.<rest of ns>.method:
        // the alias replaces only the FIRST namespace segment, so a
        // sub-namespace like crypto.hash stays visible under the alias.
        // Declared name = "ns.method" where ns may be multi-segment
        // (io.console.print). The alias replaces the ENTIRE namespace:
        // <stdlib.io> alias Console -> Console.print.
        std::string method = fn->name;
        size_t last_dot = method.rfind('.');
        if (last_dot != std::string::npos) {
            method = method.substr(last_dot + 1);   // the bare fn name
        }
        fn->name = inc.alias + "." + method;
        fn->library = inc.library;  // empty = declarations-only (no native)
        mod.extern_functions.push_back(std::move(fn));
    }
    mod.library_includes.push_back(std::move(inc));
}

// Parse a header body: only namespace blocks and bodyless fn declarations
// are legal. Returns the collected extern functions.
std::vector<std::unique_ptr<DemiExternFunction>> Parser::parse_header() {
    std::vector<std::unique_ptr<DemiExternFunction>> out;
    while (!is_at_end()) {
        try {
            if (match(TokenType::KW_NAMESPACE)) {
                Token name = consume(TokenType::IDENTIFIER, "Expected namespace name");
                // Dotted namespace names: namespace memory.block { ... } —
                // the prefix composes, so fns become memory.block.copy etc.
                while (match(TokenType::OP_DOT)) {
                    name.lexeme += ".";
                    name.lexeme += consume_ident_like("Expected namespace segment after '.'").lexeme;
                }
                consume(TokenType::DELIM_LBRACE, "Expected '{' after namespace name");
                while (!check(TokenType::DELIM_RBRACE) && !is_at_end()) {
                    size_t stmt_start = pos_;
                    bool pub_kw = match(TokenType::KW_PUB);
                    // Types inside header namespaces: prefixed with the ns.
                    if (check(TokenType::KW_TYPE)) {
                        auto st = parse_type_decl(false);
                        if (st) {
                            st->name = name.lexeme + "." + st->name;
                            header_types_out_.push_back(std::move(st));
                        }
                        continue;
                    }
                    if (check(TokenType::KW_STRUCT)) {
                        auto st = parse_struct(false);
                        if (st) {
                            st->name = name.lexeme + "." + st->name;
                            header_types_out_.push_back(std::move(st));
                        }
                        continue;
                    }
                    if (check(TokenType::KW_CLASS)) {
                        auto st = parse_class(false);
                        if (st) {
                            // The class + its methods move under the header's
                            // namespace; the implicit self parameter's type
                            // follows the class name.
                            st->name = name.lexeme + "." + st->name;
                            for (auto& m : st->methods) {
                                if (!m) continue;
                                m->name = name.lexeme + "." + m->name;
                                if (!m->params.empty() && m->params[0].first == "self" && m->params[0].second) {
                                    if (getenv("DASM_SIZE_DEBUG"))
                                        fprintf(stderr, "[cls-fix] %s self-type %s -> %s\n", m->name.c_str(),
                                                m->params[0].second->name.c_str(), st->name.c_str());
                                    m->params[0].second = std::make_unique<DemiType>(TypeKind::Struct, st->name);
                                }
                            }
                            header_types_out_.push_back(std::move(st));
                        }
                        continue;
                    }
                    if (match(TokenType::KW_FN)) {
                        // fn inside a namespace: a bodyless declaration
                        // (fn f(...) -> T;) or a definition (fn f(...) { }).
                        // parse_extern_fn stops right before a body brace;
                        // if a '{' follows, roll back and parse as a full
                        // definition via parse_function.
                        size_t err_snapshot = errors_.size();
                        auto fn = std::unique_ptr<DemiExternFunction>();
                        bool is_def = false;
                        try {
                            fn = parse_extern_fn(name.lexeme);
                            is_def = fn && check(TokenType::DELIM_LBRACE);
                        } catch (const std::runtime_error&) {
                            is_def = true;   // the decl parse choked — a body follows
                        }
                        if (is_def) {
                            // Roll back the speculative decl parse: token
                            // position AND the errors it spammed.
                            pos_ = stmt_start;
                            errors_.resize(err_snapshot);
                            pub_kw = match(TokenType::KW_PUB);
                            auto f = parse_function(pub_kw);
                            if (f) {
                                f->name = name.lexeme + "." + f->name;
                                header_fns_out_.push_back(std::move(f));
                            }
                        } else if (fn) {
                            out.push_back(std::move(fn));
                        } else {
                            synchronize();
                        }
                    } else {
                        errors_.push_back("Only 'fn' declarations are allowed inside a namespace (got '"
                                          + peek().lexeme + "') at line "
                                          + std::to_string(peek().line) + ":" + std::to_string(peek().column));
                        advance();
                    }
                }
                consume(TokenType::DELIM_RBRACE, "Expected '}' to close namespace");
            } else if (check(TokenType::KW_FN)) {
                // A function DEFINITION (with body) in a header: legal —
                // multi-file .dem projects put implementations in headers.
                // The caller (parse_hash_include) reads header_fns_out_.
                advance();
                auto fn = parse_function(false);
                if (fn) header_fns_out_.push_back(std::move(fn));
            } else if (check(TokenType::KW_FN)) {
                // A function DEFINITION (with body) in a header — multi-file
                // .dem projects put implementations in headers. The caller
                // reads header_fns_out_.
                advance();
                auto fn = parse_function(false);
                if (fn) header_fns_out_.push_back(std::move(fn));
            } else if (check(TokenType::KW_TYPE)) {
                header_types_out_.push_back(parse_type_decl(false));
            } else if (check(TokenType::KW_STRUCT)) {
                header_types_out_.push_back(parse_struct(false));
            } else if (check(TokenType::KW_CLASS)) {
                header_types_out_.push_back(parse_class(false));
            } else if (match(TokenType::KW_INCLUDE)) {
                // nested includes are not supported in headers (resolver
                // depth applies to the top-level module)
                errors_.push_back("Nested includes inside headers are not supported at line "
                                  + std::to_string(peek().line) + ":" + std::to_string(peek().column));
                synchronize();
            } else {
                errors_.push_back("Unexpected token in header: '" + peek().lexeme + "' at line "
                                  + std::to_string(peek().line) + ":" + std::to_string(peek().column));
                synchronize();
            }
        } catch (const std::runtime_error&) {
            synchronize();
        }
    }
    return out;
}

// Bodyless function declaration: `fn name(params) -> type;`
// Called with KW_FN already consumed. ns_prefix non-empty → dotted name.
std::unique_ptr<DemiExternFunction> Parser::parse_extern_fn(const std::string& ns_prefix) {
    // Header declarations may use keywords as names (e.g. sys.alloc) —
    // accept those the same way as identifiers.
    Token name = consume_ident_like("Expected function name");
    consume(TokenType::DELIM_LPAREN, "Expected '(' after function name");

    auto fn = std::make_unique<DemiExternFunction>();
    fn->name = ns_prefix.empty() ? name.lexeme : ns_prefix + "." + name.lexeme;
    // Native export symbol: the dotted namespace flattens to underscores
    // (io.console + print -> io_console_print).
    fn->symbol = ns_prefix.empty() ? name.lexeme : ns_prefix + "_" + name.lexeme;
    for (auto& c : fn->symbol) {
        if (c == '.') c = '_';
    }
    fn->line = name.line;
    fn->column = name.column;

    if (!check(TokenType::DELIM_RPAREN)) {
        do {
            fn->params.push_back(parse_param());
        } while (match(TokenType::OP_COMMA));
    }
    consume(TokenType::DELIM_RPAREN, "Expected ')' after parameters");

    if (match(TokenType::OP_ARROW)) {
        fn->return_type = parse_type();
    } else {
        fn->return_type = std::make_unique<DemiType>(TypeKind::Void);
    }
    consume(TokenType::OP_SEMI, "Expected ';' after declaration");
    return fn;
}

// namespace name { ... } at the top level of a regular module is not
// meaningful — headers carry their own parse loop. Skip the block politely.
// [dynamic] / [override] / [dynamic(lib)] attributes before a function
// declaration. Multiple bracket groups accumulate; a later group wins per
// flag. `dynamic` optionally carries a library name for body-less extern
// bindings: [dynamic(mylib)] or [dynamic("path/to/lib.so")].
void Parser::parse_attributes() {
    while (match(TokenType::DELIM_LBRACKET)) {
        Token attr = consume_ident_like("Expected attribute name");
        if (attr.lexeme == "dynamic") {
            pending_is_dynamic_ = true;
            if (match(TokenType::DELIM_LPAREN)) {
                if (check(TokenType::LIT_STRING)) {
                    pending_extern_library_ = advance().string_value;
                } else {
                    pending_extern_library_ = consume_ident_like(
                        "Expected library name or path in [dynamic(...)]").lexeme;
                }
                consume(TokenType::DELIM_RPAREN, "Expected ')' after library");
            }
        } else if (attr.lexeme == "override") {
            pending_is_override_ = true;
        } else {
            errors_.push_back("Unknown attribute '" + attr.lexeme + "' at line "
                              + std::to_string(attr.line) + ":" + std::to_string(attr.column)
                              + " (expected 'dynamic' or 'override')");
        }
        consume(TokenType::DELIM_RBRACKET, "Expected ']' after attribute");
    }
}

// Program-level namespace: `namespace N { fn f() {} class C {} }`. Every
// contained item gets the prefix "N." so calls resolve as N.f(...), and
// nested namespaces compose (N.M.f). Types referenced inside the namespace
// do NOT get the prefix — users write plain type names.
void Parser::parse_program_namespace(DemiModule& mod) {
    Token name = consume(TokenType::IDENTIFIER, "Expected namespace name");
    consume(TokenType::DELIM_LBRACE, "Expected '{' after namespace name");

    const std::string saved = namespace_prefix_;
    namespace_prefix_ += name.lexeme + ".";

    while (!check(TokenType::DELIM_RBRACE) && !is_at_end()) {
        try {
            parse_attributes();
            if (match(TokenType::KW_NAMESPACE)) {
                parse_program_namespace(mod);
            } else if (match(TokenType::KW_PUB)) {
                if (check(TokenType::KW_FN))
                    mod.functions.push_back(parse_function(true));
                else if (check(TokenType::KW_STRUCT))
                    mod.structs.push_back(parse_struct(true));
                else if (check(TokenType::KW_CLASS))
                    mod.structs.push_back(parse_class(true));
                else if (check(TokenType::KW_ENUM))
                    mod.enums.push_back(parse_enum(true));
                else {
                    errors_.push_back("Expected fn/struct/class/enum after pub at line "
                                      + std::to_string(peek().line) + ":" + std::to_string(peek().column)
                                      + " (got '" + peek().lexeme + "')");
                    synchronize();
                }
            } else if (check(TokenType::KW_FN)) {
                mod.functions.push_back(parse_function(false));
            } else if (check(TokenType::KW_STRUCT)) {
                mod.structs.push_back(parse_struct(false));
            } else if (check(TokenType::KW_CLASS)) {
                mod.structs.push_back(parse_class(false));
            } else if (check(TokenType::KW_TYPE)) {
                mod.structs.push_back(parse_type_decl(false));
            } else if (check(TokenType::KW_ENUM)) {
                mod.enums.push_back(parse_enum(false));
            } else {
                errors_.push_back("Unexpected token in namespace: '" + peek().lexeme
                                  + "' at line " + std::to_string(peek().line) + ":"
                                  + std::to_string(peek().column));
                advance();
            }
        } catch (const std::runtime_error&) {
            synchronize();
        }
    }
    consume(TokenType::DELIM_RBRACE, "Expected '}' to close namespace");
    namespace_prefix_ = saved;
}

// `class C { ... }` — fields (default private) + methods (default public).
// Methods become DemiFunctions named "C.method" living in st->methods; the
// codegen moves them into the module function list. `self` is declared
// implicitly inside each method as the instance address.
std::unique_ptr<DemiStruct> Parser::parse_class(bool is_pub) {
    Token class_tok = consume(TokenType::KW_CLASS, "Expected 'class'");
    Token name = consume(TokenType::IDENTIFIER, "Expected class name");
    consume(TokenType::DELIM_LBRACE, "Expected '{' after class name");

    auto st = std::make_unique<DemiStruct>();
    st->name = namespace_prefix_ + name.lexeme;
    st->is_public = is_pub;
    st->is_class = true;
    st->line = class_tok.line;
    st->column = class_tok.column;

    const std::string saved = namespace_prefix_;
    namespace_prefix_ += name.lexeme + ".";

    while (!check(TokenType::DELIM_RBRACE) && !is_at_end()) {
        parse_attributes();
        // Visibility: `pub` (explicit public) or `private` (explicit);
        // fields default private, methods default public.
        bool pub_kw = match(TokenType::KW_PUB);
        bool priv_kw = match(TokenType::KW_PRIVATE);
        bool is_public = pub_kw || (!priv_kw && !check(TokenType::KW_FN));

        if (check(TokenType::KW_FN)) {
            auto method = parse_function(pub_kw);   // methods default public
            // Methods are named Class.method. parse_function already
            // applied the namespace prefix ("sim.init") — strip it and
            // prepend the class name instead ("sim.Entity.init").
            {
                size_t ns_dot = method->name.rfind('.');
                if (ns_dot != std::string::npos) method->name = method->name.substr(ns_dot + 1);
            }
            method->name = st->name + "." + method->name;
            // Implicit `self` parameter: the instance address arrives in R0.
            method->params.insert(method->params.begin(),
                {"self", std::make_unique<DemiType>(TypeKind::Struct, st->name)});
            st->methods.push_back(std::move(method));
        } else if (pub_kw || priv_kw || check(TokenType::IDENTIFIER)) {
            // A field: [pub|private] name : type ;
            Token field_name = consume_ident_like("Expected field name");
            consume(TokenType::OP_COLON, "Expected ':' after field name");
            auto field_type = parse_type();
            consume(TokenType::OP_SEMI, "Expected ';' after field type");
            st->fields.emplace_back(field_name.lexeme, std::move(field_type), is_public);
        } else {
            errors_.push_back("Unexpected token in class body: '" + peek().lexeme
                              + "' at line " + std::to_string(peek().line) + ":"
                              + std::to_string(peek().column));
            advance();
        }
    }
    consume(TokenType::DELIM_RBRACE, "Expected '}' to close class body");
    namespace_prefix_ = saved;
    return st;
}

// === Functions ===

std::unique_ptr<DemiFunction> Parser::parse_function(bool is_pub) {
    Token fn_tok = consume(TokenType::KW_FN, "Expected 'fn'");
    Token name = consume(TokenType::IDENTIFIER, "Expected function name");
    consume(TokenType::DELIM_LPAREN, "Expected '(' after function name");
    
    auto func = std::make_unique<DemiFunction>();
    func->name = namespace_prefix_ + name.lexeme;
    func->is_public = is_pub;
    func->line = fn_tok.line;
    func->column = fn_tok.column;
    func->is_dynamic = pending_is_dynamic_;
    func->is_override = pending_is_override_;
    func->extern_library = pending_extern_library_;
    pending_is_dynamic_ = false;
    pending_is_override_ = false;
    pending_extern_library_.clear();
    
    // Parameters
    if (!check(TokenType::DELIM_RPAREN)) {
        do {
            func->params.push_back(parse_param());
        } while (match(TokenType::OP_COMMA));
    }
    consume(TokenType::DELIM_RPAREN, "Expected ')' after parameters");
    
    // Return type
    if (match(TokenType::OP_ARROW)) {
        func->return_type = parse_type();
    } else {
        func->return_type = std::make_unique<DemiType>(TypeKind::Void);
    }
    
    // [dynamic] functions may be body-less (`fn f(...);`) — an extern
    // bound to a shared object at load time.
    if (func->is_dynamic && check(TokenType::OP_SEMI)) {
        advance();
        func->has_body = false;
        return func;
    }
    func->body.push_back(parse_block());
    func->has_body = true;
    return func;
}

std::pair<std::string, std::unique_ptr<DemiType>> Parser::parse_param() {
    Token name = consume(TokenType::IDENTIFIER, "Expected parameter name");
    consume(TokenType::OP_COLON, "Expected ':' after parameter name");
    return {name.lexeme, parse_type()};
}

// === Types ===

bool Parser::is_primitive_alias(const std::string& name) {
    // C/C++/Rust/C#-style aliases recognized in type position. The words
    // that begin multi-word forms (long, short, unsigned, signed) are
    // listed so "long long" and "unsigned long" reach the combo handling.
    static const std::unordered_set<std::string> aliases = {
        // explicit widths and their stdint forms
        "int8", "uint8", "int16", "uint16", "int32", "uint32", "int64", "uint64",
        "int8_t", "uint8_t", "int16_t", "uint16_t", "int32_t", "uint32_t",
        "int64_t", "uint64_t",
        // C words (including the ones that start multi-word forms)
        "char", "short", "int", "long", "float", "double", "signed", "unsigned",
        // C# / Rust / POSIX spellings
        "byte", "sbyte", "short", "ushort", "nint", "nuint", "isize", "usize",
        "size_t", "ssize_t", "ptrdiff_t", "intptr_t", "uintptr_t",
        // pre-existing friendly aliases
        "uint", "ulong", "str",
    };
    return aliases.count(name) > 0;
}

std::string Parser::canonical_type_name(const std::string& alias) {
    static const std::unordered_map<std::string, std::string> table = {
        {"char",      "char"},
        {"int8",      "i8"},   {"uint8",      "u8"},
        {"int8_t",    "i8"},   {"uint8_t",    "u8"},
        {"sbyte",     "i8"},   {"byte",       "u8"},
        {"int16",     "i16"},  {"uint16",     "u16"},
        {"int16_t",   "i16"},  {"uint16_t",   "u16"},
        {"short",     "i16"},  {"ushort",     "u16"},
        {"int",       "i32"},  {"uint",       "u32"},
        {"int32",     "i32"},  {"uint32",     "u32"},
        {"int32_t",   "i32"},  {"uint32_t",   "u32"},
        {"signed",    "i32"},  {"unsigned",   "u32"},
        {"int64",     "i64"},  {"uint64",     "u64"},
        {"int64_t",   "i64"},  {"uint64_t",   "u64"},
        {"long",      "i64"},  {"ulong",      "u64"},
        {"isize",     "i64"},  {"usize",      "u64"},
        {"nint",      "i64"},  {"nuint",      "u64"},
        {"size_t",    "u64"},  {"ssize_t",    "i64"},
        {"ptrdiff_t", "i64"},
        {"intptr_t",  "i64"},  {"uintptr_t",  "u64"},
        {"float",     "f32"},  {"double",     "f64"},
        {"str",       "string"},
    };
    auto it = table.find(alias);
    return it != table.end() ? it->second : alias;
}

std::unique_ptr<DemiType> Parser::parse_type() {
    std::string name;
    TypeKind kind = TypeKind::Primitive;

    // Pointer prefix form: *i32 (the docs' spelling) — same type as i32*.
    bool pointer_prefix = match(TokenType::OP_STAR);

    // Bracketed type form: <i32>, <string>, <MyType> — sugar for the bare
    // name; the angle brackets are cosmetic.
    if (match(TokenType::OP_LT)) {
        auto inner = parse_type();
        consume(TokenType::OP_GT, "Expected '>' to close the type");
        if (pointer_prefix) {
            auto ptr = std::make_unique<DemiType>(TypeKind::Pointer);
            ptr->inner = std::move(inner);
            inner = std::move(ptr);
        }
        return parse_type_suffix(std::move(inner));
    }

    if (pointer_prefix) {
        auto inner = parse_type();
        auto ptr = std::make_unique<DemiType>(TypeKind::Pointer);
        ptr->inner = std::move(inner);
        return parse_type_suffix(std::move(ptr));
    }

    if (match_any({TokenType::TYPE_I8, TokenType::TYPE_I16, TokenType::TYPE_I32, TokenType::TYPE_I64,
                   TokenType::TYPE_U8, TokenType::TYPE_U16, TokenType::TYPE_U32, TokenType::TYPE_U64,
                   TokenType::TYPE_F32, TokenType::TYPE_F64, TokenType::TYPE_BOOL, TokenType::TYPE_VOID,
                   TokenType::TYPE_STRING})) {
        name = previous().lexeme;
        if (name == "void") kind = TypeKind::Void;
        else if (name == "string") kind = TypeKind::Slice;
    } else if (check(TokenType::IDENTIFIER) && is_primitive_alias(peek().lexeme)) {
        // C-family aliases: int, uint, long, long long, unsigned, float,
        // double, byte, short, usize, size_t, int32_t, ... They normalize
        // to the canonical primitive names the rest of the pipeline uses.
        std::string alias = advance().lexeme;
        // Multi-word C forms: "long long" and the "unsigned/signed + long
        // (+ long)" combinations. Width-wise these all collapse to the
        // 64-bit LP64 reading of long.
        if ((alias == "unsigned" || alias == "signed") &&
            check(TokenType::IDENTIFIER) &&
            (peek().lexeme == "long" || peek().lexeme == "char" ||
             peek().lexeme == "short" || peek().lexeme == "int")) {
            std::string second = advance().lexeme;
            bool is_unsigned = (alias == "unsigned");
            if (second == "long" && check(TokenType::IDENTIFIER) && peek().lexeme == "long") {
                advance(); // long long
                alias = is_unsigned ? "u64" : "i64";
            } else if (second == "long") {
                alias = is_unsigned ? "u64" : "i64";
            } else if (second == "short") {
                alias = is_unsigned ? "u16" : "i16";
            } else if (second == "char") {
                alias = is_unsigned ? "u8" : "char";
            } else { // plain int
                alias = is_unsigned ? "u32" : "i32";
            }
        } else if (alias == "long" && check(TokenType::IDENTIFIER) && peek().lexeme == "long") {
            advance(); // long long
            alias = "i64";
        }
        name = canonical_type_name(alias);
        if (name == "char") kind = TypeKind::Primitive;
        else if (name == "string") kind = TypeKind::Slice;
    } else {
        Token id = consume(TokenType::IDENTIFIER, "Expected type name");
        name = id.lexeme;
        // Dotted type names: sim.Entity — consume the segments.
        while (check(TokenType::OP_DOT) && peek_next().type == TokenType::IDENTIFIER) {
            advance();  // '.'
            name += ".";
            name += advance().lexeme;
        }
        kind = TypeKind::Struct; // Assume struct/type name — semantic pass resolves
    }
    
    auto type = std::make_unique<DemiType>(kind, name);
    return parse_type_suffix(std::move(type));
}

std::unique_ptr<DemiType> Parser::parse_type_suffix(std::unique_ptr<DemiType> base) {
    while (match(TokenType::OP_STAR)) {
        auto ptr = std::make_unique<DemiType>(TypeKind::Pointer);
        ptr->inner = std::move(base);
        base = std::move(ptr);
    }
    while (match(TokenType::DELIM_LBRACKET)) {
        if (match(TokenType::DELIM_RBRACKET)) {
            auto sl = std::make_unique<DemiType>(TypeKind::Slice);
            sl->inner = std::move(base);
            base = std::move(sl);
        } else {
            // Fixed-size array: T[N] — treat as pointer for now
            parse_expression(); // eat the size expression
            consume(TokenType::DELIM_RBRACKET, "Expected ']'");
            auto arr = std::make_unique<DemiType>(TypeKind::Array);
            arr->inner = std::move(base);
            base = std::move(arr);
        }
    }
    return base;
}

// === Struct ===

std::unique_ptr<DemiStruct> Parser::parse_struct(bool is_pub) {
    consume(TokenType::KW_STRUCT, "Expected 'struct'");
    Token name = consume(TokenType::IDENTIFIER, "Expected struct name");
    consume(TokenType::DELIM_LBRACE, "Expected '{' after struct name");
    
    auto st = std::make_unique<DemiStruct>();
    st->name = namespace_prefix_ + name.lexeme;
    st->is_public = is_pub;
    st->line = name.line;
    st->column = name.column;
    
    while (!check(TokenType::DELIM_RBRACE) && !is_at_end()) {
        Token field_name = consume(TokenType::IDENTIFIER, "Expected field name");
        consume(TokenType::OP_COLON, "Expected ':' after field name");
        auto field_type = parse_type();
        consume(TokenType::OP_SEMI, "Expected ';' after field type");
        st->fields.emplace_back(field_name.lexeme, std::move(field_type), true);
    }
    consume(TokenType::DELIM_RBRACE, "Expected '}' after struct body");
    return st;
}

// `type T { field: <i32>; ... }` — a data-only user type: identical to a
// struct after parsing (fields with visibility, no methods).
std::unique_ptr<DemiStruct> Parser::parse_type_decl(bool is_pub) {
    consume(TokenType::KW_TYPE, "Expected 'type'");
    Token name = consume(TokenType::IDENTIFIER, "Expected type name");
    consume(TokenType::DELIM_LBRACE, "Expected '{' after type name");

    auto st = std::make_unique<DemiStruct>();
    st->name = namespace_prefix_ + name.lexeme;
    st->is_public = is_pub;
    st->line = name.line;
    st->column = name.column;

    while (!check(TokenType::DELIM_RBRACE) && !is_at_end()) {
        bool pub_kw = match(TokenType::KW_PUB);
        bool priv_kw = match(TokenType::KW_PRIVATE);
        (void)priv_kw;
        Token field_name = consume_ident_like("Expected field name");
        consume(TokenType::OP_COLON, "Expected ':' after field name");
        auto field_type = parse_type();
        consume(TokenType::OP_SEMI, "Expected ';' after field type");
        st->fields.emplace_back(field_name.lexeme, std::move(field_type),
                                pub_kw || !priv_kw);
    }
    consume(TokenType::DELIM_RBRACE, "Expected '}' to close type body");
    return st;
}

// === Enum ===

std::unique_ptr<DemiEnum> Parser::parse_enum(bool is_pub) {
    consume(TokenType::KW_ENUM, "Expected 'enum'");
    Token name = consume(TokenType::IDENTIFIER, "Expected enum name");
    consume(TokenType::DELIM_LBRACE, "Expected '{' after enum name");
    
    auto en = std::make_unique<DemiEnum>();
    en->name = name.lexeme;
    en->is_public = is_pub;
    
    while (!check(TokenType::DELIM_RBRACE) && !is_at_end()) {
        Token var_name = consume(TokenType::IDENTIFIER, "Expected variant name");
        std::unique_ptr<DemiType> payload;
        if (match(TokenType::DELIM_LPAREN)) {
            payload = parse_type();
            consume(TokenType::DELIM_RPAREN, "Expected ')'");
        }
        en->variants.emplace_back(var_name.lexeme, std::move(payload));
        if (!check(TokenType::DELIM_RBRACE)) consume(TokenType::OP_COMMA, "Expected ',' between variants");
    }
    consume(TokenType::DELIM_RBRACE, "Expected '}' after enum body");
    return en;
}

// === Statements ===

std::unique_ptr<DemiStmt> Parser::parse_block() {
    consume(TokenType::DELIM_LBRACE, "Expected '{'");
    std::vector<std::unique_ptr<DemiStmt>> stmts;
    while (!check(TokenType::DELIM_RBRACE) && !is_at_end()) {
        stmts.push_back(parse_statement());
    }
    consume(TokenType::DELIM_RBRACE, "Expected '}'");
    return DemiStmt::make_block(std::move(stmts));
}

std::unique_ptr<DemiStmt> Parser::parse_statement() {
    // Stamp the statement with its source position (the first token) for
    // semantic diagnostics.
    Token start = peek();
    std::unique_ptr<DemiStmt> stmt;
    if (check(TokenType::ASM_RAW)) {
        // ASM!( ... ) — inline DASM, spliced into the bytecode at this
        // statement's position.
        Token raw = advance();
        auto s2 = std::make_unique<DemiStmt>();
        s2->kind = StmtKind::AsmBlock;
        s2->asm_code = raw.string_value;
        s2->line = raw.line;
        s2->column = raw.column;
        return s2;
    }
    if (match(TokenType::KW_LET)) stmt = parse_let();
    else if (match(TokenType::KW_IF)) stmt = parse_if();
    else if (match(TokenType::KW_WHILE)) stmt = parse_while();
    else if (match(TokenType::KW_FOR)) stmt = parse_for();
    else if (match(TokenType::KW_RETURN)) stmt = parse_return();
    else if (match(TokenType::KW_ASM)) stmt = parse_asm_block();
    else if (match(TokenType::KW_REGISTER)) stmt = parse_register_write();
    else if (match(TokenType::KW_THROW)) stmt = parse_throw();
    else if (match(TokenType::KW_TRY)) stmt = parse_try();
    else stmt = parse_expr_stmt();
    if (stmt && stmt->line == 0) {
        stmt->line = start.line;
        stmt->column = start.column;
    }
    return stmt;
}

std::unique_ptr<DemiStmt> Parser::parse_let() {
    bool is_mut = match(TokenType::KW_MUT);
    Token name = consume(TokenType::IDENTIFIER, "Expected variable name");
    std::unique_ptr<DemiType> type_annot;
    if (match(TokenType::OP_COLON)) type_annot = parse_type();
    consume(TokenType::OP_ASSIGN, "Expected '=' in variable declaration");
    auto init = parse_expression();
    consume(TokenType::OP_SEMI, "Expected ';'");
    return DemiStmt::make_let(name.lexeme, std::move(type_annot), std::move(init), is_mut);
}

std::unique_ptr<DemiStmt> Parser::parse_if() {
    // `if x == limit { ... }` — the '{' opens the then-block, not a
    // struct literal on the condition's last identifier.
    suppress_struct_literal_ = true;
    auto cond = parse_expression();
    suppress_struct_literal_ = false;
    auto then_body = parse_block();

    auto stmt = std::make_unique<DemiStmt>();
    stmt->kind = StmtKind::If;
    stmt->for_cond = std::move(cond); // reuse for_cond for condition
    stmt->body.push_back(std::move(then_body));

    // else-if chain — nested: each elif becomes the else-child of the
    // previous branch, so matching a branch skips all later ones.
    std::vector<std::unique_ptr<DemiStmt>> elifs;
    bool has_else = false;
    std::unique_ptr<DemiStmt> else_block;
    while (match(TokenType::KW_ELSE)) {
        if (match(TokenType::KW_IF)) {
            suppress_struct_literal_ = true;
            auto elif_cond = parse_expression();
            suppress_struct_literal_ = false;
            auto elif_body = parse_block();
            auto elif_stmt = std::make_unique<DemiStmt>();
            elif_stmt->kind = StmtKind::If;
            elif_stmt->for_cond = std::move(elif_cond);
            elif_stmt->body.push_back(std::move(elif_body));
            elifs.push_back(std::move(elif_stmt));
        } else {
            has_else = true;
            else_block = parse_block(); // else body, stored as extra block in body
            break;
        }
    }
    // Nest from the inside out: the else block goes into the last elif,
    // then each earlier elif wraps the next one, and the outer if wraps them all.
    std::unique_ptr<DemiStmt> chain;
    if (has_else) {
        chain = std::move(else_block);
        if (!elifs.empty()) {
            elifs.back()->body.push_back(std::move(chain));
        } else {
            stmt->body.push_back(std::move(chain));
        }
    }
    while (!elifs.empty()) {
        auto elif = std::move(elifs.back());
        elifs.pop_back();
        if (chain) {
            elif->body.push_back(std::move(chain));
        }
        chain = std::move(elif);
    }
    if (chain) {
        stmt->body.push_back(std::move(chain));
    }
    return stmt;
}

std::unique_ptr<DemiStmt> Parser::parse_while() {
    // `while i > count { ... }` — the '{' opens the loop body, not a
    // struct literal on the condition's last identifier.
    suppress_struct_literal_ = true;
    auto cond = parse_expression();
    suppress_struct_literal_ = false;
    auto body = parse_block();
    auto stmt = std::make_unique<DemiStmt>();
    stmt->kind = StmtKind::While;
    stmt->for_cond = std::move(cond);
    stmt->body.push_back(std::move(body));
    return stmt;
}

std::unique_ptr<DemiStmt> Parser::parse_for() {
    // for (let i=0; i<10; i=i+1) { ... } — C-style
    // for let item in iterable { ... } — for-in style
    
    if (match(TokenType::DELIM_LPAREN)) {
        // C-style for
        auto stmt = std::make_unique<DemiStmt>();
        stmt->kind = StmtKind::For;

        match(TokenType::KW_LET); // optional 'let' — for (let i = 0; ...)
        if (!check(TokenType::OP_SEMI)) stmt->for_init = parse_let();
        else consume(TokenType::OP_SEMI, "Expected ';'");
        
        if (!check(TokenType::OP_SEMI)) stmt->for_cond = parse_expression();
        consume(TokenType::OP_SEMI, "Expected ';' after for condition");
        
        if (!check(TokenType::DELIM_RPAREN)) {
            // step is an assignment (i = i + 1) or an expression (i + 1)
            // parse_expression stops before '=' (no infix handler), so
            // detect the assignment form explicitly.
            auto step_expr = parse_expression();
            if (match(TokenType::OP_ASSIGN)) {
                auto value = parse_expression();
                auto step_stmt = std::make_unique<DemiStmt>();
                step_stmt->kind = StmtKind::Assign;
                step_stmt->assign_target = std::move(step_expr);
                step_stmt->assign_value = std::move(value);
                stmt->for_step = std::move(step_stmt);
            } else {
                stmt->for_step = DemiStmt::make_expr(std::move(step_expr));
            }
        }
        consume(TokenType::DELIM_RPAREN, "Expected ')'");
        stmt->body.push_back(parse_block());
        return stmt;
    } else {
        // for-in: for let item in expr { ... }
        consume(TokenType::KW_LET, "Expected 'let' after 'for'");
        Token var = consume(TokenType::IDENTIFIER, "Expected variable name");
        consume(TokenType::KW_IN, "Expected 'in' in for-in loop");
        // `for let v in a { ... }` — the '{' opens the loop body, not a
        // struct literal on the iterable.
        suppress_struct_literal_ = true;
        auto iterable = parse_expression();
        suppress_struct_literal_ = false;
        
        auto stmt = std::make_unique<DemiStmt>();
        stmt->kind = StmtKind::ForIn;
        stmt->forin_var = var.lexeme;
        stmt->for_cond = std::move(iterable);
        stmt->body.push_back(parse_block());
        return stmt;
    }
}

std::unique_ptr<DemiStmt> Parser::parse_return() {
    std::unique_ptr<DemiExpr> expr;
    if (!check(TokenType::OP_SEMI)) expr = parse_expression();
    consume(TokenType::OP_SEMI, "Expected ';' after return");
    return DemiStmt::make_return(std::move(expr));
}

std::unique_ptr<DemiStmt> Parser::parse_throw() {
    // throw Exception(...)  |  throw <expr>;
    auto expr = parse_expression();
    consume(TokenType::OP_SEMI, "Expected ';' after throw");
    return DemiStmt::make_throw(std::move(expr));
}

std::unique_ptr<DemiStmt> Parser::parse_try() {
    // try { body } catch (e) { handler }
    auto try_block = parse_block();
    consume(TokenType::KW_CATCH, "Expected 'catch' after try block");
    consume(TokenType::DELIM_LPAREN, "Expected '(' after 'catch'");
    Token var = consume(TokenType::IDENTIFIER, "Expected catch variable name");
    consume(TokenType::DELIM_RPAREN, "Expected ')' after catch variable");
    auto catch_block = parse_block();
    std::vector<std::unique_ptr<DemiStmt>> try_stmts, catch_stmts;
    if (try_block) try_stmts = std::move(try_block->body);
    if (catch_block) catch_stmts = std::move(catch_block->body);
    return DemiStmt::make_try(std::move(try_stmts), var.lexeme, std::move(catch_stmts));
}

std::unique_ptr<DemiStmt> Parser::parse_asm_block() {
    consume(TokenType::DELIM_LBRACE, "Expected '{' after 'asm'");
    // Collect raw tokens between { and }
    std::string code;
    int depth = 1;
    while (!is_at_end() && depth > 0) {
        if (check(TokenType::DELIM_LBRACE)) depth++;
        if (check(TokenType::DELIM_RBRACE)) { depth--; if (depth == 0) break; }
        code += advance().lexeme + " ";
    }
    consume(TokenType::DELIM_RBRACE, "Expected '}' after asm block");
    auto stmt = std::make_unique<DemiStmt>();
    stmt->kind = StmtKind::AsmBlock;
    stmt->asm_code = code;
    return stmt;
}

std::unique_ptr<DemiStmt> Parser::parse_register_write() {
    Token reg = consume(TokenType::IDENTIFIER, "Expected register name");
    consume(TokenType::OP_ASSIGN, "Expected '=' for register write");
    auto value = parse_expression();
    consume(TokenType::OP_SEMI, "Expected ';' after register write");
    auto stmt = std::make_unique<DemiStmt>();
    stmt->kind = StmtKind::RegisterWrite;
    stmt->var_name = reg.lexeme;
    stmt->var_init = std::move(value);
    return stmt;
}

std::unique_ptr<DemiStmt> Parser::parse_expr_stmt() {
    auto expr = parse_expression();
    
    // Check for assignment
    if (match(TokenType::OP_ASSIGN)) {
        auto value = parse_expression();
        auto stmt = std::make_unique<DemiStmt>();
        stmt->kind = StmtKind::Assign;
        stmt->assign_target = std::move(expr);
        stmt->assign_value = std::move(value);
        consume(TokenType::OP_SEMI, "Expected ';'");
        return stmt;
    }
    
    consume(TokenType::OP_SEMI, "Expected ';' after expression");
    return DemiStmt::make_expr(std::move(expr));
}

// === Expressions (Pratt parser) ===

std::unique_ptr<DemiExpr> Parser::parse_expression() {
    Token start = peek();
    auto expr = parse_precedence(PREC_ASSIGNMENT);
    if (expr && expr->line == 0) {
        expr->line = start.line;
        expr->column = start.column;
    }
    return expr;
}

std::unique_ptr<DemiExpr> Parser::parse_precedence(int min_prec) {
    // RL-001/RL-002: depth guard — nested parens recurse through here.
    if (expression_depth_ >= kMaxExpressionDepth) {
        errors_.push_back("Expression nesting too deep (limit " +
                          std::to_string(kMaxExpressionDepth) + ") at line "
                          + std::to_string(peek().line) + ":" + std::to_string(peek().column));
        advance();
        return DemiExpr::make_literal_int(0, "0");
    }
    ++expression_depth_;
    struct DepthGuard {
        int& d;
        ~DepthGuard() { --d; }
    } guard{expression_depth_};

    auto token = peek();  // don't advance — prefix function handles it
    auto prefix_fn = get_rule(token.type).prefix;
    if (!prefix_fn) {
        errors_.push_back("Expected expression, got '" + token.lexeme + "' at line "
                          + std::to_string(token.line) + ":" + std::to_string(token.column));
        advance(); // skip the unexpected token
        return DemiExpr::make_literal_int(0, "0");
    }
    
    auto left = prefix_fn();
    if (left && left->line == 0) {
        left->line = token.line;
        left->column = token.column;
    }
    
    while (min_prec <= get_rule(peek().type).precedence) {
        token = advance();
        // '=' has a precedence but no infix handler — if we advance past it
        // here it would be silently dropped. Leave it for the caller
        // (statement-level assignment, for-loop step, etc.).
        if (token.type == TokenType::OP_ASSIGN) {
            pos_--;  // put the '=' back
            break;
        }
        auto infix_fn = get_rule(token.type).infix;
        if (infix_fn) {
            size_t op_line = token.line, op_col = token.column;
            left = infix_fn(std::move(left));
            if (left && left->line == 0) {
                left->line = op_line;
                left->column = op_col;
            }
        }
    }
    
    return left;
}

std::unique_ptr<DemiExpr> Parser::parse_primary() {
    Token token = advance();
        switch (token.type) {
        case TokenType::LIT_INTEGER: return DemiExpr::make_literal_int(token.int_value, token.lexeme);
        case TokenType::LIT_FLOAT:   return DemiExpr::make_literal_float(token.float_value, token.lexeme);
        case TokenType::LIT_STRING:  return DemiExpr::make_literal_string(token.string_value);
        case TokenType::LIT_FORMAT_STRING: return parse_format_string(token.string_value);
        case TokenType::LIT_CHAR:    return DemiExpr::make_literal_char(token.char_value);
        case TokenType::KW_TRUE:     return DemiExpr::make_literal_bool(true);
        case TokenType::KW_FALSE:    return DemiExpr::make_literal_bool(false);
        case TokenType::KW_NULL:     return DemiExpr::make_literal_int(0, "null");
        case TokenType::KW_SELF:     return DemiExpr::make_identifier("self");
        case TokenType::DELIM_LBRACKET: return parse_array_literal();
        case TokenType::IDENTIFIER: {
            // Check for struct literal: Name { field: val, ... }
            // Suppressed inside for-in iterable context, where `for let v in a {`
            // has a block brace, not a struct literal.
            if (check(TokenType::DELIM_LBRACE) && !suppress_struct_literal_) {
                return parse_struct_literal(token.lexeme);
            }
            return DemiExpr::make_identifier(token.lexeme);
        }
        case TokenType::DELIM_LPAREN: {
            auto expr = parse_expression();
            consume(TokenType::DELIM_RPAREN, "Expected ')'");
            return expr;
        }
        case TokenType::OP_AT: {
            // Intrinsic: @cpuid, @rdtsc, etc.
            Token name = consume(TokenType::IDENTIFIER, "Expected intrinsic name");
            auto expr = DemiExpr::make_identifier("@" + name.lexeme);
            expr->kind = DemiExpr::Kind::Call;
            return expr;
        }
        case TokenType::KW_REGISTER: {
            Token reg = consume(TokenType::IDENTIFIER, "Expected register name");
            auto expr = std::make_unique<DemiExpr>();
            expr->kind = DemiExpr::Kind::RegisterRead;
            expr->literal = reg.lexeme;
            return expr;
        }
        default:
            errors_.push_back("Unexpected token in expression " + std::string(token_type_name(token.type))
                              + " '" + token.lexeme + "' at line "
                              + std::to_string(token.line) + ":" + std::to_string(token.column));
            return DemiExpr::make_literal_int(0, "0");
    }
}

// parse_format_string — split the raw backtick content into literal chunks
// and !{expr} interpolations. Each span is re-parsed as an expression via a
// sub-lexer/sub-parser (the span text was captured verbatim by the lexer).
// {{ and }} are literal-brace escapes; a missing !{} expression (empty span)
// is an error. The result's type is string.
std::unique_ptr<DemiExpr> Parser::parse_format_string(const std::string& raw) {
    std::vector<std::pair<bool, std::unique_ptr<DemiExpr>>> parts;
    std::vector<std::string> texts;

    size_t i = 0;
    std::string chunk;
    auto flush_chunk = [&]() {
        if (!chunk.empty()) {
            parts.emplace_back(true, nullptr);
            texts.push_back(chunk);
            chunk.clear();
        }
    };

    while (i < raw.size()) {
        if (raw[i] == '{' && i + 1 < raw.size() && raw[i + 1] == '{') {
            chunk += '{';
            i += 2;
        } else if (raw[i] == '}' && i + 1 < raw.size() && raw[i + 1] == '}') {
            chunk += '}';
            i += 2;
        } else if (raw[i] == '!' && i + 1 < raw.size() && raw[i + 1] == '{') {
            flush_chunk();
            i += 2;  // skip !{
            std::string span;
            int depth = 1;
            while (i < raw.size() && depth > 0) {
                if (raw[i] == '{') ++depth;
                else if (raw[i] == '}') { --depth; if (depth == 0) { ++i; break; } }
                span += raw[i];
                ++i;
            }
            if (depth != 0) {
                errors_.push_back("Unterminated !{ } interpolation in format string");
                return DemiExpr::make_literal_string("");
            }
            if (span.empty()) {
                errors_.push_back("Empty !{} interpolation in format string");
                parts.emplace_back(true, nullptr);
                texts.push_back("");
                continue;
            }
            // Sub-parse the span as an expression: wrap it in a trivial
            // module statement and extract the initializer.
            Lexer sub_lex("fn __fmt() -> i32 { let __v = " + span + "; }");
            auto toks = sub_lex.tokenize();
            Parser sub(std::move(toks));
            auto mod = sub.parse();
            if (sub.has_errors()) {
                errors_.push_back("fmt span parse errors: " +
                                  (sub.get_errors().empty() ? "?" : sub.get_errors()[0]));
            }
            if (getenv("DEMI_FMT_DEBUG")) {
                fprintf(stderr, "[FMT] span='%s' sub_errs=%zu mod=%p funcs=%zu\n",
                        span.c_str(), sub.get_errors().size(), (void*)mod.get(),
                        mod ? mod->functions.size() : 0);
                if (mod && !mod->functions.empty() && !mod->functions[0]->body.empty())
                    fprintf(stderr, "[FMT] body0 kind=%d init=%p\n",
                            (int)mod->functions[0]->body[0]->kind,
                            (void*)mod->functions[0]->body[0]->var_init.get());
            }
            // The fn body is a Block statement — unwrap to find the Let.
            const DemiStmt* let_stmt = nullptr;
            if (mod && !mod->functions.empty() && !mod->functions[0]->body.empty()) {
                const DemiStmt* first = mod->functions[0]->body[0].get();
                while (first && first->kind == StmtKind::Block &&
                       !first->body.empty()) {
                    first = first->body[0].get();
                }
                if (first && first->kind == StmtKind::Let && first->var_init) {
                    let_stmt = first;
                }
            }
            if (sub.has_errors() || !let_stmt) {
                errors_.push_back("Invalid expression in format-string interpolation: '" +
                                  span + "'");
                parts.emplace_back(true, nullptr);
                texts.push_back("");
                continue;
            }
            parts.emplace_back(false, std::move(const_cast<DemiStmt*>(let_stmt)->var_init));
            texts.push_back("");
        } else {
            chunk += raw[i];
            ++i;
        }
    }
    flush_chunk();
    if (parts.empty()) {
        parts.emplace_back(true, nullptr);
        texts.push_back("");
    }
    auto e = DemiExpr::make_format_string(std::move(parts), std::move(texts));
    e->expr_type = std::make_unique<DemiType>(TypeKind::Slice, "string");
    return e;
}

// Array literal: [] (empty, grows on first indexed write) or [e0, e1, ...]
// Called from parse_primary after it has already advanced past '['.
std::unique_ptr<DemiExpr> Parser::parse_array_literal() {
    auto expr = std::make_unique<DemiExpr>();
    expr->kind = DemiExpr::Kind::LiteralArray;
    if (!check(TokenType::DELIM_RBRACKET)) {
        do { expr->args.push_back(parse_expression()); }
        while (match(TokenType::OP_COMMA));
    }
    consume(TokenType::DELIM_RBRACKET, "Expected ']'");
    return expr;
}

std::unique_ptr<DemiExpr> Parser::parse_struct_literal(const std::string& name) {
    auto expr = std::make_unique<DemiExpr>();
    expr->kind = DemiExpr::Kind::StructLiteral;
    expr->struct_name = name;
    return parse_struct_literal_fields(std::move(expr));
}

// Field-list parser shared by `Name { ... }` and `Ns.Name { ... }`; the
// caller builds the node (and its dotted struct_name) and owns the member
// path expression when called from the '.' infix.
std::unique_ptr<DemiExpr> Parser::parse_struct_literal_fields(std::unique_ptr<DemiExpr> expr) {
    consume(TokenType::DELIM_LBRACE, "Expected '{'");
    while (!check(TokenType::DELIM_RBRACE) && !is_at_end()) {
        Token field = consume(TokenType::IDENTIFIER, "Expected field name");
        consume(TokenType::OP_COLON, "Expected ':' after field name");
        auto value = parse_expression();
        expr->fields.emplace_back(field.lexeme, std::move(value));
        if (!check(TokenType::DELIM_RBRACE)) consume(TokenType::OP_COMMA, "Expected ',' between fields");
    }
    consume(TokenType::DELIM_RBRACE, "Expected '}'");
    return expr;
}

// === Infix parsers ===

static BinaryOp token_to_binary_op(TokenType type) {
    switch (type) {
        case TokenType::OP_PLUS: return BinaryOp::Add;
        case TokenType::OP_MINUS: return BinaryOp::Sub;
        case TokenType::OP_STAR: return BinaryOp::Mul;
        case TokenType::OP_SLASH: return BinaryOp::Div;
        case TokenType::OP_PERCENT: return BinaryOp::Mod;
        case TokenType::OP_EQ: return BinaryOp::Eq;
        case TokenType::OP_NE: return BinaryOp::Ne;
        case TokenType::OP_LT: return BinaryOp::Lt;
        case TokenType::OP_GT: return BinaryOp::Gt;
        case TokenType::OP_LE: return BinaryOp::Le;
        case TokenType::OP_GE: return BinaryOp::Ge;
        case TokenType::OP_AND: return BinaryOp::And;
        case TokenType::OP_OR: return BinaryOp::Or;
        case TokenType::OP_BIT_AND: return BinaryOp::BitAnd;
        case TokenType::OP_BIT_OR: return BinaryOp::BitOr;
        case TokenType::OP_BIT_XOR: return BinaryOp::BitXor;
        case TokenType::OP_SHL: return BinaryOp::Shl;
        case TokenType::OP_SHR: return BinaryOp::Shr;
        default: return BinaryOp::Add;
    }
}

static int binary_precedence(TokenType type) {
    switch (type) {
        case TokenType::OP_ASSIGN: return Parser::PREC_ASSIGNMENT;
        case TokenType::OP_OR: return Parser::PREC_OR;
        case TokenType::OP_AND: return Parser::PREC_AND;
        case TokenType::OP_EQ: case TokenType::OP_NE: return Parser::PREC_EQUALITY;
        case TokenType::OP_LT: case TokenType::OP_GT:
        case TokenType::OP_LE: case TokenType::OP_GE: return Parser::PREC_COMPARISON;
        case TokenType::OP_BIT_OR: return Parser::PREC_BIT_OR;
        case TokenType::OP_BIT_XOR: return Parser::PREC_BIT_XOR;
        case TokenType::OP_BIT_AND: return Parser::PREC_BIT_AND;
        case TokenType::OP_SHL: case TokenType::OP_SHR: return Parser::PREC_SHIFT;
        case TokenType::OP_PLUS: case TokenType::OP_MINUS: return Parser::PREC_TERM;
        case TokenType::OP_STAR: case TokenType::OP_SLASH: case TokenType::OP_PERCENT: return Parser::PREC_FACTOR;
        default: return Parser::PREC_NONE;
    }
}

Parser::ParseRule Parser::get_rule(TokenType type) {
    ParseRule rule{nullptr, nullptr, PREC_NONE};
    
    // === Prefix rules ===
    switch (type) {
        case TokenType::LIT_INTEGER: case TokenType::LIT_FLOAT:
        case TokenType::LIT_STRING: case TokenType::LIT_CHAR:
        case TokenType::LIT_FORMAT_STRING:
        case TokenType::KW_TRUE: case TokenType::KW_FALSE: case TokenType::KW_NULL:
        case TokenType::IDENTIFIER: case TokenType::DELIM_LPAREN:
        case TokenType::DELIM_LBRACKET:
        case TokenType::OP_AT: case TokenType::KW_REGISTER:
        case TokenType::KW_SELF:   // self — the class instance inside methods
            rule.prefix = [this]() { return parse_primary(); };
            break;
        case TokenType::OP_MINUS:
            rule.prefix = [this]() {
                advance(); // consume '-'
                auto e = std::make_unique<DemiExpr>();
                e->kind = DemiExpr::Kind::Unary; e->unary_op = UnaryOp::Neg;
                e->operand = parse_precedence(PREC_UNARY);
                return e;
            };
            break;
        case TokenType::OP_NOT:
            rule.prefix = [this]() {
                advance(); // consume '!'
                auto e = std::make_unique<DemiExpr>();
                e->kind = DemiExpr::Kind::Unary; e->unary_op = UnaryOp::Not;
                e->operand = parse_precedence(PREC_UNARY);
                return e;
            };
            break;
        case TokenType::OP_BIT_AND:
            rule.prefix = [this]() {
                advance(); // consume '&'
                auto e = std::make_unique<DemiExpr>();
                e->kind = DemiExpr::Kind::Unary; e->unary_op = UnaryOp::Ref;
                e->operand = parse_precedence(PREC_UNARY);
                return e;
            };
            break;
        case TokenType::OP_STAR:
            rule.prefix = [this]() {
                advance(); // consume '*'
                auto e = std::make_unique<DemiExpr>();
                e->kind = DemiExpr::Kind::Unary; e->unary_op = UnaryOp::Deref;
                e->operand = parse_precedence(PREC_UNARY);
                return e;
            };
            break;
        default: break;
    }
    
    // === Infix rules ===
    switch (type) {
        case TokenType::OP_PLUS: case TokenType::OP_MINUS:
        case TokenType::OP_STAR: case TokenType::OP_SLASH: case TokenType::OP_PERCENT:
        case TokenType::OP_EQ: case TokenType::OP_NE:
        case TokenType::OP_LT: case TokenType::OP_GT:
        case TokenType::OP_LE: case TokenType::OP_GE:
        case TokenType::OP_AND: case TokenType::OP_OR:
        case TokenType::OP_BIT_AND: case TokenType::OP_BIT_OR: case TokenType::OP_BIT_XOR:
        case TokenType::OP_SHL: case TokenType::OP_SHR:
            rule.infix = [this, type](std::unique_ptr<DemiExpr> left) {
                auto right = parse_precedence(binary_precedence(type) + 1);
                return DemiExpr::make_binary(token_to_binary_op(type), std::move(left), std::move(right));
            };
            rule.precedence = binary_precedence(type);
            break;
        case TokenType::DELIM_LPAREN:
            rule.infix = [this](std::unique_ptr<DemiExpr> callee) {
                std::vector<std::unique_ptr<DemiExpr>> args;
                std::vector<std::string> arg_names;
                if (!check(TokenType::DELIM_RPAREN)) {
                    do {
                        // Exception(...) accepts named fields (name="...",
                        // id=, reason=, resolution=) in any order; the
                        // constructor maps each name to its field slot.
                        std::string arg_name;
                        if (callee && callee->kind == DemiExpr::Kind::Identifier &&
                            callee->literal == "Exception" &&
                            check(TokenType::IDENTIFIER) &&
                            peek_next().type == TokenType::OP_ASSIGN) {
                            arg_name = advance().lexeme;  // field name
                            advance();                    // '='
                        }
                        args.push_back(parse_expression());
                        arg_names.push_back(arg_name);
                    }
                    while (match(TokenType::OP_COMMA));
                }
                consume(TokenType::DELIM_RPAREN, "Expected ')'");
                auto call = DemiExpr::make_call(std::move(callee), std::move(args));
                call->arg_names = std::move(arg_names);
                return call;
            };
            rule.precedence = PREC_POSTFIX;
            break;
        case TokenType::DELIM_LBRACKET:
            rule.infix = [this](std::unique_ptr<DemiExpr> arr) {
                auto index = parse_expression();
                consume(TokenType::DELIM_RBRACKET, "Expected ']'");
                auto e = std::make_unique<DemiExpr>();
                e->kind = DemiExpr::Kind::Index;
                e->left = std::move(arr); e->right = std::move(index);
                return e;
            };
            rule.precedence = PREC_POSTFIX;
            break;
        case TokenType::OP_DOT:
            rule.infix = [this](std::unique_ptr<DemiExpr> obj) {
                // Allow keywords as member names (e.g., sys.alloc, sys.free)
                Token member = peek();
                bool is_id = (member.type == TokenType::IDENTIFIER);
                bool is_kw = (static_cast<int>(member.type) >= static_cast<int>(TokenType::KW_FN) &&
                              static_cast<int>(member.type) <= static_cast<int>(TokenType::KW_AS));
                if (is_id || is_kw) {
                    advance();
                } else {
                    errors_.push_back("Expected member name after '.' at line "
                                      + std::to_string(member.line) + ":" + std::to_string(member.column)
                                      + " (got '" + member.lexeme + "')");
                    return obj;
                }
                auto e = std::make_unique<DemiExpr>();
                e->kind = DemiExpr::Kind::Member;
                e->left = std::move(obj); e->literal = member.lexeme;
                // Dotted struct literal: Namespace.Class { ... } — the brace
                // after a member path is a literal, not a block (the for-in
                // suppression only applies to bare identifiers).
                if (check(TokenType::DELIM_LBRACE) && !suppress_struct_literal_) {
                    // The literal's struct_name = the full dotted path
                    std::string path;
                    if (e->left && e->left->kind == DemiExpr::Kind::Identifier)
                        path = e->left->literal + "." + e->literal;
                    else
                        path = e->literal;
                    return parse_struct_literal(path);
                }
                return e;
            };
            rule.precedence = PREC_POSTFIX;
            break;
        default: break;
    }
    
    return rule;
}

} // namespace DemiLanguage
