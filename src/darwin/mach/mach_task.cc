// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

// Mach task calls on the process's own task port. No other task has a port
// here, so any other name is KERN_INVALID_ARGUMENT.

#include <sys/mman.h>
#include <sys/uio.h>
#include <unistd.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "generated/abi.h"
#include "mach.h"
#include "registry.h"

namespace nightcap::darwin {
namespace {

using mach::kTaskPort;
using mach::Name;
using mach::Return;

constexpr std::uint32_t kProtRead = 1;
constexpr std::uint32_t kProtWrite = 2;
constexpr std::uint32_t kProtExecute = 4;
constexpr std::uint32_t kInheritShare = 0;
constexpr std::uint32_t kInheritCopy = 1;

unsigned long g_page_mask = static_cast<unsigned long>(sysconf(_SC_PAGESIZE)) - 1;

Return pid_for_task(Name task, int* pid) {
    if (task != kTaskPort) return abi::DARWIN_KERN_FAILURE;
    *pid = getpid();
    return abi::DARWIN_KERN_SUCCESS;
}

// Suspending or resuming the caller's own task would stop the caller.
Return task_suspend(Name task) {
    return task == kTaskPort ? abi::DARWIN_KERN_FAILURE : abi::DARWIN_KERN_INVALID_ARGUMENT;
}
Return task_resume(Name task) {
    return task == kTaskPort ? abi::DARWIN_KERN_FAILURE : abi::DARWIN_KERN_INVALID_ARGUMENT;
}

Return task_threads(Name task, std::uint32_t** list, std::uint32_t* count) {
    if (task != kTaskPort) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    std::vector<std::uint32_t> names;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator("/proc/self/task", ec)) {
        names.push_back(
            mach::thread_port(static_cast<pid_t>(std::strtol(entry.path().filename().c_str(), nullptr, 10))));
    }
    if (ec || names.empty()) return abi::DARWIN_KERN_FAILURE;
    std::uintptr_t address = 0;
    if (const Return error = mach::allocate_pages(&address, names.size() * sizeof(std::uint32_t), true)) return error;
    std::memcpy(reinterpret_cast<void*>(address), names.data(), names.size() * sizeof(std::uint32_t));
    *list = reinterpret_cast<std::uint32_t*>(address);
    *count = static_cast<std::uint32_t>(names.size());
    return abi::DARWIN_KERN_SUCCESS;
}

// The copy is a fresh vm_allocate'd range the caller frees with vm_deallocate.
Return mach_vm_read(Name task, std::uint64_t address, std::uint64_t size, std::uintptr_t* data, std::uint32_t* count) {
    if (task != kTaskPort) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    if (size == 0) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    std::uintptr_t copy = 0;
    if (const Return error = mach::allocate_pages(&copy, size, true)) return error;
    iovec local{reinterpret_cast<void*>(copy), size};
    iovec remote{reinterpret_cast<void*>(address), size};
    if (process_vm_readv(getpid(), &local, 1, &remote, 1, 0) != static_cast<ssize_t>(size)) {
        munmap(reinterpret_cast<void*>(copy), (size + g_page_mask) & ~g_page_mask);
        return abi::DARWIN_KERN_INVALID_ADDRESS;
    }
    *data = copy;
    *count = static_cast<std::uint32_t>(size);
    return abi::DARWIN_KERN_SUCCESS;
}

// Finds the mapping at or after *address. Only the protection and inheritance
// fields of the submap info are filled; the rest is zero.
Return mach_vm_region_recurse(Name task, std::uint64_t* address, std::uint64_t* size, std::uint32_t* depth,
                              std::uint32_t* info, std::uint32_t* info_count) {
    if (task != kTaskPort) return abi::DARWIN_KERN_INVALID_ARGUMENT;
    std::ifstream maps("/proc/self/maps");
    std::string line;
    while (std::getline(maps, line)) {
        std::uint64_t start = 0, end = 0;
        char permissions[5] = {};
        if (std::sscanf(line.c_str(), "%lx-%lx %4s", &start, &end, permissions) != 3 || end <= *address) continue;
        std::uint32_t protection = 0;
        if (permissions[0] == 'r') protection |= kProtRead;
        if (permissions[1] == 'w') protection |= kProtWrite;
        if (permissions[2] == 'x') protection |= kProtExecute;
        std::memset(info, 0, *info_count * sizeof(std::uint32_t));
        if (*info_count >= 3) {
            info[0] = protection;
            info[1] = protection;
            info[2] = permissions[3] == 's' ? kInheritShare : kInheritCopy;
        }
        *address = start;
        *size = end - start;
        *depth = 0;
        return abi::DARWIN_KERN_SUCCESS;
    }
    return abi::DARWIN_KERN_INVALID_ADDRESS;
}

Return thread_policy_get(Name, int, int*, std::uint32_t*, std::uint32_t*) { return abi::DARWIN_KERN_NOT_SUPPORTED; }

int proc_get_wakemon_params(int, int*, int*) { return -1; }

}

void register_mach_task(loader::HostLibrary& library) {
    define(library, "_pid_for_task", &pid_for_task);
    define(library, "_task_suspend", &task_suspend);
    define(library, "_task_resume", &task_resume);
    define(library, "_task_threads", &task_threads);
    define(library, "_mach_vm_read", &mach_vm_read);
    define(library, "_mach_vm_region_recurse", &mach_vm_region_recurse);
    define(library, "_thread_policy_get", &thread_policy_get);
    define(library, "_proc_get_wakemon_params", &proc_get_wakemon_params);
    define(library, "_vm_page_mask", &g_page_mask);
}

}
