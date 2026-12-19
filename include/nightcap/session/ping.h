// Copyright 2026 CoderDayton
// Copyright 2026 dim-ghub
// SPDX-License-Identifier: GPL-3.0-or-later AND Apache-2.0

#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace nightcap::session {

enum class PingRating { kGood, kFair, kPoor };

PingRating RatePing(int ms);
PingRating RatePing(int ms, PingRating previous);

struct PacketEvent {
    std::int64_t time_us = 0;
    bool outgoing = false;
    std::uint32_t bytes = 0;
};

class PacketRing {
public:
    static constexpr std::size_t kSize = 4096;

    explicit PacketRing(std::int64_t epoch_us = 0);

    void Push(std::int64_t time_us, bool outgoing, std::size_t bytes);
    std::size_t Drain(std::vector<PacketEvent>* out);

private:
    std::int64_t epoch_us_;
    std::atomic<std::uint64_t> head_{0};
    std::uint64_t tail_ = 0;
    std::array<std::atomic<std::uint64_t>, kSize> slots_;
};

}
