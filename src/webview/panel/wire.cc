// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "panel/wire.h"

#include <sys/socket.h>
#include <sys/uio.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>

namespace nightcap::webview::panel {
namespace {

constexpr std::size_t kHeader = 8;
constexpr std::size_t kMostMessage = 4096;
constexpr std::size_t kMostHeldFds = 64;
constexpr std::size_t kMostUnsent = std::size_t{4} << 20;
// libwayland takes this many descriptors with one read.
constexpr std::size_t kFdsAtOnce = 28;

std::size_t padded(std::size_t size) { return (size + 3) & ~std::size_t{3}; }

void append(std::string& out, std::uint32_t value) {
    char bytes[sizeof value];
    std::memcpy(bytes, &value, sizeof value);
    out.append(bytes, sizeof value);
}

std::uint32_t word(std::string_view bytes) {
    std::uint32_t value = 0;
    std::memcpy(&value, bytes.data(), sizeof value);
    return value;
}

}  // namespace

std::string_view Arguments::take(std::size_t size) {
    if (!ok_ || size > bytes_.size()) {
        ok_ = false;
        return {};
    }
    const std::string_view taken = bytes_.substr(0, size);
    bytes_.remove_prefix(size);
    return taken;
}

std::uint32_t Arguments::u32() {
    const std::string_view taken = take(sizeof(std::uint32_t));
    return taken.empty() ? 0 : word(taken);
}

// Its length counts the closing NUL; a null string has length 0.
std::string Arguments::string() {
    const std::size_t length = u32();
    if (!ok_ || length == 0) return {};
    const std::string_view taken = take(length > kMostMessage ? std::string_view::npos : padded(length));
    if (!ok_ || taken[length - 1] != '\0') {
        ok_ = false;
        return {};
    }
    return std::string(taken.substr(0, length - 1));
}

UniqueFd Arguments::fd() {
    if (fds_.empty()) {
        ok_ = false;
        return UniqueFd();
    }
    UniqueFd out = std::move(fds_.front());
    fds_.pop_front();
    return out;
}

bool Wire::Receive() {
    for (;;) {
        char bytes[16384];
        alignas(cmsghdr) char control[CMSG_SPACE(kFdsAtOnce * sizeof(int))];
        iovec vector{bytes, sizeof bytes};
        msghdr message{};
        message.msg_iov = &vector;
        message.msg_iovlen = 1;
        message.msg_control = control;
        message.msg_controllen = sizeof control;
        const ssize_t got = ::recvmsg(socket_.get(), &message, MSG_DONTWAIT | MSG_CMSG_CLOEXEC);
        if (got < 0 && errno == EINTR) continue;
        if (got < 0) return errno == EAGAIN || errno == EWOULDBLOCK;
        for (cmsghdr* part = CMSG_FIRSTHDR(&message); part != nullptr; part = CMSG_NXTHDR(&message, part)) {
            if (part->cmsg_level != SOL_SOCKET || part->cmsg_type != SCM_RIGHTS) continue;
            const std::size_t count = (part->cmsg_len - CMSG_LEN(0)) / sizeof(int);
            for (std::size_t i = 0; i < count; ++i) {
                int fd = -1;
                std::memcpy(&fd, CMSG_DATA(part) + i * sizeof(int), sizeof fd);
                fds_in_.emplace_back(fd);
            }
        }
        if (got == 0 || (message.msg_flags & MSG_CTRUNC) != 0 || fds_in_.size() > kMostHeldFds) return false;
        in_.append(bytes, static_cast<std::size_t>(got));
        // One read at a time: the caller answers these before the next.
        return true;
    }
}

std::optional<Request> Wire::Next() {
    if (broken_ || in_.size() < kHeader) return std::nullopt;
    const std::uint32_t second = word(std::string_view(in_).substr(4));
    const std::size_t size = second >> 16;
    if (size < kHeader || size % 4 != 0 || size > kMostMessage) {
        broken_ = true;
        return Request{};
    }
    if (in_.size() < size) return std::nullopt;
    Request out{word(in_), static_cast<std::uint16_t>(second & 0xffff), in_.substr(kHeader, size - kHeader)};
    in_.erase(0, size);
    return out;
}

Wire::Event::Event(Wire& wire, std::uint32_t object, std::uint16_t opcode) : wire_(wire), start_(wire.out_.size()) {
    append(wire_.out_, object);
    append(wire_.out_, opcode);
}
Wire::Event::~Event() {
    const auto size = static_cast<std::uint32_t>(wire_.out_.size() - start_);
    const std::uint32_t second = word(std::string_view(wire_.out_).substr(start_ + 4)) | size << 16;
    std::memcpy(wire_.out_.data() + start_ + 4, &second, sizeof second);
}
Wire::Event& Wire::Event::u32(std::uint32_t value) {
    append(wire_.out_, value);
    return *this;
}
Wire::Event& Wire::Event::fixed(double value) { return i32(static_cast<std::int32_t>(std::lround(value * 256))); }
Wire::Event& Wire::Event::string(std::string_view value) {
    u32(static_cast<std::uint32_t>(value.size() + 1));
    wire_.out_.append(value);
    wire_.out_.append(padded(value.size() + 1) - value.size(), '\0');
    return *this;
}
Wire::Event& Wire::Event::array(const std::vector<std::uint32_t>& values) {
    u32(static_cast<std::uint32_t>(values.size() * sizeof(std::uint32_t)));
    for (const std::uint32_t value : values) u32(value);
    return *this;
}
Wire::Event& Wire::Event::fd(UniqueFd value) {
    wire_.fds_out_.push_back(std::move(value));
    return *this;
}

bool Wire::Flush() {
    while (!out_.empty()) {
        alignas(cmsghdr) char control[CMSG_SPACE(kFdsAtOnce * sizeof(int))] = {};
        iovec vector{out_.data(), out_.size()};
        msghdr message{};
        message.msg_iov = &vector;
        message.msg_iovlen = 1;
        const std::size_t count = std::min(fds_out_.size(), kFdsAtOnce);
        if (count > 0) {
            message.msg_control = control;
            message.msg_controllen = CMSG_SPACE(count * sizeof(int));
            cmsghdr* const part = CMSG_FIRSTHDR(&message);
            part->cmsg_level = SOL_SOCKET;
            part->cmsg_type = SCM_RIGHTS;
            part->cmsg_len = CMSG_LEN(count * sizeof(int));
            for (std::size_t i = 0; i < count; ++i) {
                const int fd = fds_out_[i].get();
                std::memcpy(CMSG_DATA(part) + i * sizeof(int), &fd, sizeof fd);
            }
        }
        const ssize_t sent = ::sendmsg(socket_.get(), &message, MSG_DONTWAIT | MSG_NOSIGNAL);
        if (sent < 0 && errno == EINTR) continue;
        if (sent < 0) return (errno == EAGAIN || errno == EWOULDBLOCK) && out_.size() < kMostUnsent;
        fds_out_.erase(fds_out_.begin(), fds_out_.begin() + static_cast<std::ptrdiff_t>(count));
        out_.erase(0, static_cast<std::size_t>(sent));
    }
    return true;
}

}  // namespace nightcap::webview::panel
