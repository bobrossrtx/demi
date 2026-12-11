#include "demi_benchmark_executor.hpp"
#include "../language/codegen/stdlib_loader.hpp"
#include "../language/codegen/library_manager.hpp"
#include <fmt/format.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>

namespace {

// Resolve .demh includes the same way the REPL/main pipeline does: relative
// to the benchmark file's directory, then the repo's stdlib/ directory.
DemiLanguage::Parser::IncludeResolver make_include_resolver(const std::string& source_path) {
    return [source_path](const std::string& name) -> std::string {
        namespace fs = std::filesystem;
        std::vector<fs::path> candidates;
        if (!source_path.empty()) {
            candidates.push_back(fs::path(source_path).parent_path() / name);
        }
        candidates.push_back(fs::path("stdlib") / name);
        candidates.push_back(name);
        for (const auto& p : candidates) {
            std::ifstream f(p, std::ios::binary);
            if (f) {
                std::stringstream buf;
                buf << f.rdbuf();
                return buf.str();
            }
        }
        return "";
    };
}

} // namespace

namespace Testing {

namespace {

// Trim ASCII whitespace at both ends (for // expect: comparison).
std::string trim_ws(const std::string& s) {
    const char* ws = " \t\r\n";
    size_t b = s.find_first_not_of(ws);
    if (b == std::string::npos) return "";
    size_t e = s.find_last_not_of(ws);
    return s.substr(b, e - b + 1);
}

} // namespace

DemiBenchMeta DemiBenchmarkExecutor::parse_conventions(const std::string& source) const {
    DemiBenchMeta meta;
    // Comment lines look like "  // category: Foo" / "// expect: smoke".
    // Accept leading whitespace, case-insensitive directive names, and both
    // "\n"-separated lines of any line ending.
    size_t pos = 0;
    bool first_comment_line = true;
    while (pos < source.size()) {
        size_t eol = source.find('\n', pos);
        std::string line = source.substr(pos, (eol == std::string::npos) ? std::string::npos : eol - pos);
        pos = (eol == std::string::npos) ? source.size() : eol + 1;

        // Strip a UTF-8 BOM on the very first line.
        size_t start = line.find_first_not_of(" \t\r");
        if (start == std::string::npos) continue;
        if (start > 0 && line.compare(0, 3, "\xEF\xBB\xBF") == 0 && line.size() >= 3) {
            start = line.find_first_not_of(" \t\r", 3);
            if (start == std::string::npos) continue;
        }

        // Only leading comment lines carry directives; stop at first code.
        if (line.compare(start, 2, "//") != 0) {
            if (!line.empty()) first_comment_line = false;
            if (!first_comment_line) break;
            continue;
        }

        std::string body = trim_ws(line.substr(start + 2));
        std::string lower;
        lower.reserve(body.size());
        for (char c : body) lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        if (lower.rfind("category:", 0) == 0) {
            meta.category = trim_ws(body.substr(9));
            first_comment_line = false; // a directive consumes its comment line
        } else if (lower.rfind("expect:", 0) == 0) {
            meta.expect = trim_ws(body.substr(7));
            first_comment_line = false;
        } else if (lower.rfind("name:", 0) == 0) {
            meta.name_hint = trim_ws(body.substr(5));
            first_comment_line = false;
        } else if (first_comment_line) {
            // Descriptive comment line: keep scanning for directives.
        } else {
            // First non-directive comment after directives/code ends scanning.
            break;
        }
    }
    return meta;
}

bool DemiBenchmarkExecutor::compile_source(const std::string& source,
                                           std::vector<uint8_t>& out_bytecode,
                                           std::string& first_error,
                                           const std::string& source_path,
                                           std::vector<std::string>* out_extern_symbols,
                                           std::vector<std::string>* out_extern_libraries) {
    using namespace DemiLanguage;
    Lexer lexer(source);
    auto tokens = lexer.tokenize();
    if (lexer.has_errors()) {
        first_error = lexer.get_errors().empty() ? "lex error" : lexer.get_errors().front();
        return false;
    }
    Parser parser(std::move(tokens));
    parser.set_include_resolver(make_include_resolver(source_path));
    parser.set_library_resolver([](const std::string& library,
                                   const std::string& module_path,
                                   std::string* version) -> std::string {
        return DemiLanguage::resolve_library_module(library, module_path, version);
    });
    auto mod = parser.parse();
    if (parser.has_errors()) {
        first_error = parser.get_errors().empty() ? "parse error" : parser.get_errors().front();
        return false;
    }
    SemanticAnalyzer sema;
    sema.analyze(*mod);
    if (sema.has_errors()) {
        first_error = sema.get_errors().empty() ? "semantic error" : sema.get_errors().front().message;
        return false;
    }
    IRGenerator codegen;
    codegen.set_native_target(Config::compile_only);
    auto result = codegen.generate(*mod);
    if (!codegen.get_errors().empty()) {
        first_error = codegen.get_errors().front();
        return false;
    }
    out_bytecode = std::move(result.bytecode);
    if (out_extern_symbols) *out_extern_symbols = result.extern_symbols;
    if (out_extern_libraries) *out_extern_libraries = result.extern_libraries;
    return true;
}

TestResult DemiBenchmarkExecutor::benchmark_one(const std::string& name,
                                                const std::string& category,
                                                const std::vector<uint8_t>& bytecode,
                                                const DemiBenchMeta& meta,
                                                const std::vector<std::string>& extern_symbols,
                                                const std::vector<std::string>& extern_libraries) {
    TestResult result(name);
    result.set_metadata("Demi benchmark: " + name, "demi", category, {"benchmark", "demi"});
    result.set_benchmark(true);

    const bool measure_instructions = (Config::benchmark_measure == "instructions");
    const size_t iterations = std::max<size_t>(1, Config::benchmark_default_iterations);
    const size_t warmup = std::max<size_t>(1, Config::benchmark_default_warmup);

    BenchmarkStats stats;
    stats.measure_type = measure_instructions ? "instructions" : "time";
    stats.warmup_iterations = warmup;

    // Console device writes (and SYS_PRINT_INT) go through std::cout, so a
    // scoped rdbuf redirect captures the program's stdout. Output is
    // suppressed for every iteration (benchmarks are for timing, not for
    // printing) and the final timed iteration's capture is kept for
    // // expect: validation.
    std::ostringstream captured;
    std::streambuf* orig_buf = std::cout.rdbuf();

    try {
        // Warmup: fresh CPU + devices per iteration, untimed.
        for (size_t i = 0; i < warmup; ++i) {
            CPU cpu(Config::memory_size);
            cpu.reset();
            cpu.set_allow_ioctl(Config::allow_ioctl);
        cpu.set_allow_exec(Config::allow_exec);
            initialize_devices(&cpu);
            if (!extern_symbols.empty()) {
                auto fns = DemiLanguage::load_library_symbols(extern_symbols, extern_libraries);
                if (fns) {
                    cpu.set_extern_symbols(std::move(*fns));
                    cpu.set_abi_block(DemiLanguage::stdlib_abi_block());
                }
            }
            std::ostringstream sink;
            std::cout.rdbuf(sink.rdbuf());
            cpu.execute(bytecode, 0, static_cast<size_t>(Config::max_steps));
            std::cout.rdbuf(orig_buf);
        }

        // Timed iterations. Time mode measures execute + legacy-register
        // sync; instructions mode counts executed VM instructions (the CPU
        // resets its own counter at execute() entry).
        for (size_t i = 0; i < iterations; ++i) {
            CPU cpu(Config::memory_size);
            cpu.reset();
            cpu.set_allow_ioctl(Config::allow_ioctl);
        cpu.set_allow_exec(Config::allow_exec);
            initialize_devices(&cpu);
            if (!extern_symbols.empty()) {
                auto fns = DemiLanguage::load_library_symbols(extern_symbols, extern_libraries);
                if (fns) {
                    cpu.set_extern_symbols(std::move(*fns));
                    cpu.set_abi_block(DemiLanguage::stdlib_abi_block());
                }
            }

            const bool last_iteration = (i + 1 == iterations);
            if (last_iteration) {
                captured.str("");
                captured.clear();
                std::cout.rdbuf(captured.rdbuf());
            } else {
                std::ostringstream sink;
                std::cout.rdbuf(sink.rdbuf());
            }

            if (measure_instructions) {
                cpu.execute(bytecode, 0, static_cast<size_t>(Config::max_steps));
                stats.iteration_times.push_back(
                    static_cast<double>(cpu.get_executed_instructions()));
            } else {
                auto t0 = std::chrono::high_resolution_clock::now();
                cpu.execute(bytecode, 0, static_cast<size_t>(Config::max_steps));
                cpu.sync_from_legacy_registers();
                auto t1 = std::chrono::high_resolution_clock::now();
                stats.iteration_times.push_back(
                    std::chrono::duration<double, std::milli>(t1 - t0).count());
            }

            std::cout.rdbuf(orig_buf);
        }
    } catch (const std::exception& e) {
        std::cout.rdbuf(orig_buf);
        result.set_error(fmt::format("execution failed: {}", e.what()));
        return result;
    }

    // Validation: with an // expect: marker, the final iteration's captured
    // stdout must CONTAIN the expected text (trailing whitespace ignored).
    // Statistics are computed first so a FAIL row still reports timings.
    stats.calculate_statistics();
    result.benchmark_stats = stats;
    if (!meta.expect.empty()) {
        std::string got = trim_ws(captured.str());
        std::string want = trim_ws(meta.expect);
        if (got.find(want) == std::string::npos) {
            std::string shown = got.substr(0, 60);
            result.set_error(fmt::format("expected output '{}' not found (got '{}')", want, shown));
            return result;
        }
    }

    result.set_execution_time(stats.measure_type == "time"
        ? stats.avg_time_ms : stats.avg_time_ms / 1000.0);
    return result;
}

TestResult DemiBenchmarkExecutor::benchmark_compile(const std::string& name,
                                                    const std::string& category,
                                                    const std::string& source,
                                                    const std::string& source_path) {
    TestResult result(name);
    result.set_metadata("Demi compile benchmark: " + name, "demi", category, {"benchmark", "demi", "compile"});
    result.set_benchmark(true);

    const size_t iterations = std::max<size_t>(1, Config::benchmark_default_iterations);
    const size_t warmup = std::max<size_t>(1, Config::benchmark_default_warmup);

    BenchmarkStats stats;
    stats.measure_type = "time";
    stats.warmup_iterations = warmup;

    using namespace DemiLanguage;
    try {
        for (size_t i = 0; i < iterations; ++i) {
            // Fresh pipeline objects per iteration; no CPU, no VM.
            auto t0 = std::chrono::high_resolution_clock::now();
            Lexer lexer(source);
            auto tokens = lexer.tokenize();
            Parser parser(std::move(tokens));
            parser.set_include_resolver(make_include_resolver(source_path));
            parser.set_library_resolver([](const std::string& library,
                                           const std::string& module_path,
                                           std::string* version) -> std::string {
                return DemiLanguage::resolve_library_module(library, module_path, version);
            });
            auto mod = parser.parse();
            SemanticAnalyzer sema;
            sema.analyze(*mod);
            IRGenerator codegen;
            codegen.set_native_target(Config::compile_only);
            auto ir = codegen.generate(*mod);
            auto t1 = std::chrono::high_resolution_clock::now();

            if (lexer.has_errors() || parser.has_errors() || sema.has_errors() ||
                !codegen.get_errors().empty()) {
                result.set_error("pipeline produced errors during timing");
                return result;
            }
            stats.iteration_times.push_back(
                std::chrono::duration<double, std::milli>(t1 - t0).count());
        }
    } catch (const std::exception& e) {
        result.set_error(fmt::format("compile timing failed: {}", e.what()));
        return result;
    }

    stats.calculate_statistics();
    result.benchmark_stats = stats;
    result.set_execution_time(stats.avg_time_ms);
    return result;
}

std::vector<TestResult> DemiBenchmarkExecutor::benchmark_files(const std::vector<std::string>& paths) {
    std::vector<TestResult> results;
    size_t ran_benchmarks = 0;

    for (const auto& path : paths) {
        std::ifstream file(path, std::ios::binary);
        if (!file) {
            TestResult result(path);
            result.set_metadata("Demi benchmark", "demi", "Demi", {"benchmark", "demi"});
            result.set_error("cannot open file");
            results.push_back(std::move(result));
            continue;
        }
        std::stringstream buf;
        buf << file.rdbuf();
        std::string source = buf.str();

        DemiBenchMeta meta = parse_conventions(source);

        // Identity: stem of the file name (fib.dem -> bench_fib), overridable
        // with a "// name: <x>" directive line.
        std::string stem = std::filesystem::path(path).stem().string();
        std::string name = meta.name_hint.empty() ? ("bench_" + stem) : meta.name_hint;
        std::string category = meta.category.empty() ? "Demi" : meta.category;
        std::string compile_name = name + " [compile]";

        auto filter_matches = [&name, &compile_name](const std::string& filter) {
            return name.find(filter) != std::string::npos ||
                   compile_name.find(filter) != std::string::npos;
        };

        // Filter (substring on the benchmark name, matching the [compile]
        // row too) and run cap — mirroring the .asm executor's behavior.
        // Skipped files do not consume the cap.
        if (!Config::benchmark_filter.empty() &&
            !filter_matches(Config::benchmark_filter)) {
            TestResult result(name);
            result.set_metadata("Demi benchmark", "demi", category, {"benchmark", "demi"});
            result.set_skipped(true);
            results.push_back(std::move(result));
            continue;
        }
        if (ran_benchmarks >= Config::benchmark_max) {
            TestResult result(name);
            result.set_metadata("Demi benchmark", "demi", category, {"benchmark", "demi"});
            result.set_skipped(true);
            results.push_back(std::move(result));
            continue;
        }

        // Compile once outside timing; a compile error is a FAIL row.
        std::vector<uint8_t> bytecode;
        std::string first_error;
        std::vector<std::string> extern_symbols;
        std::vector<std::string> extern_libraries;
        if (!compile_source(source, bytecode, first_error, path, &extern_symbols, &extern_libraries)) {
            TestResult result(name);
            result.set_metadata("Demi benchmark", "demi", category, {"benchmark", "demi"});
            result.set_benchmark(true);
            result.set_error("compile error: " + first_error);
            results.push_back(std::move(result));
            continue;
        }

        // Inter-benchmark delay before every executed benchmark (same rule
        // as the .asm executor: lets cache/branch state settle).
        if (ran_benchmarks > 0 && Config::benchmark_delay_ms > 0.0) {
            std::this_thread::sleep_for(
                std::chrono::duration<double, std::milli>(Config::benchmark_delay_ms));
        }
        ran_benchmarks++;

        results.push_back(benchmark_one(name, category, bytecode, meta, extern_symbols, extern_libraries));

        if (Config::dem_benchmark_compile) {
            results.push_back(benchmark_compile(name + " [compile]", category, source, path));
        }
    }
    return results;
}

} // namespace Testing
