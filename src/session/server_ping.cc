// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/server_ping.h"

#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cstring>
#include <ctime>

namespace nightcap::session {
namespace {

constexpr std::uint32_t kMagicCookie = 0x2112A442;
constexpr std::uint16_t kBindingRequest = 0x0001;
constexpr std::uint16_t kBindingResponse = 0x0101;
constexpr std::size_t kHeaderBytes = 20;
constexpr std::int64_t kLongestRttNs = 10'000'000'000;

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

StunPinger::~StunPinger() { Clear(); }

bool StunPinger::Target(const Endpoint& server) {
    Clear();
    if (server.family != Endpoint::Family::kV4) return false;
    fd_ = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd_ < 0) return false;
    const int on = 1;
    setsockopt(fd_, SOL_SOCKET, SO_TIMESTAMPNS, &on, sizeof on);
    std::memcpy(block_.data(), server.address.data(), block_.size());
    return true;
}

void StunPinger::Sibling(const Endpoint& block) {
    if (fd_ < 0 || block.family != Endpoint::Family::kV4) return;
    std::array<std::uint8_t, 4> network{};
    std::memcpy(network.data(), block.address.data(), network.size());
    if (std::equal(network.begin(), network.begin() + 3, block_.begin()) || sibling_ == network) return;
    sibling_ = network;
    // Search again now rather than at the next five-second retry.
    if (!responder_) searched_at_ = 0;
}

void StunPinger::Clear() {
    if (fd_ >= 0) close(fd_);
    fd_ = -1;
    sibling_.reset();
    responder_.reset();
    requests_ = {};
    searched_at_ = 0;
    sent_at_ = 0;
    heard_at_ = 0;
    count_ = 0;
    next_ = 0;
}

void StunPinger::Tick(std::int64_t now_us) {
    if (fd_ < 0) return;
    Receive(now_us);
    if (responder_ && heard_at_ != 0 && now_us - heard_at_ > kStaleUs) responder_.reset();
    if (responder_) {
        if (now_us - sent_at_ >= kEveryUs) {
            sent_at_ = now_us;
            Send(*responder_);
        }
        return;
    }
    if (searched_at_ != 0 && now_us - searched_at_ < kSearchEveryUs) return;
    // The first STUN server to answer, in either block, is kept.
    searched_at_ = now_us;
    Search(block_);
    if (sibling_) Search(*sibling_);
}

void StunPinger::Search(const std::array<std::uint8_t, 4>& block) {
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(kPort);
    for (unsigned last = kFirst; last <= kLast; ++last) {
        const std::array<std::uint8_t, 4> address{block[0], block[1], block[2], static_cast<std::uint8_t>(last)};
        std::memcpy(&to.sin_addr, address.data(), address.size());
        Send(to);
    }
}

void StunPinger::Send(const sockaddr_in& to) {
    Request& request = requests_[next_request_];
    next_request_ = (next_request_ + 1) % requests_.size();
    const std::uint64_t serial = ++counter_;
    std::memcpy(request.id.data(), &serial, sizeof serial);
    const std::uint32_t salt = static_cast<std::uint32_t>(RealtimeNs());
    std::memcpy(request.id.data() + sizeof serial, &salt, sizeof salt);
    std::array<std::uint8_t, kHeaderBytes> packet{};
    const std::uint16_t type = htons(kBindingRequest);
    const std::uint32_t cookie = htonl(kMagicCookie);
    std::memcpy(&packet[0], &type, sizeof type);
    std::memcpy(&packet[4], &cookie, sizeof cookie);
    std::memcpy(&packet[8], request.id.data(), request.id.size());
    request.sent_ns = RealtimeNs();
    sendto(fd_, packet.data(), packet.size(), MSG_DONTWAIT, reinterpret_cast<const sockaddr*>(&to), sizeof to);
}

void StunPinger::Receive(std::int64_t now_us) {
    for (;;) {
        std::array<std::uint8_t, 512> packet{};
        alignas(cmsghdr) std::array<char, CMSG_SPACE(sizeof(timespec))> control{};
        sockaddr_in from{};
        iovec part{packet.data(), packet.size()};
        msghdr message{};
        message.msg_name = &from;
        message.msg_namelen = sizeof from;
        message.msg_iov = &part;
        message.msg_iovlen = 1;
        message.msg_control = control.data();
        message.msg_controllen = control.size();
        const ssize_t got = recvmsg(fd_, &message, MSG_DONTWAIT);
        if (got < 0) return;
        std::int64_t arrived_ns = RealtimeNs();
        for (cmsghdr* item = CMSG_FIRSTHDR(&message); item != nullptr; item = CMSG_NXTHDR(&message, item)) {
            if (item->cmsg_level == SOL_SOCKET && item->cmsg_type == SCM_TIMESTAMPNS) {
                timespec stamp{};
                std::memcpy(&stamp, CMSG_DATA(item), sizeof stamp);
                arrived_ns = std::int64_t{stamp.tv_sec} * 1'000'000'000 + stamp.tv_nsec;
            }
        }
        if (static_cast<std::size_t>(got) < kHeaderBytes) continue;
        std::uint16_t type = 0;
        std::uint32_t cookie = 0;
        std::memcpy(&type, &packet[0], sizeof type);
        std::memcpy(&cookie, &packet[4], sizeof cookie);
        if (ntohs(type) != kBindingResponse || ntohl(cookie) != kMagicCookie) continue;
        if (responder_ && from.sin_addr.s_addr != responder_->sin_addr.s_addr) continue;
        Request* const match = std::ranges::find_if(requests_, [&packet](const Request& request) {
            return request.sent_ns != 0 && std::memcmp(request.id.data(), &packet[8], request.id.size()) == 0;
        });
        if (match == requests_.end()) continue;
        const std::int64_t rtt_ns = arrived_ns - match->sent_ns;
        match->sent_ns = 0;
        if (rtt_ns < 0 || rtt_ns > kLongestRttNs) continue;
        if (!responder_) {
            responder_ = from;
            sent_at_ = now_us;
        }
        samples_[next_] = static_cast<int>((rtt_ns + 500'000) / 1'000'000);
        next_ = (next_ + 1) % kKept;
        count_ = std::min(count_ + 1, kKept);
        heard_at_ = now_us;
    }
}

std::optional<int> StunPinger::EstimateMs(std::int64_t now_us) const {
    if (count_ == 0 || now_us - heard_at_ > kStaleUs) return std::nullopt;
    return Median(samples_, count_);
}

std::optional<Endpoint> StunPinger::Responder() const {
    if (!responder_) return std::nullopt;
    return EndpointFromSockaddr(reinterpret_cast<const sockaddr*>(&*responder_), sizeof *responder_);
}

}
