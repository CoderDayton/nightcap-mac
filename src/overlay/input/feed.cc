// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/overlay/input/feed.h"

#include <optional>

namespace nightcap::overlay {
namespace {

constexpr std::uint32_t kRightShiftCode = 229;
constexpr std::uint32_t kRightCtrlCode = 228;

constexpr std::uint32_t Bit(Key key) { return 1U << static_cast<unsigned>(key); }

// The right-hand Shift and Ctrl have bits of their own, so letting one go keeps the other lit.
constexpr std::uint32_t kRightShift = 1U << kKeyCount;
constexpr std::uint32_t kRightCtrl = kRightShift << 1;
constexpr std::uint32_t kButtons = Bit(Key::kLeftButton) | Bit(Key::kMiddleButton) | Bit(Key::kRightButton);

std::uint32_t Joined(std::uint32_t bits) {
    if ((bits & kRightShift) != 0) bits |= Bit(Key::kShift);
    if ((bits & kRightCtrl) != 0) bits |= Bit(Key::kCtrl);
    return bits & (kRightShift - 1);
}

std::atomic<std::shared_ptr<Feed>>& Slot() {
    static auto* slot = new std::atomic<std::shared_ptr<Feed>>();
    return *slot;
}

}

void SetFeed(std::shared_ptr<Feed> feed) { Slot().store(std::move(feed)); }

std::shared_ptr<Feed> CurrentFeed() { return Slot().load(); }

void Feed::Watch(bool presses, bool movement) {
    moving_.store(presses && movement, std::memory_order_relaxed);
    if (watching_.exchange(presses, std::memory_order_relaxed) != presses) ReleaseAll();
}

void Feed::Down(std::uint32_t bit) {
    if ((held_.fetch_or(bit, std::memory_order_relaxed) & bit) != 0) return;
    tapped_.fetch_or(bit, std::memory_order_relaxed);
    stir_();
}

void Feed::Up(std::uint32_t bit) {
    if ((held_.fetch_and(~bit, std::memory_order_relaxed) & bit) != 0) stir_();
}

void Feed::Press(std::uint32_t scancode, bool down, bool typing) {
    if (!watching()) return;
    if (down && typing) {
        Up(~kButtons);
        return;
    }
    const std::optional<Key> key = KeyOf(scancode);
    if (!key) return;
    const std::uint32_t bit = scancode == kRightShiftCode  ? kRightShift
                              : scancode == kRightCtrlCode ? kRightCtrl
                                                           : Bit(*key);
    down ? Down(bit) : Up(bit);
}

void Feed::Click(std::uint8_t button, bool down) {
    if (!watching() || button < 1 || button > 3) return;
    const std::uint32_t bit = Bit(Key::kLeftButton) << (button - 1);
    down ? Down(bit) : Up(bit);
}

void Feed::Scroll() {
    if (!watching()) return;
    tapped_.fetch_or(Bit(Key::kMiddleButton), std::memory_order_relaxed);
    stir_();
}

void Feed::Move(float x, float y) {
    if (!moving_.load(std::memory_order_relaxed) || (x == 0.0F && y == 0.0F)) return;
    x_.fetch_add(x, std::memory_order_relaxed);
    y_.fetch_add(y, std::memory_order_relaxed);
    stir_();
}

void Feed::ReleaseAll() {
    tapped_.store(0, std::memory_order_relaxed);
    held_.store(0, std::memory_order_relaxed);
    stir_();
}

void Feed::Relabel(const Letters& letters) {
    if (SetLetters(letters)) relabel_();
}

Feed::Taken Feed::Take() {
    return {
        Joined(held_.load(std::memory_order_relaxed)), Joined(tapped_.exchange(0, std::memory_order_relaxed)),
        x_.exchange(0.0F, std::memory_order_relaxed), y_.exchange(0.0F, std::memory_order_relaxed)};
}

}
