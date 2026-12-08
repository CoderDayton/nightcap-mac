// Copyright 2026 CoderDayton
// Copyright 2026 dim-ghub
// SPDX-License-Identifier: GPL-3.0-or-later AND Apache-2.0

#include "nightcap/session/ping.h"

#include <algorithm>
#include <limits>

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

void QuicRttTracker::SetTarget(std::uint64_t peer_key) { target_ = peer_key; }

void QuicRttTracker::OnSample(std::uintptr_t connection, std::uint64_t smoothed_ns, std::int64_t now_us,
                              std::uint64_t peer_key) {
    if (smoothed_ns == 0 || smoothed_ns > kLongestRttNs) return;
    Slot* slot = nullptr;
    for (Slot& candidate : slots_) {
        if (candidate.samples > 0 && candidate.connection == connection) slot = &candidate;
    }
    if (slot == nullptr) {
        slot = &*std::min_element(slots_.begin(), slots_.end(),
                                  [](const Slot& a, const Slot& b) { return a.last_us < b.last_us; });
        *slot = Slot{};
        slot->connection = connection;
    }
    if (slot->samples > 0 && now_us - slot->last_us > kStaleUs) slot->samples = 0;
    slot->rtt_ns = smoothed_ns;
    slot->last_us = now_us;
    if (peer_key != 0) slot->peer_key = peer_key;
    if (slot->samples < std::numeric_limits<std::uint32_t>::max() - 1) ++slot->samples;
}

std::optional<int> QuicRttTracker::EstimateMs(std::int64_t now_us) const {
    const Slot* best = nullptr;
    const Slot* bound = nullptr;
    for (const Slot& slot : slots_) {
        if (slot.samples == 0 || now_us - slot.last_us > kStaleUs) continue;
        if (target_ != 0 && slot.peer_key == target_ && (bound == nullptr || slot.last_us > bound->last_us))
            bound = &slot;
        if (best == nullptr || slot.samples > best->samples) best = &slot;
    }
    if (bound != nullptr) best = bound;
    if (best == nullptr) return std::nullopt;
    return static_cast<int>((best->rtt_ns + 500'000) / 1'000'000);
}

void QuicRttTracker::Reset() { slots_ = {}; }

void AckPingEstimator::OnSend(std::int64_t now_us) {
    sends_[sent_ % kSends] = now_us;
    ++sent_;
}

void AckPingEstimator::OnReceive(std::int64_t now_us, std::size_t bytes) {
    if (bytes == 0 || bytes > kLargestAck) return;
    ++sizes_[bytes];
    if (++sized_ >= 1024) {
        for (std::uint32_t& count : sizes_) count /= 2;
        sized_ /= 2;
    }
    const std::optional<std::size_t> ack = AckBytes();
    if (!ack || *ack != bytes) return;
    const std::int64_t second = now_us / 1'000'000;
    Second& bucket = seconds_[static_cast<std::size_t>(second) % kWindowSeconds];
    if (bucket.second != second) {
        bucket.second = second;
        bucket.bins.fill(0);
    }
    const std::size_t held = std::min(sent_, kSends);
    for (std::size_t back = 1; back <= held; ++back) {
        const std::int64_t delay = now_us - sends_[(sent_ - back) % kSends];
        if (delay <= 0) continue;
        if (delay >= kRangeUs) break;
        std::uint16_t& bin = bucket.bins[static_cast<std::size_t>(delay / kBinUs)];
        if (bin < std::numeric_limits<std::uint16_t>::max()) ++bin;
    }
}

std::optional<std::size_t> AckPingEstimator::AckBytes() const {
    std::size_t best = 0;
    for (std::size_t size = 1; size <= kLargestAck; ++size) {
        if (sizes_[size] > sizes_[best]) best = size;
    }
    if (best == 0 || sizes_[best] < kMinimumAckCount) return std::nullopt;
    return best;
}

std::optional<int> AckPingEstimator::EstimateMs(std::int64_t now_us) const {
    const std::int64_t current = now_us / 1'000'000;
    std::array<std::uint32_t, kBins> sum{};
    for (const Second& bucket : seconds_) {
        if (bucket.second < 0 || bucket.second > current || current - bucket.second >= std::int64_t{kWindowSeconds}) {
            continue;
        }
        for (std::size_t i = 0; i < kBins; ++i) sum[i] += bucket.bins[i];
    }
    std::size_t peak = 0;
    std::uint32_t peak_sum = 0;
    for (std::size_t i = 1; i + 1 < kBins; ++i) {
        const std::uint32_t total = sum[i - 1] + sum[i] + sum[i + 1];
        if (total > peak_sum) {
            peak_sum = total;
            peak = i;
        }
    }
    if (peak_sum < kMinimumPeak) return std::nullopt;
    std::uint64_t weighted = 0;
    for (std::size_t i = peak - 1; i <= peak + 1; ++i) weighted += std::uint64_t{sum[i]} * (i * 2 + 1);
    return static_cast<int>((2 * weighted + peak_sum) / (2 * std::uint64_t{peak_sum}));
}

void AckPingEstimator::Reset() {
    sends_ = {};
    sent_ = 0;
    seconds_ = {};
    sizes_ = {};
    sized_ = 0;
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
