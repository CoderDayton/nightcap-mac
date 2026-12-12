// Copyright 2026 CoderDayton
// Copyright 2026 dim-ghub
// SPDX-License-Identifier: GPL-3.0-or-later AND Apache-2.0

#include "nightcap/session/ping.h"

#include <algorithm>

namespace nightcap::session {
namespace {

constexpr int kFairFrom = 80;
constexpr int kPoorFrom = 160;
constexpr int kHysteresisMs = 5;

constexpr std::uint64_t kTimeBits = 40;
constexpr std::uint64_t kTimeMask = (1ULL << kTimeBits) - 1;
constexpr std::uint64_t kBytesMask = 0x7ff;
constexpr std::uint64_t kTagMask = 0xfff;
constexpr std::uint64_t kLapShift = 12;

std::uint64_t Tag(std::uint64_t index) { return (index >> kLapShift) & kTagMask; }

std::uint64_t Pack(std::uint64_t tag, bool outgoing, std::uint64_t bytes, std::uint64_t time) {
    return (tag << 52) | (std::uint64_t{outgoing} << 51) | ((bytes & kBytesMask) << kTimeBits) | (time & kTimeMask);
}

int Rank(PingRating rating) { return static_cast<int>(rating); }

}

PingRating RatePing(int ms) {
    if (ms < kFairFrom) return PingRating::kGood;
    if (ms < kPoorFrom) return PingRating::kFair;
    return PingRating::kPoor;
}

PingRating RatePing(int ms, PingRating previous) {
    const PingRating raw = RatePing(ms);
    if (Rank(raw) > Rank(previous))
        return RatePing(ms - kHysteresisMs) == previous ? previous : RatePing(ms - kHysteresisMs);
    if (Rank(raw) < Rank(previous))
        return RatePing(ms + kHysteresisMs) == previous ? previous : RatePing(ms + kHysteresisMs);
    return raw;
}

PacketRing::PacketRing(std::int64_t epoch_us) : epoch_us_(epoch_us) {
    for (std::atomic<std::uint64_t>& slot : slots_) slot.store(Pack(kTagMask, false, 0, 0), std::memory_order_relaxed);
}

void PacketRing::Push(std::int64_t time_us, bool outgoing, std::size_t bytes) {
    const std::uint64_t index = head_.fetch_add(1, std::memory_order_relaxed);
    const auto time = static_cast<std::uint64_t>(std::max<std::int64_t>(time_us - epoch_us_, 0));
    slots_[index % kSize].store(Pack(Tag(index), outgoing, std::min<std::uint64_t>(bytes, kBytesMask), time),
                                std::memory_order_release);
}

std::size_t PacketRing::Drain(std::vector<PacketEvent>* out) {
    const std::uint64_t head = head_.load(std::memory_order_acquire);
    if (head - tail_ > kSize) tail_ = head - kSize;
    std::size_t taken = 0;
    for (; tail_ < head; ++tail_) {
        const std::uint64_t value = slots_[tail_ % kSize].load(std::memory_order_acquire);
        const std::uint64_t ahead = ((value >> 52) - Tag(tail_)) & kTagMask;
        if (ahead != 0 && ahead < (kTagMask + 1) / 2) continue;
        if (ahead != 0) break;
        out->push_back(
            {static_cast<std::int64_t>(value & kTimeMask) + epoch_us_, ((value >> 51) & 1) != 0,
             static_cast<std::uint32_t>((value >> kTimeBits) & kBytesMask)});
        ++taken;
    }
    return taken;
}

}
