#pragma once
#include "assembler.hpp"
#include "ir.hpp"
#include "preprocessor.hpp"
#include "x86_backend.hpp"
#include <string>
#include <vector>
#include <cstdint>

namespace Assembler {

/**
 * Main assembler interface that combines lexing, parsing, and code generation
 */
class DemiAssembler {
public:
    DemiAssembler() = default;
    
    /**
     * Assemble assembly source code into bytecode
     * @param source Assembly source code string
     * @return Bytecode vector (empty if errors occurred)
     */
    std::vector<uint8_t> assemble_string(const std::string& source);
    
    /**
     * Assemble assembly source code into bytecode with base path for includes
     * @param source Assembly source code string
     * @param base_path Base directory path for resolving relative includes
     * @return Bytecode vector (empty if errors occurred)
     */
    std::vector<uint8_t> assemble_string(const std::string& source, const std::string& base_path);
    
    /**
     * Assemble assembly source file into bytecode
     * @param filename Path to assembly source file
     * @return Bytecode vector (empty if errors occurred)
     */
    std::vector<uint8_t> assemble_file(const std::string& filename);
    
    /**
     * Get all errors from the last assembly operation
     */
    const std::vector<std::string>& get_errors() const { return all_errors; }
    
    /**
     * Check if the last assembly operation had errors
     */
    bool has_errors() const { return !all_errors.empty(); }
    
    /**
     * Get symbol table from the last assembly operation
     */
    const std::unordered_map<std::string, Symbol>& get_symbols() const { return symbols; }
    
    /**
     * Get entry address from the last assembly operation
     */
    uint32_t get_entry_address() const { return entry_address; }
    
    /**
     * Get memory size set by .memory directive (0 if not set)
     */
    size_t get_memory_size() const { return memory_size; }
    
    /**
     * Set entry point symbol (default: "_start")
     * @param symbol Entry point symbol name
     */
    void set_entry_point_symbol(const std::string& symbol) { entry_point_symbol = symbol; }
    // Base address labels and absolute operands resolve against (defaults
    // to 0); forwarded to the DemiBytecode assembler engine.
    void set_base_address(uint32_t base) { base_address_ = base; }
    void set_target(AssemblyTarget target) { target_ = target; }
    AssemblyTarget get_target() const { return target_; }
    // Object container for native x86 output (ELF default; COFF for the
    // Windows-hosted --shared/.dll link). Ignored for DemiBytecode.
    void set_object_format(X86ObjectFormat format) { object_format_ = format; }
    X86ObjectFormat get_object_format() const { return object_format_; }

    // Get bytecode-to-source-line mapping (for DWARF debug info)
    const std::vector<std::pair<size_t, uint32_t>>& get_line_map() const { return bytecode_line_map; }
    
    /**
     * Clear all errors and reset state
     */
    void clear_errors();
    
    /**
     * Validate and print in-assembly tests from a source file
     * @param filename Path to assembly source file containing tests
     * @return Number of valid tests found
     */
    int validate_and_print_tests(const std::string& filename);

private:
    std::vector<std::string> all_errors;
    std::unordered_map<std::string, Symbol> symbols;
    uint32_t entry_address = 0;
    size_t memory_size = 0; // Memory size set by .memory directive
    std::string entry_point_symbol = "_start"; // Entry point symbol name
    uint32_t base_address_ = 0; // Base address for label resolution (ASM! splice)
    AssemblyTarget target_ = AssemblyTarget::DemiBytecode;
    X86ObjectFormat object_format_ = X86ObjectFormat::ELF;
    std::vector<std::pair<size_t, uint32_t>> bytecode_line_map;
    
    void collect_errors(const std::vector<std::string>& errors);
    std::string read_file(const std::string& filename);
    std::vector<uint8_t> assemble_internal(const std::string& source, const std::string& base_path, const std::string& listing_name = "");
};

/**
 * Convenience function to assemble a string of assembly code
 * @param source Assembly source code
 * @return Bytecode vector (empty if errors occurred)
 */
std::vector<uint8_t> assemble(const std::string& source);

/**
 * Convenience function to assemble an assembly file
 * @param filename Path to assembly source file
 * @return Bytecode vector (empty if errors occurred)
 */
std::vector<uint8_t> assemble_file(const std::string& filename);

} // namespace Assembler
