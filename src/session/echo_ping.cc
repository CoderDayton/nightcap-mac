// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/echo_ping.h"

#include <netinet/icmp6.h>
#include <netinet/in.h>
#include <netinet/ip_icmp.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cstring>
#include <ctime>

namespace nightcap::session {
namespace {

constexpr std::int64_t kLongestRttNs = 10'000'000'000;

struct Payload {
    std::int64_t sent_ns = 0;
};

std::int64_t RealtimeNs() {
    timespec now{};
    clock_gettime(CLOCK_REALTIME, &now);
    return std::int64_t{now.tv_sec} * 1'000'000'000 + now.tv_nsec;
}

template <std::size_t N>
int Median(const std::array<int, N>& values, std::size_t count) {
    std::array<int, N> sorted = values;
    std::sort(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(count));
    return sorted[count / 2];
}

}

EchoPinger::~EchoPinger() { Clear(); }

bool EchoPinger::Target(const Endpoint& server) {
    Clear();
    family_ = server.family;
    const bool v4 = server.family == Endpoint::Family::kV4;
    const int protocol = v4 ? int{IPPROTO_ICMP} : int{IPPROTO_ICMPV6};
    fd_ = socket(v4 ? AF_INET : AF_INET6, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, protocol);
    if (fd_ < 0) return false;
    const int on = 1;
    setsockopt(fd_, SOL_SOCKET, SO_TIMESTAMPNS, &on, sizeof on);
    peer_ = {};
    if (v4) {
        auto* address = reinterpret_cast<sockaddr_in*>(&peer_);
        address->sin_family = AF_INET;
        std::memcpy(&address->sin_addr, server.address.data(), 4);
        peer_length_ = sizeof(sockaddr_in);
    } else {
        auto* address = reinterpret_cast<sockaddr_in6*>(&peer_);
        address->sin6_family = AF_INET6;
        std::memcpy(&address->sin6_addr, server.address.data(), 16);
        peer_length_ = sizeof(sockaddr_in6);
    }
    return true;
}

void EchoPinger::Clear() {
    if (fd_ >= 0) close(fd_);
    fd_ = -1;
    sent_at_ = 0;
    heard_at_ = 0;
    count_ = 0;
    next_ = 0;
}

void EchoPinger::Tick(std::int64_t now_us) {
    if (fd_ < 0) return;
    Receive(now_us);
    if (sent_at_ == 0 || now_us - sent_at_ >= kEveryUs) Send(now_us);
}

void EchoPinger::Send(std::int64_t now_us) {
    sent_at_ = now_us;
    std::array<std::uint8_t, 8 + sizeof(Payload)> packet{};
    const bool v4 = family_ == Endpoint::Family::kV4;
    // The kernel fills in the identifier and the checksum on a ping socket.
    packet[0] = v4 ? ICMP_ECHO : ICMP6_ECHO_REQUEST;
    const std::uint16_t sequence = htons(++sequence_);
    std::memcpy(&packet[6], &sequence, sizeof sequence);
    const Payload payload{RealtimeNs()};
    std::memcpy(&packet[8], &payload, sizeof payload);
    sendto(fd_, packet.data(), packet.size(), MSG_DONTWAIT, reinterpret_cast<const sockaddr*>(&peer_), peer_length_);
}

void EchoPinger::Receive(std::int64_t now_us) {
    const std::uint8_t reply = family_ == Endpoint::Family::kV4 ? ICMP_ECHOREPLY : ICMP6_ECHO_REPLY;
    for (;;) {
        std::array<std::uint8_t, 256> packet{};
        alignas(cmsghdr) std::array<char, CMSG_SPACE(sizeof(timespec))> control{};
        iovec part{packet.data(), packet.size()};
        msghdr message{};
        message.msg_iov = &part;
        message.msg_iovlen = 1;
        message.msg_control = control.data();
        message.msg_controllen = control.size();
        const ssize_t got = recvmsg(fd_, &message, MSG_DONTWAIT);
        if (got < 0) return;
        if (static_cast<std::size_t>(got) < 8 + sizeof(Payload) || packet[0] != reply) continue;
        std::int64_t arrived_ns = RealtimeNs();
        for (cmsghdr* item = CMSG_FIRSTHDR(&message); item != nullptr; item = CMSG_NXTHDR(&message, item)) {
            if (item->cmsg_level == SOL_SOCKET && item->cmsg_type == SCM_TIMESTAMPNS) {
                timespec stamp{};
                std::memcpy(&stamp, CMSG_DATA(item), sizeof stamp);
                arrived_ns = std::int64_t{stamp.tv_sec} * 1'000'000'000 + stamp.tv_nsec;
            }
        }
        Payload payload;
        std::memcpy(&payload, &packet[8], sizeof payload);
        const std::int64_t rtt_ns = arrived_ns - payload.sent_ns;
        if (rtt_ns < 0 || rtt_ns > kLongestRttNs) continue;
        samples_[next_] = static_cast<int>((rtt_ns + 500'000) / 1'000'000);
        next_ = (next_ + 1) % kKept;
        count_ = std::min(count_ + 1, kKept);
        heard_at_ = now_us;
    }
}

std::optional<int> EchoPinger::EstimateMs(std::int64_t now_us) const {
    if (count_ == 0 || now_us - heard_at_ > kStaleUs) return std::nullopt;
    return Median(samples_, count_);
}

std::optional<int> SteadyPing::Feed(std::int64_t now_us, std::optional<int> ms) {
    if (ms && (count_ == 0 || now_us - last_at_ >= kStepUs)) {
        readings_[next_] = {now_us, *ms};
        next_ = (next_ + 1) % kWindow;
        count_ = std::min(count_ + 1, kWindow);
        last_at_ = now_us;
    }
    std::array<int, kWindow> recent{};
    std::size_t live = 0;
    for (std::size_t i = 0; i < count_; ++i) {
        if (now_us - readings_[i].at <= kHoldUs) recent[live++] = readings_[i].ms;
    }
    if (live == 0) return std::nullopt;
    return Median(recent, live);
}

void SteadyPing::Reset() {
    count_ = 0;
    next_ = 0;
    last_at_ = 0;
}

}
