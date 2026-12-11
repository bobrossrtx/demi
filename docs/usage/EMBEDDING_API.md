# Embedding Demi (`libdemi`)

Demi is designed to be a standalone, general-purpose Virtual Machine, but you can also safely host it inside parent applications to execute untrusted user code. A public Embedded API (`demi/engine.hpp`) is available for this purpose.

## Supported Languages and Bindings
Currently, the core engine SDK exposes public headers under `include/demi/`:
- C++ API: `include/demi/engine.hpp`
- C API: `include/demi/engine_c_api.h`

You do **NOT** need to write JNI code directly inside the Demi Engine! By compiling `demi` into a shared library (`libdemi.so` / `libdemi.dll`), you can immediately bind it externally using FFI wrappers:

- **Java / JVM via JNA (Java Native Access)**: The recommended way to embed `demi-engine` into a **Minecraft Mod** or Java EE backend. You parse our C bindings straight from Java without any extra C++ middleware.
- **Python via CTypes**: Direct import of `libdemi.so`.
- **C# via P/Invoke**: Directly use DllImport on our exported C wrapper.
- **C/C++**: Native API for game engines or low-level integrations.

## Thread-safety contract

One `demi::Engine` / `demi_engine_t` instance is not thread-safe. You must not call into the same engine concurrently from multiple threads.

Multiple engine instances are safe to run in parallel (each instance owns its own CPU, memory, and sandbox state).

All callbacks (hooks) execute synchronously on the calling thread, during the engine call that triggered them.

## Security Posture

When hosting Demi, it is highly recommended to instantiate the configuration with both Sandbox and Strict I/O enabled to prevent Remote Code Execution (RCE) and Denial of Service (DoS):

```cpp
#include <demi/engine.hpp>

int main() {
    demi::Config config;
    config.enable_sandbox = true;
    config.strict_io = true;
    config.io_root_path = "/safe/vfs/directory"; // Jails file I/O
    config.max_execution_ticks = 100'000'000;    // Cap execution to prevent infinite loop DoS

    demi::Engine vm(config);
    // ... load binary and run ...
}
```

### Sandbox Protections
When `--sandbox` (or `enable_sandbox`) is enabled:
- **File I/O**: Intercepted and routed through a Virtual File System (VFS).
- **Directory Traversal**: Jailed strictly to `io_root_path`. Expressions like `../../etc/passwd` are safely resolved within the jail path.
- **Process and Network Syscalls**: Syscalls like `fork`, `execve`, or `socket` immediately return errors or halt the VM with a security fault.

### Watchdog Protection
When allowing untrusted assembly code, infinite loops (e.g. `loop: JMP loop`) can tie up the host thread. `max_execution_ticks` creates a quota system; if the VM executes more instructions than allowed, `run()` returns with the completion reason `WATCHDOG_TIMEOUT` instead of running forever.

### Process-Control Syscalls (fork/execve/waitpid)
These syscalls replace or duplicate the host process, so they are gated
in **all** modes behind `Config::allow_exec` (C++:
`config.allow_exec = true`; CLI: `-allow-exec`). Default **off**: an
untrusted guest cannot fork or execve unless you opt in. When gated, the
syscall reports a security fault and the guest sees `-EPERM`.

### Bytecode Validation (load-time gate)
`load_executable()` (and the C helper `demi_engine_load_executable()`) validates
the program image before any byte reaches the dispatcher: every instruction
reachable from the entry point must be complete, name a handler, use in-range
register indexes, and jump only to in-image targets. Malformed images are
rejected with `INVALID_BINARY` and a `PC 0x...: reason` message -- guest
bytecode is treated as untrusted. The validation covers exactly what the CPU
can execute; unreachable bytes (data sections) are never decoded. During the
v0.1.0 transition window, setting `DEMI_BYTECODE_PERMISSIVE=1` in the
environment downgrades the rejection to a warning on stderr.

The C helper `demi_engine_default_config()` defaults to **5,000,000 ticks**
(5 million); `demi_engine_sandboxed_config()` defaults to 100 million. The
plain C++ `demi::Config` default constructor leaves the watchdog disabled
(`max_execution_ticks = 0`), so set it explicitly when embedding. Set to `0`
to disable the watchdog entirely (only do this for trusted code).

You can configure this in `demi_config_t`:

```c
demi_config_t cfg = demi_engine_default_config();
cfg.max_execution_ticks = 100'000'000;  // 100M for heavy workloads
demi_engine_t vm = demi_engine_create(&cfg);
```

Or in the C++ API:

```cpp
demi::Config config;
config.max_execution_ticks = 100'000'000;  // 100M ticks
demi::Engine vm(config);
```

> **Penetration test note (2026-06-09):** Prior to this default, `max_execution_ticks`
> was 0 (unlimited). A tight `JMP` loop consumed 100% CPU indefinitely with no
> termination. The 5M default prevents this. See `notes/demi/pentest-c-engine-api.md`
> for the full report.

## Virtual Memory & VRAM Hooking

If you are embedding Demi in a game (for example a Minecraft mod), you map memory regions manually and intercept writes to implement "VRAM" or memory-mapped I/O:

```cpp
vm.set_memory_write_hook(0xA000, 0xB000, [](uint64_t addr, uint8_t value) {
    // This callback happens sequentially whenever the VM writes to VRAM
    update_game_texture(addr - 0xA000, value);
});
```

## System Call & Standard I/O Interception

