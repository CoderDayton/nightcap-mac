// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// Mach messages between the processes of one Nightcap session. The top process
// runs the hub on <instance dir>/mach.sock and each --child process links to it
// by path. Locks: space().mutex comes before the hub's and the link's; the hub
// thread never blocks on a socket; nothing waits for a reply under space().mutex.

#include <sys/types.h>

#include <cstdint>
#include <memory>
#include <string>

#include "ipc_port.h"
#include "ipc_wire.h"

namespace nightcap::darwin::ipc {

inline constexpr Return kBootstrapUnknownService = 1102;
inline constexpr Return kBootstrapServiceActive = 1103;

namespace link {

struct Reply {
    Return code = 0;
    std::uint64_t id = 0;
};

void configure(std::string instance_dir, bool child);
const std::string& instance_dir();
void start_hub();
bool retire();  // retire_mach_session's part here
bool ready();
void forward(const std::shared_ptr<Port>& port, std::unique_ptr<Message> message);
Reply check_in(const std::string& name, std::uint64_t id);
Reply look_up(const std::string& name);
// Asks process pid to let this one trace it, as holding a macOS task port allows. With Yama only an
// ancestor may otherwise, and a crash handler is not one. The hub agrees only for a process it has seen
// receive pid's task port.
bool ask_to_trace(pid_t pid);
// A kReply for one of this process's requests.
void answer(const wire::Packet& packet);
// Need space().mutex.
void release_home(std::uint64_t id, std::uint32_t count);
void watch_destroyed(std::uint64_t id, std::uint64_t notify);
void port_died(std::uint64_t id);
void apply(const wire::Packet& packet);

// Packet::request on a kRelease or kRetain a process sends back to the hub: already counted.
inline constexpr std::uint32_t kForwarded = 1;

}

namespace hub {

bool start(const std::string& socket_path);
// Drops the top process's own ports and names, as if it had died; routing goes on. False with no hub.
bool retire();
void route(wire::Datagram datagram, pid_t from);
link::Reply check_in(const std::string& name, std::uint64_t id);
link::Reply look_up(const std::string& name, pid_t from);
void lock_for_fork();
void unlock_after_fork(bool child);

}
}  // namespace nightcap::darwin::ipc
