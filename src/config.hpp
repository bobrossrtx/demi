#pragma once
#include <string>
#include <cstddef>
#include <vector>
#include <cstdint>

// DemiEngine Version Information
#define DEMI_VERSION_MAJOR 1
#define DEMI_VERSION_MINOR 0
#define DEMI_VERSION_PATCH 0
#define DEMI_VERSION_STRING "0.1.0-alpha"

// Build information
#define DEMI_BUILD_DATE __DATE__
#define DEMI_BUILD_TIME __TIME__

// Engine capabilities
#define DEMI_SIMD_SUPPORT 1
#define DEMI_PREPROCESSOR_SUPPORT 1
#define DEMI_INCLUDE_SUPPORT 1
#define DEMI_FUSION_SUPPORT 1

// Memory limits for the VM (single source of truth; see cpu.cpp for the
// enforced clamps and system_info.hpp for host-memory auto-detection).
// With 64-bit addressing the VM can address the full range; the practical
// cap is 4 GB (registers hold addresses, bytecode imm64 operands, and
// memory is a single contiguous vector).
constexpr size_t DEMI_DEFAULT_MEMORY_SIZE = 1024 * 1024;           // 1MB default
constexpr size_t DEMI_MIN_MEMORY_SIZE = 256;                        // 256 bytes minimum (for tests)
constexpr size_t DEMI_MAX_MEMORY_SIZE = 4ULL * 1024 * 1024 * 1024;  // 4GB maximum

// Engine capability counts derived from the real engine definitions.
// These are computed from the engine headers/registry so --version output
// can never drift from the actual engine configuration.
namespace DemiVersionInfo {

// Total registers defined in the CPU register architecture
// (kept in sync with DemiEngine_Registers::Register::REGISTER_COUNT)
constexpr size_t REGISTER_COUNT = 138; // see cpu_registers.hpp Register::REGISTER_COUNT

// Opcodes defined in the CPU instruction-set enum (cpu.hpp enum Opcode)
// and the byte values that have no mnemonic assigned (reserved).
constexpr size_t OPCODES_DEFINED = 256; // enum entries in cpu.hpp enum Opcode
constexpr size_t OPCODES_RESERVED = 0;  // no unassigned byte values remain

// Opcodes with an executable dispatch path in the active dispatcher chain
// (inlined computed-goto table; op_handler slots count only when the
// switch or the consolidated dispatcher backs them). Measured 2026-12-10
// two ways with identical results: static analysis of the dispatch table
// and a live census executing every byte value 0x00-0xFF via raw --hex
// execution. The 34 non-dispatching values are ENTER/REP/MODEFLAG (no
// handler behind their slots) and the AVX-packed/MMX families (slots
// route to op_handler but no handler exists) - see
// docs/reference/OPCODE_STATUS.md for the per-family breakdown.
constexpr size_t OPCODES_DISPATCHABLE = 222;

// FPU operations registered (0xA0-0xB6: FLD..FUCOMPP)
constexpr size_t FPU_OPERATIONS = 23;

} // namespace DemiVersionInfo

// Enum for test filtering modes
enum class TestShowMode {
    ALL,      // Show all tests (default)
    FAILS,    // Show only failed tests
    SUCCESS   // Show only successful tests
};

enum class Architecture {
    AUTO,
    X86,
    X64
};

enum class AssemblyTarget {
    DemiBytecode,
    X86Elf32,
    X86Elf64
};

