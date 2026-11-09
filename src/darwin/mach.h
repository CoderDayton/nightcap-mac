// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <sys/types.h>

#include <cstdint>
#include <optional>

// Mach port names for the objects libSystem hands out. Rights are not
// counted: a name stays valid until its object goes away.

namespace nightcap::darwin::mach {

using Name = std::uint32_t;
using Return = int;  // kern_return_t

inline constexpr Name kTaskPort = 0x103;
inline constexpr Name kHostPort = 0x203;

enum class Kind : std::uint8_t { kTask, kHost, kClock, kThread, kSemaphore };

struct Port {
  Kind kind;
  int value;  // the clock id or the thread's tid
};

std::optional<Port> find_port(Name name);

Name thread_port(pid_t tid);

// Maps whole pages, as vm_allocate does: zeroed, readable and writable.
Return allocate_pages(std::uintptr_t* address, std::size_t size, bool anywhere);

}
