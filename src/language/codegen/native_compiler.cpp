#include "native_compiler.hpp"
#include "ir_generator.hpp"
#include "../../config.hpp"
#include "../../codegen/disa_compiler.hpp"
#include "../../codegen/elf_emitter.hpp"
#include <iostream>
#include <fstream>

namespace DemiLanguage {

bool compile_dem_to_native(const std::string& source_path,
                           const std::string& output_path,
                           const CodegenResult& result,
                           bool include_debug_info) {
    // Compile Demi bytecode → native x86-64. The string pool (.rodata) is
    // appended inside compile_program so LEA_RODATA RIP-relative targets
    // resolve against code_end. A bytecode→line map isn't available in the
    // .dem pipeline (the IR generator doesn't track one), so DWARF line
    // info is stub-only; section headers (.text/.rodata/.comment) still emit.
    CodeGen::DISAToX86Compiler compiler;
    auto native_code = compiler.compile_program(result.bytecode, 0, nullptr, true, &result.rodata);

    if (native_code.empty()) {
        std::cerr << "Error: Native compilation produced no code" << std::endl;
        return false;
    }

    std::cout << "Compiled to " << native_code.size() << " bytes of native x86-64 code" << std::endl;

    // Generate ELF executable — rodata_size = the string pool bytes the
    // compiler appended after the code (0 when none).
    CodeGen::ELFEmitter elf_emitter;
    elf_emitter.set_vm_memory_size(Config::memory_size);
    size_t rodata_size = compiler.rodata_used() ? result.rodata.size() : 0;
    auto elf_data = elf_emitter.generate_executable(native_code, "_start", include_debug_info, source_path,
        include_debug_info ? &compiler.get_line_entries() : nullptr, rodata_size);
    
    std::cout << "ELF image: " << elf_data.size() << " bytes" << std::endl;
    
    // Write to file, then make executable
    if (elf_emitter.write_to_file(elf_data, output_path)) {
        std::string cmd = "chmod +x " + output_path;
        if (std::system(cmd.c_str()) != 0) {
            std::cerr << "Warning: could not chmod +x " << output_path << std::endl;
        }
        std::cout << "Successfully compiled to: " << output_path << std::endl;
        std::string run_path = output_path;
        if (run_path.substr(0, 2) != "./" && run_path.find('/') == std::string::npos) {
            run_path = "./" + run_path;
        }
        std::cout << "Run with: " << run_path << std::endl;
        return true;
    }
    
    std::cerr << "Error: Failed to write ELF file" << std::endl;
    return false;
}

} // namespace DemiLanguage
