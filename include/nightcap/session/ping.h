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

class QuicRttTracker {
public:
    static constexpr std::size_t kSlots = 4;
    static constexpr std::int64_t kStaleUs = 2'000'000;
    static constexpr std::uint64_t kLongestRttNs = 10'000'000'000ULL;

    void SetTarget(std::uint64_t peer_key);
    void OnSample(std::uintptr_t connection, std::uint64_t smoothed_ns, std::int64_t now_us,
                  std::uint64_t peer_key = 0);
    std::optional<int> EstimateMs(std::int64_t now_us) const;
    void Reset();

private:
    struct Slot {
        std::uintptr_t connection = 0;
        std::uint64_t rtt_ns = 0;
        std::int64_t last_us = 0;
        std::uint32_t samples = 0;
        std::uint64_t peer_key = 0;
    };

    std::array<Slot, kSlots> slots_{};
    std::uint64_t target_ = 0;
};

class AckPingEstimator {
public:
    static constexpr std::int64_t kBinUs = 2000;
    static constexpr std::size_t kBins = 500;
    static constexpr std::int64_t kRangeUs = kBinUs * static_cast<std::int64_t>(kBins);
    static constexpr std::size_t kWindowSeconds = 3;
    static constexpr std::size_t kSends = 512;
    static constexpr std::uint32_t kMinimumPeak = 12;
    static constexpr std::size_t kLargestAck = 128;
    static constexpr std::uint32_t kMinimumAckCount = 8;

    void OnSend(std::int64_t now_us);
    void OnReceive(std::int64_t now_us, std::size_t bytes);
    std::optional<int> EstimateMs(std::int64_t now_us) const;
    std::optional<std::size_t> AckBytes() const;
    void Reset();

private:
    struct Second {
        std::int64_t second = -1;
        std::array<std::uint16_t, kBins> bins{};
    };

    std::array<std::int64_t, kSends> sends_{};
    std::size_t sent_ = 0;
    std::array<Second, kWindowSeconds> seconds_{};
    std::array<std::uint32_t, kLargestAck + 1> sizes_{};
    std::uint32_t sized_ = 0;
};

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
