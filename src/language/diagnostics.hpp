#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace DemiLanguage {

// ---------------------------------------------------------------------------
// Diagnostic system
//
// Every error, warning and informational message the language pipeline
// emits carries a stable hex code, a severity, a source location when one
// is known, and optional notes. Rendering depth follows the CLI verbosity:
//
//   (none)  one line per error/warning
//   -v      + source excerpt with caret, notes
//   -vv     + info-level diagnostics, suggestions, phase context
//   -vvv    + internal detail (bytecode offsets, symbol tables, state)
//
// Code ranges (high nibble selects the subsystem):
//   0xE0xx  lexer            0xE4xx  library / #include system
//   0xE1xx  parser           0xE5xx  native compiler
//   0xE2xx  semantic         0xE6xx  VM / engine
//   0xE3xx  codegen / IR     0xE7xx  CLI / usage
// ---------------------------------------------------------------------------

enum class DiagnosticCode : uint16_t {
    // --- 0xE0xx lexer -------------------------------------------------
    LEX_BAD_CHARACTER        = 0xE001,  // character not valid in any token
    LEX_UNTERMINATED_STRING  = 0xE002,
    LEX_UNTERMINATED_CHAR    = 0xE003,
    LEX_MALFORMED_NUMBER     = 0xE004,

    // --- 0xE1xx parser ------------------------------------------------
    PARSE_UNEXPECTED_TOKEN   = 0xE101,  // generic "got X, expected Y"
    PARSE_EXPECTED_FN_ITEM   = 0xE102,  // pub not followed by fn/struct/enum
    PARSE_INCLUDE_DEPTH      = 0xE103,  // #include nesting over the limit
    PARSE_INCLUDE_NO_RESOLVER= 0xE104,  // engine misconfiguration (no resolver)
    PARSE_INCLUDE_NOT_FOUND  = 0xE105,  // header/library module missing
    PARSE_INCLUDE_SYNTAX     = 0xE106,  // malformed #include directive
    PARSE_HEADER_BODY_STMT   = 0xE107,  // non-fn statement inside namespace
    PARSE_HEADER_NESTED_INC  = 0xE108,  // nested includes in headers
    PARSE_HEADER_BAD_TOKEN   = 0xE109,  // unexpected token at header scope
    PARSE_EXPR_DEPTH         = 0xE10A,  // expression nesting over the limit
    PARSE_EXPECTED_EXPR      = 0xE10B,
    PARSE_BAD_EXPR_TOKEN     = 0xE10C,
    PARSE_EXPECTED_MEMBER    = 0xE10D,  // '.' not followed by a name

    // --- 0xE2xx semantic ----------------------------------------------
    SEM_UNKNOWN_LIBRARY_CALL = 0xE201,  // Namespace.method with no declaration
    SEM_UNDEFINED_FUNCTION   = 0xE202,
    SEM_UNDEFINED_VARIABLE   = 0xE203,
    SEM_DUPLICATE_SYMBOL     = 0xE204,
    SEM_TYPE_MISMATCH        = 0xE205,
    SEM_BAD_CALL_TARGET      = 0xE206,
    SEM_IMMUTABLE_ASSIGN     = 0xE207,
    SEM_PRIVATE_ACCESS       = 0xE208,  // private field accessed outside its class
    SEM_OVERRIDE_NO_BASE     = 0xE209,  // [override] with no [dynamic] base
    SEM_OVERRIDE_SIG_MISMATCH= 0xE20A,  // [override] signature differs from the base
    SEM_PARAM_OVERFLOW       = 0xE20B,  // more parameters than the VM calling convention passes

    // --- 0xE4xx library / #include system ------------------------------
    LIB_NO_RESOLVER          = 0xE401,  // no library/include resolver installed
    LIB_NOT_FOUND            = 0xE402,  // library or module missing
    LIB_NO_NATIVE            = 0xE403,  // native library (.so) missing/unloadable
    LIB_SYMBOL_MISSING       = 0xE404,  // export symbol not found in .so
    LIB_DECLARATIONS_ONLY    = 0xE405,  // no native backend behind declarations

    // --- 0xE3xx codegen / IR -------------------------------------------
    CG_REGISTER_EXHAUSTED    = 0xE301,
    CG_UNKNOWN_OPCODE        = 0xE302,
    CG_INTERNAL              = 0xE303,

    // --- 0xE5xx native compiler ----------------------------------------
    NAT_ASM_FAILED           = 0xE501,  // stdlib assembly errors
    NAT_OBJECT_MALFORMED     = 0xE502,  // ELF object did not parse
    NAT_RELOC_UNSUPPORTED    = 0xE503,  // non-PC32 relocation in library object
    NAT_NO_TARGET            = 0xE504,  // no code produced

