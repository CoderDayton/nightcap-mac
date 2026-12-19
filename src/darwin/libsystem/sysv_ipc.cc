// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// System V semaphore and shared memory control. The get, op and attach calls
// share Linux's ABI and are generated; semctl and shmctl differ in their
// command numbers and in Darwin's packed semid_ds and shmid_ds.

#include <sys/ipc.h>
#include <sys/sem.h>
#include <sys/shm.h>

#include <cerrno>
#include <cstdarg>

#include "errno.h"
#include "generated/abi.h"
#include "generated/translate.h"
#include "registry.h"

namespace nightcap::darwin {
namespace {

// Darwin's union semun, passed by value through the variadic argument.
union Semun {
    int val;
    abi::semid_ds* buf;
    unsigned short* array;
};

abi::ipc_perm to_darwin(const ::ipc_perm& host) {
    abi::ipc_perm out{};
    out.uid = host.uid;
    out.gid = host.gid;
    out.cuid = host.cuid;
    out.cgid = host.cgid;
    out.mode = static_cast<std::uint16_t>(host.mode);
    out._seq = static_cast<std::uint16_t>(host.__seq);
    out._key = host.__key;
    return out;
}

// IPC_SET changes only the owner and the permission bits.
void apply(const abi::ipc_perm& darwin, ::ipc_perm& host) {
    host.uid = darwin.uid;
    host.gid = darwin.gid;
    host.mode = (host.mode & ~0777u) | (darwin.mode & 0777u);
}

int failed() {
    store_host_errno();
    return -1;
}

int darwin_semctl(int id, int number, int cmd, ...) {
    va_list args;
    va_start(args, cmd);
    const Semun arg = va_arg(args, Semun);
    va_end(args);
    const int host_cmd = generated::ipc_cmd_to_host(cmd, -1);
    errno = 0;
    switch (cmd) {
    case abi::DARWIN_IPC_STAT:
    case abi::DARWIN_IPC_SET: {
        if (arg.buf == nullptr) return darwin_error(abi::DARWIN_EFAULT);
        ::semid_ds host{};
        if (::semctl(id, 0, IPC_STAT, &host) != 0) return failed();
        if (cmd == abi::DARWIN_IPC_SET) {
            apply(arg.buf->sem_perm, host.sem_perm);
            return ::semctl(id, 0, IPC_SET, &host) == 0 ? 0 : failed();
        }
        *arg.buf = {};
        arg.buf->sem_perm = to_darwin(host.sem_perm);
        arg.buf->sem_nsems = static_cast<std::uint16_t>(host.sem_nsems);
        arg.buf->sem_otime = host.sem_otime;
        arg.buf->sem_ctime = host.sem_ctime;
        return 0;
    }
    case abi::DARWIN_IPC_RMID:
    case abi::DARWIN_GETNCNT:
    case abi::DARWIN_GETPID:
    case abi::DARWIN_GETVAL:
    case abi::DARWIN_GETZCNT: {
        const int result = ::semctl(id, number, host_cmd);
        return result >= 0 ? result : failed();
    }
    case abi::DARWIN_SETVAL: {
        const int result = ::semctl(id, number, host_cmd, arg.val);
        return result >= 0 ? result : failed();
    }
    case abi::DARWIN_GETALL:
    case abi::DARWIN_SETALL: {
        const int result = ::semctl(id, 0, host_cmd, arg.array);
        return result >= 0 ? result : failed();
    }
    default: return darwin_error(abi::DARWIN_EINVAL);
    }
}

int darwin_shmctl(int id, int cmd, abi::shmid_ds* buffer) {
    errno = 0;
    switch (cmd) {
    case abi::DARWIN_IPC_RMID: return ::shmctl(id, IPC_RMID, nullptr) == 0 ? 0 : failed();
    case abi::DARWIN_IPC_STAT:
    case abi::DARWIN_IPC_SET: {
        if (buffer == nullptr) return darwin_error(abi::DARWIN_EFAULT);
        ::shmid_ds host{};
        if (::shmctl(id, IPC_STAT, &host) != 0) return failed();
        if (cmd == abi::DARWIN_IPC_SET) {
            apply(buffer->shm_perm, host.shm_perm);
            return ::shmctl(id, IPC_SET, &host) == 0 ? 0 : failed();
        }
        *buffer = {};
        buffer->shm_perm = to_darwin(host.shm_perm);
        buffer->shm_segsz = host.shm_segsz;
        buffer->shm_lpid = host.shm_lpid;
        buffer->shm_cpid = host.shm_cpid;
        buffer->shm_nattch = static_cast<std::uint16_t>(host.shm_nattch);
        buffer->shm_atime = host.shm_atime;
        buffer->shm_dtime = host.shm_dtime;
        buffer->shm_ctime = host.shm_ctime;
        return 0;
    }
    default: return darwin_error(abi::DARWIN_EINVAL);
    }
}

}  // namespace

void register_sysv_ipc(loader::HostLibrary& library) {
    define(library, "_semctl", &darwin_semctl);
    define(library, "_shmctl", &darwin_shmctl);
}

}
