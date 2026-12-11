// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// Mach messages between processes (ipc_link.h); to_packet and from_packet need space().mutex. Kernel rights arrive as null.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "ipc_port.h"

namespace nightcap::darwin::ipc::wire {

// kRelease and kRetain change a home's count for id by code; kDead tells a holder id died;
// kWatchDestroyed tells the hub id's PORT_DESTROYED request goes to other (0: none).
enum class Kind : std::uint32_t { kMessage = 1, kCheckIn, kLookUp, kReply, kRelease, kRetain, kDead, kWatchDestroyed };

// kNone carries a plain name in id: 0 or MACH_PORT_DEAD.
struct WireRight {
    RightType type = RightType::kNone;
    std::uint64_t id = 0;
    bool operator==(const WireRight&) const = default;
};

struct WireMessage {
    std::vector<std::byte> bytes;
    WireRight dest, reply;
    std::vector<std::pair<std::uint64_t, WireRight>> carried;
    std::vector<std::pair<std::uint64_t, std::vector<std::byte>>> ool;
    std::int32_t sender = 0;
    bool operator==(const WireMessage&) const = default;
};

struct WirePort {
    std::uint64_t id = 0;
    std::uint32_t srights = 0, mscount = 0, seqno = 0, qlimit = 0, no_senders_sync = 0;
    WireRight no_senders, destroyed;
    std::vector<WireMessage> queue;
    bool operator==(const WirePort&) const = default;
};

struct Body {
    WireMessage message;
    std::vector<WirePort> moved;
    bool operator==(const Body&) const = default;
};

std::vector<std::byte> encode(const Body& body);
std::optional<Body> decode(std::span<const std::byte> bytes);

struct Packet {
    Kind kind = Kind::kMessage;
    std::uint32_t request = 0;
    std::int32_t code = 0;
    std::uint64_t id = 0;
    std::uint64_t other = 0;
    std::string name;
    // For the hub, which never reads a body. A kMessage lists its moved receive rights; those
    // whose old home keeps send rights (kept); each send right it carries (sent), and those
    // whose holder count stays with the sender (retain); and (port, notify) PORT_DESTROYED pairs.
    std::vector<std::uint64_t> moved, kept, sent, retain, watch;
    std::vector<std::byte> body;
};

// One SOCK_SEQPACKET datagram. A body over kInline goes in a memfd sent with it.
inline constexpr std::size_t kInline = 64 * 1024;

class Datagram {
public:
    Datagram() = default;
    Datagram(std::vector<std::byte> bytes, int fd) : bytes_(std::move(bytes)), fd_(fd) {}
    Datagram(Datagram&& other) noexcept : bytes_(std::move(other.bytes_)), fd_(std::exchange(other.fd_, -1)) {}
    Datagram& operator=(Datagram&& other) noexcept;
    Datagram(const Datagram&) = delete;
    Datagram& operator=(const Datagram&) = delete;
    ~Datagram();

    const std::vector<std::byte>& bytes() const { return bytes_; }
    int fd() const { return fd_; }

private:
    std::vector<std::byte> bytes_;
    int fd_ = -1;
};

std::optional<Datagram> pack(const Packet& packet);
std::optional<Packet> unpack(const Datagram& datagram, bool with_body);

bool send(int socket, const Datagram& datagram, bool wait);
std::optional<Datagram> receive(int socket, bool wait);

Packet to_packet(const std::shared_ptr<Port>& dest, Message& message);
void from_packet(const Packet& packet);

}
