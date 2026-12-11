#pragma once
#include "../config.hpp"
#include "../engine/cpu.hpp"
#include "../language/lexer/lexer.hpp"
#include "../language/parser/parser.hpp"
#include "../language/semantic/semantic.hpp"
#include "../language/codegen/ir_generator.hpp"
#include "assembly_test_executor.hpp"
#include <string>
#include <vector>
#include <sstream>
#include <chrono>
#include <thread>
#include <algorithm>
#include <fstream>
#include <filesystem>
#include <unordered_set>

namespace Testing {

// Parsed conventions from a .dem benchmark source file:
//   // category: <X>   — optional (first comment line); groups output
//   // expect: <text>  — optional; final-iteration stdout must contain <text>
struct DemiBenchMeta {
    std::string category;   // empty -> caller applies the "Demi" default
    std::string expect;     // empty -> no stdout validation
    std::string name_hint;  // empty -> caller derives from the file stem
};

/**
 * Benchmarks .dem programs end to end: compiles each file once
 * (lexer -> parser -> semantic analysis -> IR generation), then measures
 * VM execution (fresh CPU + devices per iteration) with the same warmup/
 * timed-iteration statistics as the .asm benchmark executor. Optionally
 * also measures the compile pipeline itself per iteration
 * (--benchmark-compile -> Config::dem_benchmark_compile).
 */
class DemiBenchmarkExecutor {
public:
    /**
     * Benchmark every .dem file in `paths`.
     * @param paths .dem file paths (relative or absolute)
     * @return One TestResult per benchmarked program plus one extra
     *         "<name> [compile]" result per file when compile timing is on
     */
    std::vector<TestResult> benchmark_files(const std::vector<std::string>& paths);

private:
    DemiBenchMeta parse_conventions(const std::string& source) const;

    // Full compile pipeline for one source file; returns false and fills
    // `first_error` on any lexer/parser/semantic/codegen error.
    bool compile_source(const std::string& source, std::vector<uint8_t>& out_bytecode,
                        std::string& first_error, const std::string& source_path = "",
                        std::vector<std::string>* out_extern_symbols = nullptr,
                        std::vector<std::string>* out_extern_libraries = nullptr);

    // One benchmark: warmup + timed iterations, expect-validation on the
    // final iteration's captured stdout.
    TestResult benchmark_one(const std::string& name, const std::string& category,
                             const std::vector<uint8_t>& bytecode, const DemiBenchMeta& meta,
                             const std::vector<std::string>& extern_symbols = {},
                             const std::vector<std::string>& extern_libraries = {});

    // Compile-stage measurement: times lexer->parser->sema->IRGen per
    // iteration (no VM execution), always reported in ms.
    TestResult benchmark_compile(const std::string& name, const std::string& category,
                                 const std::string& source, const std::string& source_path = "");
};

} // namespace Testing
