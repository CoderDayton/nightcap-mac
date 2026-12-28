// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/base/fd.h"

namespace nightcap::webview::panel {

// Reads one Wayland request's arguments. A read past the end gives nothing and clears ok().
class Arguments {
public:
    Arguments(std::string_view bytes, std::deque<UniqueFd>& fds) : bytes_(bytes), fds_(fds) {}
    std::uint32_t u32();
    std::int32_t i32() { return static_cast<std::int32_t>(u32()); }
    double fixed() { return i32() / 256.0; }
    std::string string();
    UniqueFd fd();
    bool ok() const { return ok_ && bytes_.empty(); }

private:
    std::string_view take(std::size_t size);

    std::string_view bytes_;
    std::deque<UniqueFd>& fds_;
    bool ok_ = true;
};

struct Request {
    std::uint32_t object = 0;
    std::uint16_t opcode = 0;
    std::string arguments;
};

class Wire {
public:
    explicit Wire(UniqueFd socket) : socket_(std::move(socket)) {}

    bool Receive();
    std::optional<Request> Next();
    std::deque<UniqueFd>& fds() { return fds_in_; }

    // Sent by the next Flush. Its size is filled in when it goes out of scope.
    class Event {
    public:
        Event(Wire& wire, std::uint32_t object, std::uint16_t opcode);
        Event(const Event&) = delete;
        Event& operator=(const Event&) = delete;
        ~Event();
        Event& u32(std::uint32_t value);
        Event& i32(std::int32_t value) { return u32(static_cast<std::uint32_t>(value)); }
        Event& fixed(double value);
        Event& string(std::string_view value);
        Event& array(const std::vector<std::uint32_t>& values);
        Event& fd(UniqueFd value);

    private:
        Wire& wire_;
        std::size_t start_;
    };

    bool Flush();
    bool blocked() const { return !out_.empty(); }
    int fd() const { return socket_.get(); }

private:
    UniqueFd socket_;
    std::string in_, out_;
    std::deque<UniqueFd> fds_in_, fds_out_;
    bool broken_ = false;
};

}  // namespace nightcap::webview::panel