You can hook Linux-style syscalls (`INT 0x80`) and standard I/O (stdout, stdin) triggered by the VM. This is extremely powerful for redirecting print statements (`sys_write` to FD 1 or 2) directly into your parent application's logging or console windows, rather than the host's actual stdout.

## Quickstart (C++)

```cpp
#include <demi/engine.hpp>
#include <fstream>
#include <iostream>
#include <vector>

static std::vector<uint8_t> read_file(const char* path) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) throw std::runtime_error("failed to open file");
    auto size = static_cast<size_t>(f.tellg());
    f.seekg(0, std::ios::beg);
    std::vector<uint8_t> buf(size);
    f.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(size));
    return buf;
}

int main(int argc, char** argv) {
    const char* program_path = (argc > 1) ? argv[1] : "hello.hex";

    demi::Config cfg;
    cfg.enable_sandbox = true;
    cfg.strict_io = true;
    cfg.io_root_path = "/safe/jail";
    cfg.max_execution_ticks = 10'000'000;

    demi::Engine vm(cfg);

    vm.set_stdout_hook([](int fd, const std::vector<uint8_t>& data) {
        std::cout << "[guest fd=" << fd << "] " << std::string(data.begin(), data.end());
    });

    auto program = read_file(program_path);
    if (!vm.load_executable(program, 0x1000)) {
        std::cerr << "load failed: " << vm.last_error() << "\n";
        return 1;
    }

    auto result = vm.run();
    (void)result;
    return 0;
}
```

## Quickstart (C)

```c
#include <demi/engine_c_api.h>
#include <stdio.h>
#include <stdlib.h>

static void on_stdout(int fd, const uint8_t* data, size_t size, void* user) {
    (void)user;
    fprintf(stdout, "[guest fd=%d] %.*s", fd, (int)size, (const char*)data);
}

int main(void) {
    demi_config_t cfg = demi_engine_sandboxed_config("/safe/jail");
    cfg.max_execution_ticks = 10 * 1000 * 1000;

    demi_engine_t vm = demi_engine_create(&cfg);
    if (!vm) {
        fprintf(stderr, "failed to create engine\n");
        return 1;
    }

    demi_engine_set_stdout_hook(vm, on_stdout, NULL);

    /* Load your bytecode here (omitted for brevity). */
    /* demi_engine_load_executable(vm, bytes, size, 0x1000); */

    demi_result_t r = (demi_result_t)demi_engine_run(vm);
    (void)r;

    demi_engine_destroy(vm);
    return 0;
}
```

### Standard I/O Hooks
```cpp
// Redirect stdout/stderr from the VM
vm.set_stdout_hook([](int fd, const std::vector<uint8_t>& data) {
    std::string text(data.begin(), data.end());
    my_game_engine_log(text);
});

// Provide stdin iteratively to the VM
vm.set_stdin_hook([](size_t max_count, std::vector<uint8_t>& data) {
    std::string input = get_user_console_input();
    data.assign(input.begin(), input.end());
});
```

```c
static void on_stdin(size_t max_count, uint8_t* data, size_t* out_size, void* user_data) {
    const char* text = (const char*)user_data;
    size_t n = strlen(text);
    if (n > max_count) n = max_count;
    memcpy(data, text, n);
    *out_size = n;
}

demi_engine_set_stdin_hook(vm, on_stdin, (void*)"hello from host\n");
```

See embedding examples:
- `examples/embedding/embedding_05_stdin_cpp`
- `examples/embedding/embedding_06_stdin_c`

### Full Syscall Hooking
If you need complete control over how an operating system is emulated within your sandbox, you can override system calls directly and optionally bypass the VM's built-in handlers:

```cpp
vm.set_syscall_hook([](uint32_t syscall_id, uint32_t arg1, uint32_t arg2, uint32_t arg3, uint32_t arg4, uint32_t arg5, int32_t& result) -> bool {
    if (syscall_id == 1) { // sys_exit (i386 convention used by the VM)
        my_custom_exit_logger();
        result = 0;
        return true; // Bypass default Demi processing
    }
    return false; // Let Demi handle it (Sandbox/VFS logic)
});
```

Using the API ensures the complexities of internal subsystems (`cpu.hpp`, 138 registers, memory mappings) are cleanly decoupled from the embedding host.

### Program load base note
When loading raw assembled blobs that use label addresses directly for syscalls (e.g. `LOAD_IMM RCX, msg`), those label values are offsets in the emitted blob. In that case, load at base `0` (or assemble with an explicit origin) so guest pointers line up with VM memory.

## Callback lifetime rules

For both the C++ and C APIs, hooks are invoked synchronously. You must ensure:

- The hook function pointer (C) or callable (C++) remains valid until you clear it or destroy the engine.
- Any `user_data` passed to C hooks remains valid for the same lifetime.

## Notes for common FFI layers

### Python (ctypes)

- Prefer `ctypes.CFUNCTYPE` for callbacks and keep a Python reference to the callback object for the entire time the engine might call it.
- Treat `const uint8_t*` buffers passed to callbacks as valid only for the duration of the callback.

### Java (JNA)

- Use `Callback` interfaces for hooks.
- Keep a strong reference to callback objects; do not let them be garbage collected.
- Match `size_t` with `NativeLong` on the Java side.

### C# (P/Invoke)

- Use `UnmanagedFunctionPointer` delegates for hooks and store them in a field to avoid GC.
- Use `UIntPtr` for `size_t` and `ulong` for `uint64_t`.

### Rust (bindgen)

- Prefer generating bindings from `include/demi/engine_c_api.h`.
- Store callback function pointers in a stable location and pass a `*mut c_void` as context.
