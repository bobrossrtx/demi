#include "diagnostics.hpp"
#include <unistd.h>
#include <algorithm>
#include <cstdio>
#include <sstream>

namespace DemiLanguage {

DiagnosticEngine& DiagnosticEngine::instance() {
    static DiagnosticEngine engine;
    return engine;
}

std::string DiagnosticEngine::code_string(DiagnosticCode code) const {
    char buf[8];
    std::snprintf(buf, sizeof(buf), "0x%04X", static_cast<uint16_t>(code));
    return buf;
}

std::string DiagnosticEngine::severity_label(Severity s) const {
    switch (s) {
        case Severity::Error:   return "error";
        case Severity::Warning: return "warning";
        case Severity::Info:    return "info";
        case Severity::Note:    return "note";
    }
    return "message";
}

const char* DiagnosticEngine::severity_color(Severity s) const {
    switch (s) {
        case Severity::Error:   return "\033[31m"; // red
        case Severity::Warning: return "\033[33m"; // yellow
        case Severity::Info:    return "\033[36m"; // cyan
        case Severity::Note:    return "\033[90m"; // bright black
    }
    return "";
}

void DiagnosticEngine::report(Diagnostic d) {
    if (d.severity == Severity::Error) ++error_count_;
    else if (d.severity == Severity::Warning) ++warning_count_;
    diagnostics_.push_back(std::move(d));
}

void DiagnosticEngine::error(DiagnosticCode code, const std::string& message,
                             const std::string& file, size_t line, size_t column) {
    report({code, Severity::Error, message, file, line, column, {}, {}, {}});
}

void DiagnosticEngine::warning(DiagnosticCode code, const std::string& message,
                               const std::string& file, size_t line, size_t column) {
    report({code, Severity::Warning, message, file, line, column, {}, {}, {}});
}

void DiagnosticEngine::info(DiagnosticCode code, const std::string& message,
                            const std::string& file, size_t line, size_t column) {
    report({code, Severity::Info, message, file, line, column, {}, {}, {}});
}

void DiagnosticEngine::note(const std::string& message,
                            const std::string& file, size_t line, size_t column) {
    report({DiagnosticCode::CG_INTERNAL, Severity::Note, message, file, line, column, {}, {}, {}});
}

void DiagnosticEngine::attach_detail(const std::string& line) {
    if (!diagnostics_.empty()) diagnostics_.back().details.push_back(line);
}

void DiagnosticEngine::attach_excerpt(const std::string& text, size_t line) {
    if (diagnostics_.empty()) return;
    diagnostics_.back().excerpt = text;
    diagnostics_.back().line = line;
}

void DiagnosticEngine::attach_note(const std::string& line) {
    if (!diagnostics_.empty()) diagnostics_.back().notes.push_back(line);
}

bool DiagnosticEngine::has_errors() const {
    return error_count_ > 0;
}

void DiagnosticEngine::flush() {
    for (const auto& d : diagnostics_) render(d);
    diagnostics_.clear();
}

void DiagnosticEngine::clear() {
    diagnostics_.clear();
    error_count_ = 0;
    warning_count_ = 0;
}

void DiagnosticEngine::render(const Diagnostic& d) const {
    // Severity gate: infos only at -vv and above; notes always follow their
    // parent and are printed inside the block below.
    if (d.severity == Severity::Info && static_cast<int>(verbosity_) < static_cast<int>(Verbosity::Info))
        return;
    if (d.severity == Severity::Warning && static_cast<int>(verbosity_) < static_cast<int>(Verbosity::Normal))
        return;

    const bool use_color = color_ && isatty(STDERR_FILENO);
    const char* sev_color = use_color ? severity_color(d.severity) : "";
    const char* reset = use_color ? "\033[0m" : "";
    const char* dim = use_color ? "\033[90m" : "";
    const char* bold = use_color ? "\033[1m" : "";

    std::ostringstream out;

    // Head: error[0xE201]: message (file:line:col)
    out << sev_color << severity_label(d.severity) << reset
        << dim << "[" << code_string(d.code) << "]" << reset
        << bold << ": " << d.message << reset;
    if (!d.file.empty() || d.line > 0) {
        out << " " << dim << "(";
        if (!d.file.empty()) out << d.file;
        if (d.line > 0) {
            out << ":" << d.line;
            if (d.column > 0) out << ":" << d.column;
        }
        out << ")" << reset;
    }
    std::fprintf(stderr, "%s\n", out.str().c_str());

    // Source excerpt with caret at -v and above.
    if (static_cast<int>(verbosity_) >= static_cast<int>(Verbosity::Context) &&
        !d.excerpt.empty() && d.line > 0) {
        std::string gutter = std::to_string(d.line);
        std::fprintf(stderr, " %s | %s\n", gutter.c_str(), d.excerpt.c_str());

        size_t caret_col = d.column > 0 ? d.column - 1 : 0;
        if (caret_col >= d.excerpt.size()) caret_col = 0;
        std::string pad(gutter.size(), ' ');
        std::fprintf(stderr, " %s | %s%s%s\n", pad.c_str(),
                     std::string(caret_col, ' ').c_str(),
                     sev_color, "^");
    }

    // Notes at -v and above.
    if (static_cast<int>(verbosity_) >= static_cast<int>(Verbosity::Context)) {
        for (const auto& n : d.notes) {
            std::fprintf(stderr, " %snote:%s %s\n", dim, reset, n.c_str());
        }
    }

    // Internal detail lines at -vvv only.
    if (static_cast<int>(verbosity_) >= static_cast<int>(Verbosity::Debug)) {
        for (const auto& t : d.details) {
            std::fprintf(stderr, "   %s| %s%s\n", dim, t.c_str(), reset);
        }
    }
}

} // namespace DemiLanguage
