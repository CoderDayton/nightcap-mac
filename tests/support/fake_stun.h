// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>

#include "nightcap/session/server_ping.h"

namespace nightcap::test_support {

// Answers binding requests on `address`:3478 as a STUN server does. A held one queues them until Answer().
class FakeStun {
public:
    explicit FakeStun(const char* address, bool honest = true, bool held = false) : honest_(honest), answering_(!held) {
        fd_ = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
        sockaddr_in at{};
        at.sin_family = AF_INET;
        at.sin_port = htons(session::StunPinger::kPort);
        inet_pton(AF_INET, address, &at.sin_addr);
        bound_ = fd_ >= 0 && bind(fd_, reinterpret_cast<const sockaddr*>(&at), sizeof at) == 0;
        timeval wait{0, 50'000};
        setsockopt(fd_, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof wait);
        if (bound_) thread_ = std::thread([this] { Serve(); });
    }
    ~FakeStun() {
        stop_ = true;
        if (thread_.joinable()) thread_.join();
        if (fd_ >= 0) close(fd_);
    }
    FakeStun(const FakeStun&) = delete;
    FakeStun& operator=(const FakeStun&) = delete;
    bool bound() const { return bound_; }
    void Answer() { answering_ = true; }

private:
    void Serve() {
        while (!stop_) {
            if (!answering_) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                continue;
            }
            std::uint8_t packet[64];
            sockaddr_in from{};
            socklen_t length = sizeof from;
            const ssize_t got = recvfrom(fd_, packet, sizeof packet, 0, reinterpret_cast<sockaddr*>(&from), &length);
            if (got != 20 || packet[0] != 0x00 || packet[1] != 0x01) continue;
            packet[0] = 0x01;
            packet[1] = 0x01;
            if (!honest_) packet[19] ^= 0xff;
            sendto(fd_, packet, 20, 0, reinterpret_cast<const sockaddr*>(&from), length);
        }
    }

    int fd_ = -1;
    bool bound_ = false;
    bool honest_ = true;
    std::atomic<bool> stop_{false};
    std::atomic<bool> answering_;
    std::thread thread_;
};

}
