// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>

#include "nightcap/base/fd.h"

namespace nightcap::webview::panel {

// Clipboard text going through pipes, without waiting on the other end.
class Transfers {
public:
    using Received = std::function<void(std::string)>;

    explicit Transfers(int epoll) : epoll_(epoll) {}
    void send(UniqueFd pipe, std::string text);
    void receive(UniqueFd pipe, Received done);
    // False when `fd` is none of its pipes.
    bool ready(int fd);

private:
    struct Transfer {
        UniqueFd pipe;
        std::string text;
        Received done;
    };
    void start(Transfer transfer, std::uint32_t events);

    int epoll_;
    std::map<int, Transfer> transfers_;
};

}  // namespace nightcap::webview::panel
