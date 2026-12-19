#include "library_manager.hpp"
#include "stdlib_loader.hpp"
#ifdef _WIN32
#include <windows.h>
// Minimal dlfcn shim over LoadLibrary/GetProcAddress: extern stdlib loading
// works against .dll builds on Windows; RTLD flags are Linux-only semantics.
#ifndef RTLD_NOW
#define RTLD_NOW 0
#endif
#ifndef RTLD_LOCAL
#define RTLD_LOCAL 0
#endif
static void* dlopen(const char* path, int) {
    return reinterpret_cast<void*>(::LoadLibraryA(path));
}
static void* dlsym(void* handle, const char* name) {
    return reinterpret_cast<void*>(::GetProcAddress(static_cast<HMODULE>(handle), name));
}
[[maybe_unused]] static int dlclose(void* handle) {
    return ::FreeLibrary(static_cast<HMODULE>(handle)) ? 0 : -1;
}
#else
#include <dlfcn.h>
#endif
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

namespace fs = std::filesystem;

namespace DemiLanguage {

std::optional<LibraryManifest> read_library_conf(const std::string& conf_path) {
    std::ifstream f(conf_path);
    if (!f) return std::nullopt;
    LibraryManifest m;
    m.root = fs::path(conf_path).parent_path().string();
    std::string line;
    while (std::getline(f, line)) {
        size_t hash = line.find('#');
        if (hash != std::string::npos) line = line.substr(0, hash);
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = line.substr(0, eq);
        std::string value = line.substr(eq + 1);
        // trim whitespace around the key; value must be a "quoted" string
        while (!key.empty() && (key.back() == ' ' || key.back() == '\t' || key.back() == '\r')) key.pop_back();
        size_t vs = value.find_first_not_of(" \t\r");
        if (vs != std::string::npos) value = value.substr(vs);
        if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
            value = value.substr(1, value.size() - 2);
        }
        if (key == "library_name") m.name = value;
        else if (key == "library_version") m.version = value;
        else if (key == "author") m.author = value;
        else if (key == "description") m.description = value;
        else if (key == "license") m.license = value;
        else if (key == "native") m.native = value;
    }
    return m;
}

std::optional<LibraryManifest> find_library(const std::string& name) {
    std::vector<fs::path> roots;
    if (const char* env = std::getenv("DEMI_LIBRARY_PATH")) {
        std::string paths = env;
#ifdef _WIN32
        // Windows list convention is ';': splitting on ':' would break
        // drive-letter entries (C:\...).
        const char separator = ';';
#else
        const char separator = ':';
#endif
        size_t start = 0;
        while (start <= paths.size()) {
            size_t end = paths.find(separator, start);
            std::string dir = end == std::string::npos
                ? paths.substr(start) : paths.substr(start, end - start);
            if (!dir.empty()) roots.push_back(fs::path(dir) / name);
            if (end == std::string::npos) break;
            start = end + 1;
        }
    }
    roots.emplace_back(name);  // development tree: ./stdlib
    const char* home = std::getenv("HOME");
#ifdef _WIN32
    if (!home) home = std::getenv("USERPROFILE");
#endif
    if (home) {
        roots.emplace_back(fs::path(home) / ".local/lib/demi/libraries" / name);
    }
#ifdef _WIN32
    // The `make install` root: per-user, no admin, and independent of
    // MSYS2 (HOME is unset in plain cmd/PowerShell sessions).
    if (const char* local = std::getenv("LOCALAPPDATA")) {
        roots.emplace_back(fs::path(local) / "Demi" / "lib" / "libraries" / name);
    }
#endif
    for (const auto& root : roots) {
        auto conf = read_library_conf((root / "library.conf").string());
        if (conf && conf->name == name) return conf;
    }
    return std::nullopt;
}

