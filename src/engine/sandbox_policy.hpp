#pragma once
#include <cstdint>

#include "syscalls.hpp"

namespace demi {
namespace sandbox {

enum class SyscallResult { 
    ALLOWED, 
    DENIED, 
    HANDLED_INTERNALLY 
};

class SyscallDispatcher {
    bool enable_sandbox_;
    bool allow_read_  = false;
    bool allow_write_ = false;
    bool allow_exec_  = false;
    bool allow_ioctl_ = false;

public:
    explicit SyscallDispatcher(bool enable_sandbox) : enable_sandbox_(enable_sandbox) {}

    void set_allow_read(bool v)  { allow_read_  = v; }
    void set_allow_write(bool v) { allow_write_ = v; }
    void set_allow_exec(bool v)  { allow_exec_  = v; }
    void set_allow_ioctl(bool v) { allow_ioctl_ = v; }
    bool sandbox_enabled() const { return enable_sandbox_; }

    SyscallResult validate_syscall(uint64_t syscall_id) const {
        if (!enable_sandbox_) return SyscallResult::ALLOWED;

        DemiEngine::Syscall sc = static_cast<DemiEngine::Syscall>(static_cast<uint32_t>(syscall_id));
        switch (sc) {
            case DemiEngine::Syscall::SYS_EXIT:
                return SyscallResult::ALLOWED;

            case DemiEngine::Syscall::SYS_READ:
                return allow_read_ ? SyscallResult::ALLOWED : SyscallResult::HANDLED_INTERNALLY;
            case DemiEngine::Syscall::SYS_WRITE:
                return allow_write_ ? SyscallResult::ALLOWED : SyscallResult::HANDLED_INTERNALLY;
            case DemiEngine::Syscall::SYS_OPEN:
                return (allow_read_ || allow_write_) ? SyscallResult::ALLOWED : SyscallResult::HANDLED_INTERNALLY;
            case DemiEngine::Syscall::SYS_CLOSE:
                return (allow_read_ || allow_write_) ? SyscallResult::ALLOWED : SyscallResult::HANDLED_INTERNALLY;

            case DemiEngine::Syscall::SYS_ACCESS:
            case DemiEngine::Syscall::SYS_GETDENTS:
                return allow_read_ ? SyscallResult::ALLOWED : SyscallResult::DENIED;
            case DemiEngine::Syscall::SYS_GETCWD:
                return allow_read_ ? SyscallResult::ALLOWED : SyscallResult::DENIED;
            case DemiEngine::Syscall::SYS_READLINK:
                return allow_read_ ? SyscallResult::ALLOWED : SyscallResult::DENIED;
            case DemiEngine::Syscall::SYS_STAT:
            case DemiEngine::Syscall::SYS_FSTAT:
                return allow_read_ ? SyscallResult::ALLOWED : SyscallResult::HANDLED_INTERNALLY;
            case DemiEngine::Syscall::SYS_UNLINK:
            case DemiEngine::Syscall::SYS_MKDIR:
            case DemiEngine::Syscall::SYS_RMDIR:
            case DemiEngine::Syscall::SYS_CREAT:
                // Same posture as WRITE: with --allow-write the host
                // filesystem is reachable; without it these are handled
                // internally against the VirtualDisk container (when one is
                // attached), which is itself the jail.
                return allow_write_ ? SyscallResult::ALLOWED : SyscallResult::HANDLED_INTERNALLY;
            case DemiEngine::Syscall::SYS_LSEEK:
                // Same posture as READ/WRITE: with host access flags granted
                // the guest talks to the host kernel directly; without them
                // the vdisk path handles it internally (synthetic fds).
                return (allow_read_ || allow_write_) ? SyscallResult::ALLOWED : SyscallResult::HANDLED_INTERNALLY;
            case DemiEngine::Syscall::SYS_IOCTL:
                return allow_ioctl_ ? SyscallResult::ALLOWED : SyscallResult::DENIED;

            case DemiEngine::Syscall::SYS_FORK:
            case DemiEngine::Syscall::SYS_WAITPID:
                return allow_exec_ ? SyscallResult::ALLOWED : SyscallResult::DENIED;
            case DemiEngine::Syscall::SYS_EXECVE:
                return allow_exec_ ? SyscallResult::ALLOWED : SyscallResult::DENIED;

            case DemiEngine::Syscall::SYS_SOCKET:
                return SyscallResult::DENIED;

            default:
                return SyscallResult::DENIED;
        }
    }
};

} // namespace sandbox
} // namespace demi
