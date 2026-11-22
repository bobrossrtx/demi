#pragma once

#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace DemiLanguage {

// Metadata from a library's library.conf.
struct LibraryManifest {
    std::string name;         // library_name — must match the directory
    std::string version;      // library_version
    std::string author;
    std::string description;
    std::string license;
    std::string native;       // native library filename (e.g. libdemi_stdlib.so)
    std::string root;         // absolute path of the library directory
};

// Search a library by name and read its manifest. Order:
//   1. $DEMI_LIBRARY_PATH entries (colon-separated)
//   2. ./<name>            (development tree)
//   3. ~/.local/lib/demi/libraries/<name>   (installed libraries)
// A directory qualifies when library.conf exists and its library_name
// matches the requested name. nullopt when no root qualifies.
std::optional<LibraryManifest> find_library(const std::string& name);

// Read and parse a library.conf at an exact path. Returns nullopt when the
// file is missing; malformed lines are skipped.
std::optional<LibraryManifest> read_library_conf(const std::string& conf_path);

// Resolve a `#include Alias = <library.module.path>` to header source.
// Returns the file contents, or empty when the library or module is
// missing; fills *version with the library's library_version when found.
std::string resolve_library_module(const std::string& library,
                                   const std::string& module_path,
                                   std::string* version);

// Load the native shared objects for a program's externs: group symbols by
// their owning library, dlopen each library's `native` file from its root,
// and dlsym every symbol. Returns the function-pointer table in
// extern_symbols order (nullptr entries for intrinsics and file-include
// declarations). Fills *error and returns nullopt when a library or symbol
// cannot be resolved.
std::optional<std::vector<void*>> load_library_symbols(
    const std::vector<std::string>& extern_symbols,
    const std::vector<std::string>& extern_libraries,
    std::string* error = nullptr);

} // namespace DemiLanguage
