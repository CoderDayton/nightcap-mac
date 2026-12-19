// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <sys/types.h>

#include <cstdint>
#include <optional>

#include "generated/abi.h"

// Mach port names for the objects libSystem hands out. Rights to kernel
// objects are not counted: such a name stays valid until its object goes
// away. Message ports and port sets (kRight, kPortSet) belong to ipc_ports.cc,
// which counts their rights.

namespace nightcap::darwin::mach {

using Name = std::uint32_t;
using Return = int;  // kern_return_t

inline constexpr Name kTaskPort = 0x103;
inline constexpr Name kHostPort = 0x203;

enum class Kind : std::uint8_t { kTask, kHost, kClock, kThread, kSemaphore, kRight, kPortSet };

struct Port {
    Kind kind;
    int value;  // the clock id, the thread's tid, or another process's pid for a kTask other than kTaskPort
    // Another process's task or thread: when it started (/proc stat field 22). Its name fails once that
    // differs, so a reused pid or tid is never reached through it.
    std::uint64_t start = 0;
};

inline constexpr char kHubThread[] = "nightcap-hub";  // ipc_hub.cc's thread, which task_suspend leaves running

std::optional<Port> find_port(Name name);

Name thread_port(pid_t tid);
Name find_thread_port(pid_t tid);  // 0 when the thread has no name yet
void forget_thread_port(pid_t tid);
Name other_thread_port(pid_t tid);  // a thread of another process; 0 once it is gone
pid_t thread_owner(pid_t tid);      // the process tid belongs to; 0 once it is gone
Name task_port(pid_t pid);          // 0 for a process that is gone
std::optional<pid_t> task_pid(Name task);
bool stopped_thread_state(pid_t tid, abi::darwin_mcontext64& out);

// A fresh name for an IPC right or port set; 0 when names run out.
Name add_name(Kind kind);
void drop_name(Name name);

const char* error_string(Return error);

// mach_port_deallocate on a kRight or kPortSet name (ipc_ports.cc).
Return deallocate_right(Name name);

// Maps whole pages, as vm_allocate does: zeroed, readable and writable.
Return allocate_pages(std::uintptr_t* address, std::size_t size, bool anywhere);

bool exception_armed(int type);  // one atomic load
void set_exception_answer_wait(int seconds);
void drop_thread_exception_ports(Name thread);  // takes space().mutex
// To the calling thread's exception port, then the task's, then the host's, as xnu's exception_triage.
// KERN_SUCCESS when a handler took it; state then holds what the thread resumes with.
Return raise_exception(int type, std::int64_t code, std::int64_t subcode, abi::darwin_mcontext64& state);

}
