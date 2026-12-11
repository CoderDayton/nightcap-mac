// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// In-process Mach ports. The process is one IPC space: a name holds a port's
// receive right and send rights together, or one send-once right, or a dead
// name, or a port set. Everything here is guarded by space().mutex; it is the
// only IPC lock and is taken before the mach name table's.

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "mach.h"
#include "nightcap/loader/host_library.h"

namespace nightcap::darwin::ipc {

using mach::Name;
using mach::Return;

struct Port;
struct PortSet;

// mach_msg_header_t, an anonymous typedef the generator can't lay out.
struct Header {
    std::uint32_t bits;
    std::uint32_t size;
    Name remote;
    Name local;
    Name voucher;
    std::int32_t id;
};
static_assert(sizeof(Header) == 24);

inline constexpr Name kDead = ~Name{0};
inline constexpr std::uint64_t kNdrRecord = 0x100000000;  // NDR_record_t: only int_rep (byte 4) is 1
inline constexpr std::uint32_t kPortReceive = 16, kPortSend = 17, kPortSendOnce = 18;  // MACH_MSG_TYPE_PORT_*

// A right outside the space: in a message or held by a notification request.
// kKernel carries a task, host or thread name as it is.
enum class RightType : std::uint8_t { kNone, kSend, kSendOnce, kReceive, kKernel };

struct Right {
    RightType type = RightType::kNone;
    std::shared_ptr<Port> port;
    Name kernel = 0;
};

struct Message {
    std::vector<std::byte> bytes;  // header first, as sent
    Right dest;                    // held until the message is received or destroyed
    Right reply;
    struct Carried {
        std::size_t offset;  // of the name field in bytes
        Right right;
    };
    std::vector<Carried> carried;
    struct Ool {
        std::size_t offset;  // of the descriptor in bytes
        std::vector<std::byte> data;
    };
    std::vector<Ool> ool;
    std::int32_t sender = 0;  // pid of the process that sent it; 0 for this one
};

struct Port {
    std::deque<std::unique_ptr<Message>> queue;
    std::condition_variable ready;
    std::condition_variable room;
    Name name = 0;          // the space's name for its receive or send rights, 0 if none
    bool in_space = false;  // the receive right is in the space, not in transit
    bool dead = false;
    bool served = false;  // launchd's or the kernel's: nothing here answers, so sends fail
    std::shared_ptr<PortSet> set;
    std::uint32_t srights = 0;  // send rights: one per name holding them, one per right in transit
    std::uint32_t mscount = 0;
    std::uint32_t seqno = 0;
    std::uint32_t qlimit = 5;  // MACH_PORT_QLIMIT_DEFAULT
    std::uint32_t generation = 0;
    std::shared_ptr<Port> no_senders;  // the requests' send-once rights
    std::uint32_t no_senders_sync = 0;
    std::shared_ptr<Port> destroyed;
    std::vector<int> wakers;  // EVFILT_MACHPORT eventfds (ipc_watch.h)
    std::uint64_t id = 0;     // set when a right to it first leaves the process (ipc_wire.h)
    bool remote = false;      // a proxy: the receive right is in another process
    // At home: the part of srights other processes hold, one per holder or right in transit.
    std::uint32_t remote_refs = 0;
    bool counted = false;  // a proxy whose holder count at home is this process's
};

struct PortSet {
    std::vector<std::shared_ptr<Port>> members;
    std::condition_variable ready;
    bool dead = false;
    std::vector<int> wakers;
};

struct Entry {
    std::shared_ptr<Port> port;  // null for dead names and sets
    std::shared_ptr<PortSet> set;
    bool receive = false;
    bool send_once = false;
    std::uint32_t send = 0;  // user references, also of a dead name
    std::shared_ptr<Port> dead_request;
    bool is_dead() const { return !port && !set; }
};

struct Space {
    std::mutex mutex;
    std::unordered_map<Name, Entry> names;
    std::unordered_map<std::uint64_t, std::weak_ptr<Port>> by_global;
    std::unordered_set<std::uint64_t> moved_away;
    std::uint32_t serial = 0;
};

Space& space();

using Lock = std::unique_lock<std::mutex>;

// All of these need the lock held.
Entry* find(Name name);
Name new_name(Entry entry, mach::Kind kind = mach::Kind::kRight);
void erase(Name name);
std::shared_ptr<Port> new_port();
// Takes a right out of the space for a message ("copyin"); the caller checked it.
Right take(Name name, std::uint32_t disposition);
// Puts a right into the space ("copyout"); MACH_PORT_DEAD for a dead port.
Name give(Right right);
// Destroys a right outside the space, sending what notifications follow.
void release(Right right);
void release(Message& message);
// Whether name holds what disposition needs; used counts refs this message already takes.
bool can_take(Name name, std::uint32_t disposition, std::uint32_t& used);
bool is_kernel(Name name);
void destroy_receive(const std::shared_ptr<Port>& port);
// Turns every name for port into a dead name and fires their dead-name requests.
void mark_dead(const std::shared_ptr<Port>& port);
void check_no_senders(const std::shared_ptr<Port>& port);
void leave_set(Port& port);
// Destroys the message if the port is dead.
void deliver(const std::shared_ptr<Port>& port, std::unique_ptr<Message> message);
// Uses up a request's send-once right to send a kernel notification.
void notify(Right send_once, std::int32_t id, const void* body, std::size_t size);
// Signals each eventfd a kqueue registered.
void wake(const std::vector<int>& eventfds);
std::uint64_t export_port(const std::shared_ptr<Port>& port);
std::shared_ptr<Port> import_port(std::uint64_t id);

// A thread state flavor read from, or written to, a machine context (ipc_state.cc).
Return get_state(std::int32_t flavor, std::uint32_t* state, std::uint32_t* count,
                 const abi::darwin_mcontext64& context);
bool set_state(std::int32_t flavor, const std::uint32_t* state, std::uint32_t count, abi::darwin_mcontext64& context);

Return deallocate_name(Name name);
Return mod_refs(Name name, std::uint32_t right, std::int32_t delta);  // needs the lock

void register_rights(loader::HostLibrary& library);
void register_messages(loader::HostLibrary& library);
void register_exceptions(loader::HostLibrary& library);
void register_thread_state(loader::HostLibrary& library);

}  // namespace nightcap::darwin::ipc