    // --- 0xE6xx VM / engine ---------------------------------------------
    VM_UNRESOLVED_EXTERN     = 0xE601,  // extern slot null at call time
    VM_EXT_CALL_FAILED       = 0xE602,
    VM_NATIVE_FAULT          = 0xE603,  // SIGSEGV/ILL/... in native image
    VM_STACK_OVERFLOW        = 0xE604,
    VM_DIVISION_BY_ZERO      = 0xE605,
    VM_INVALID_MEMORY        = 0xE606,
    VM_TIMEOUT               = 0xE607,
    VM_INVALID_BYTECODE      = 0xE608,  // load-time validation rejected the image (G1)

    // --- 0xE7xx CLI / usage ---------------------------------------------
    CLI_UNKNOWN_ARGUMENT     = 0xE701,
    CLI_INVALID_VALUE        = 0xE702,
    CLI_FILE_NOT_FOUND       = 0xE703,
    CLI_MEMORY_TOO_LARGE     = 0xE704,
    CLI_EXCEPTION            = 0xE705,

    // --- warnings ---------------------------------------------------------
    WARN_INCLUDE_NO_NATIVE   = 0xE901,  // file-form include without native backend
    WARN_UNSIZED_MEMORY      = 0xE902,  // asm memory operand without size hint
    WARN_UNREACHABLE_CODE    = 0xE903,  // code after return/halt
};

// Severity of a diagnostic.
enum class Severity {
    Error,
    Warning,
    Info,
    Note,
};

// One rendered diagnostic.
struct Diagnostic {
    DiagnosticCode code;
    Severity severity;
    std::string message;         // primary, one-line description
    std::string file;            // source file (may be empty for CLI)
    size_t line = 0;             // 1-based; 0 = unknown
    size_t column = 0;           // 1-based; 0 = unknown
    std::string excerpt;         // the offending source line (optional)
    std::vector<std::string> notes;       // "note: ..." lines
    std::vector<std::string> details;     // -vvv internal detail lines
};

// Verbosity level set by -v / -vv / -vvv (0 = default).
enum class Verbosity : int {
    Quiet   = 0,   // errors only, single line
    Normal  = 1,   // errors + warnings, one line
    Context = 2,   // -v:    source excerpts, carets, notes
    Info    = 3,   // -vv:   info diagnostics, suggestions
    Debug   = 4,   // -vvv:  internal detail lines
};

// Collects diagnostics from every pipeline stage and renders them to
// stderr at the configured verbosity.
class DiagnosticEngine {
public:
    static DiagnosticEngine& instance();

    // Report one diagnostic; rendering is deferred to flush-time so the
    // whole pipeline can sort/deduplicate if needed. Also kept in the
    // in-memory list for tests.
    void report(Diagnostic d);

    // Convenience emitters.
    void error(DiagnosticCode code, const std::string& message,
               const std::string& file = "", size_t line = 0, size_t column = 0);
    void warning(DiagnosticCode code, const std::string& message,
                 const std::string& file = "", size_t line = 0, size_t column = 0);
    void info(DiagnosticCode code, const std::string& message,
              const std::string& file = "", size_t line = 0, size_t column = 0);
    void note(const std::string& message,
              const std::string& file = "", size_t line = 0, size_t column = 0);

    // Add detail lines to the most recent diagnostic (-vvv payload).
    void attach_detail(const std::string& line);
    // Set the source excerpt + line on the most recent diagnostic.
    void attach_excerpt(const std::string& text, size_t line);
    // Add a note to the most recent diagnostic.
    void attach_note(const std::string& line);

    void set_verbosity(Verbosity v) { verbosity_ = v; }
    Verbosity verbosity() const { return verbosity_; }

    // Enable/disable colored carets (default: isatty).
    void set_color(bool on) { color_ = on; }

    const std::vector<Diagnostic>& diagnostics() const { return diagnostics_; }
    bool has_errors() const;
    size_t error_count() const { return error_count_; }
    size_t warning_count() const { return warning_count_; }

    // Print all buffered diagnostics to stderr. Each stage calls this once
    // it finishes (or the driver calls it after the pipeline).
    void flush();

    void clear();

private:
    DiagnosticEngine() = default;

    void render(const Diagnostic& d) const;
    std::string code_string(DiagnosticCode code) const;
    std::string severity_label(Severity s) const;
    const char* severity_color(Severity s) const;

    std::vector<Diagnostic> diagnostics_;
    Verbosity verbosity_ = Verbosity::Normal;
    bool color_ = false;
    size_t error_count_ = 0;
    size_t warning_count_ = 0;
};

} // namespace DemiLanguage