std::string resolve_library_module(const std::string& library,
                                   const std::string& module_path,
                                   std::string* version) {
    auto lib = find_library(library);
    if (!lib) {
        if (version) version->clear();
        return "";
    }
    if (version) *version = lib->version;
    // Module path resolution:
    //   io.console → io/console.demh   (leaf module)
    //   io         → io.demh           (umbrella: declares every
    //                                   sub-namespace in dotted form)
    std::string rel = module_path;
    for (auto& c : rel) {
        if (c == '.') c = '/';
    }
    fs::path root(lib->root);
    if (fs::path leaf = root / (rel + ".demh"); std::ifstream(leaf).good()) {
        std::ifstream f(leaf);
        std::stringstream buf;
        buf << f.rdbuf();
        return buf.str();
    }
    if (fs::path umbrella = root / (module_path + ".demh"); std::ifstream(umbrella).good()) {
        std::ifstream f(umbrella);
        std::stringstream buf;
        buf << f.rdbuf();
        return buf.str();
    }
    return "";
}

std::optional<std::vector<void*>> load_library_symbols(
    const std::vector<std::string>& extern_symbols,
    const std::vector<std::string>& extern_libraries,
    std::string* error) {
    // Group: library name → dlopen handle. Intrinsics and file-include
    // declarations (empty library) resolve to nullptr.
    std::unordered_map<std::string, void*> handles;
    auto open_library = [&](const std::string& lib) -> void* {
        auto it = handles.find(lib);
        if (it != handles.end()) return it->second;
        auto manifest = find_library(lib);
        void* handle = nullptr;
        if (manifest && !manifest->native.empty()) {
            fs::path so = fs::path(manifest->root) / manifest->native;
            if (!fs::exists(so)) {
                // Development layout keeps the built .so under build/.
                fs::path alt = fs::path(manifest->root) / "build" / manifest->native;
                if (fs::exists(alt)) so = alt;
            }
#ifdef _WIN32
            // The manifest names the Linux artifact (libdemi_stdlib.so);
            // MinGW builds the same library as a .dll. Prefer the .dll —
            // a stale Linux .so under build/ exists but cannot load as a
            // PE image, so it must not shadow the native variant.
            {
                std::string native = manifest->native;
                const size_t dot = native.rfind(".so");
                std::vector<fs::path> candidates;
                if (dot != std::string::npos) {
                    std::string dll_native = native;
                    dll_native.replace(dot, 3, ".dll");
                    candidates.push_back(fs::path(manifest->root) / dll_native);
                    candidates.push_back(fs::path(manifest->root) / "build" / dll_native);
                }
                candidates.push_back(so);
                candidates.push_back(fs::path(manifest->root) / "build" / native);
                for (const auto& candidate : candidates) {
                    if (fs::exists(candidate)) {
                        so = candidate;
                        break;
                    }
                }
            }
#endif
            handle = dlopen(so.string().c_str(), RTLD_NOW | RTLD_LOCAL);
        } else if (!lib.empty() && (lib.find('/') != std::string::npos ||
                                    lib.find(".so") != std::string::npos
#ifdef _WIN32
                                    || lib.find(".dll") != std::string::npos
#endif
                                    )) {
            // A bare shared-object path or system library name
            // ([dynamic("libc.so.6")], [dynamic("/path/libfoo.so")]).
            handle = dlopen(lib.c_str(), RTLD_NOW | RTLD_LOCAL);
        }
        handles[lib] = handle;  // cache misses too, to report once
        return handle;
    };

    std::vector<void*> fns;
    for (size_t i = 0; i < extern_symbols.size(); ++i) {
        const std::string& sym = extern_symbols[i];
        const std::string& lib = i < extern_libraries.size() ? extern_libraries[i] : std::string();
        if (sym.empty() || lib.empty()) {
            fns.push_back(nullptr);
            continue;
        }
        void* handle = open_library(lib);
        if (!handle) {
            if (error) *error = "native library for '" + lib + "' could not be loaded (set DEMI_LIBRARY_PATH or install to ~/.local/lib/demi/libraries)";
            return std::nullopt;
        }
        void* fn = dlsym(handle, sym.c_str());
        if (!fn) {
            if (error) *error = "symbol '" + sym + "' not found in library '" + lib + "'";
            return std::nullopt;
        }
        fns.push_back(fn);
    }
    return fns;
}

} // namespace DemiLanguage