// Memory size mode
enum class MemorySizeMode {
    DEFAULT,    // Use default 1MB
    FIXED,      // Use a fixed size specified by user
    AUTO        // Auto-detect based on system memory
};class Config {
public:
    inline static bool debug = false;
    inline static bool trace = false;  // Runtime tracing enabled via .trace directive
    inline static bool verbose = false;  // Default to showing info messages
    inline static int verbosity = 0;     // -v/-vv/-vvv depth (0..4, see diagnostics.hpp)
    inline static bool running_tests = false;
    inline static bool compile_only = false;  // Run without debug outputs
    inline static bool extended_registers = false;  // Show extended register output
    inline static bool assembly_mode = false;  // Assembly mode enabled
    inline static bool memdump = false; // Print memory dump after execution if true
    inline static bool interactive = false; // Interactive REPL mode
    inline static bool debug_step = false; // Step-through debugger mode
    inline static bool debug_cli = false;  // GDB-style interactive CLI debugger (--debug-cli / -dc)
    inline static bool quiet_assembly_test = false;  // Quiet mode for assembly tests
    inline static bool grouped_assembly_output = false;  // Unit-test style grouped output for assembly tests
    inline static bool quiet = false;  // Global quiet mode - suppress logs and only show results
    inline static bool test_mode = false;  // Test mode - suppress verbose logs during testing
    inline static bool run_unit_tests_requested = false;   // -t/-ut seen (deferred dispatch)
    inline static bool run_asm_tests_requested = false;    // -at/-atq seen (deferred dispatch)
    inline static std::vector<std::string> unit_test_inputs;   // paths/tests for -t/-ut
    inline static std::vector<std::string> asm_test_inputs;    // paths for -at/-atq
    inline static bool asm_tests_quiet_requested = false;  // -atq seen

    // Benchmarks (--benchmark / -b and --benchmark-* options)
    inline static bool run_benchmarks_requested = false;      // -b/--benchmark seen (deferred dispatch)
    inline static bool benchmark_mode = false;                // Benchmark execution active
    inline static std::vector<std::string> benchmark_inputs;  // Paths for -b (empty -> benchmarks/)
    inline static size_t benchmark_default_iterations = 10;   // --benchmark-iterations
    inline static size_t benchmark_default_warmup = 3;        // --benchmark-warmup
    inline static double benchmark_delay_ms = 1.0;            // --benchmark-delay (sleep between benchmarks, ms)
    inline static std::string benchmark_measure = "time";     // --benchmark-measure (time|instructions)
    inline static bool benchmark_measure_explicit = false;    // CLI --benchmark-measure overrides per-file .measure
    inline static std::string benchmark_filter = "";          // --benchmark-filter (name substring)
    inline static size_t benchmark_max = 50;                  // --benchmark-max (cap on benchmarks run)
    inline static bool run_dem_benchmarks_requested = false;  // --benchmark-dem seen (deferred dispatch)
    inline static std::vector<std::string> dem_benchmark_inputs; // Paths for --benchmark-dem (empty -> benchmarks/demi/)
    inline static bool dem_benchmark_compile = false;         // --benchmark-compile: also measure the compile pipeline per .dem
    inline static bool test_debug = false;  // Test debug mode - verbose output for test diagnostics
    inline static bool sandbox_enabled = false;  // --sandbox: enable sandbox mode
    inline static bool allow_read  = false;     // --allow-read: allow host file reads in sandbox
    inline static bool allow_write = false;     // --allow-write: allow host file writes in sandbox
    inline static bool allow_exec  = false;     // --allow-exec: allow fork+execve in sandbox
    inline static bool allow_ioctl = false;    // --allow-ioctl: allow raw ioctl in sandbox
    inline static std::string vfs_container = "/tmp/demi_sandbox.vfs";  // --vfs-container: VFS container path
    inline static bool assembly_test_debug = false;  // Assembly test debug mode - verbose output for assembly test diagnostics
    inline static std::string test_select = "";  // Select specific test(s) by name (comma-separated)
    inline static bool show_test_metadata = false;  // Show test metadata (description, author, category, tags)
    inline static TestShowMode test_show_mode = TestShowMode::ALL;  // Test filtering mode
    inline static std::string debug_file = "debug.log";
    inline static std::string program_file = "";  // Hex file input
    inline static std::string assembly_file = "";  // Assembly source file
    inline static std::string assembly_output = "";  // Assembly bytecode output file (for -ao option)
    inline static std::string hex_out = "";  // Output assembled bytecode as a string hex byte array
    inline static std::string output_name = "";  // Output name for compiled executable
    inline static std::string entry_point_symbol = "_start";  // Entry point symbol name
    inline static bool profiling = false;  // Opcode profiling enabled
    inline static int error_count = 0;

    // FZ-001: instruction budget for guest execution. 0 = unlimited.
    // Default 1e9 bounds a runaway guest to minutes of CPU, not forever.
    inline static uint64_t max_steps = 1000000000ULL;

    // Architecture detection and warning state
    inline static Architecture architecture = Architecture::AUTO;
    // DBC1 container mode flag (G2), set by the bytecode loader from
    // container byte 5: -1 = no container seen, 0 = 32-bit payload,
    // 1 = 64-bit payload. Used for VM mode selection only when
    // architecture is AUTO (explicit -x86/-x64 override it).
    inline static int dbc1_mode = -1;
    inline static AssemblyTarget assembly_target = AssemblyTarget::DemiBytecode;
    inline static bool debug_info = false;         // Emit DWARF debug sections in compiled binaries
    inline static bool listing = false;            // Generate .lst listing file
    inline static bool warn_all = true;            // Enable assembler warnings
    inline static bool warn_error = false;         // Treat warnings as errors
    inline static bool shared_library = false;     // Generate shared library (.so) instead of executable
    inline static bool arch_warn_silenced = false;
    inline static bool arch_warn_printed = false;

    // Memory configuration (--memory flag; applied when constructing the CPU)
    inline static MemorySizeMode memory_mode = MemorySizeMode::DEFAULT;
    inline static size_t memory_size = DEMI_DEFAULT_MEMORY_SIZE;  // Configured memory size
    inline static std::string memory_size_str = "";  // Original memory size string for display
};

// Declare device initialization for use in tests and main
class CPU;
void initialize_devices(CPU* cpu = nullptr);
void run_repl();
void run_step_debug(const std::vector<uint8_t>& program, uint32_t entry_addr = 0);
