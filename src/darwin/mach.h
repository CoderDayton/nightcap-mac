// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <sys/types.h>

#include <cstdint>
#include <optional>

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
  int value;  // the clock id or the thread's tid
};

std::optional<Port> find_port(Name name);

Name thread_port(pid_t tid);

// A fresh name for an IPC right or port set; 0 when names run out.
Name add_name(Kind kind);
void drop_name(Name name);

const char* error_string(Return error);

// mach_port_deallocate on a kRight or kPortSet name (ipc_ports.cc).
Return deallocate_right(Name name);

// Maps whole pages, as vm_allocate does: zeroed, readable and writable.
Return allocate_pages(std::uintptr_t* address, std::size_t size, bool anywhere);

}
