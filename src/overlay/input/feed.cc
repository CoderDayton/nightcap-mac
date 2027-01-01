// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/overlay/input/feed.h"

#include <bit>
#include <cmath>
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

// Mouse travel that means a hand is on it, not that the desk was bumped.
constexpr float kRealTravel = 60.0F;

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

void Feed::Watch(bool presses, bool movement, Device device, bool editing) {
    moving_.store(presses && movement, std::memory_order_relaxed);
    editing_.store(editing, std::memory_order_relaxed);
    const bool switched = device_.exchange(device, std::memory_order_relaxed) != device;
    if (watching_.exchange(presses, std::memory_order_relaxed) != presses || switched) ReleaseAll();
}

bool Feed::shows_pad() const {
    const Device device = device_.load(std::memory_order_relaxed);
    return device == Device::kController || (device == Device::kAuto && pad_used_.load(std::memory_order_relaxed));
}

bool Feed::MouseBusy() const { return editing_.load(std::memory_order_relaxed) && shows_pad(); }

void Feed::Use(bool pad) {
    if (pad_used_.load(std::memory_order_relaxed) == pad) return;
    pad_used_.store(pad, std::memory_order_relaxed);
    if (device_.load(std::memory_order_relaxed) == Device::kAuto) relabel_();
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
    if (down && typing) {
        Up(~kButtons);
        return;
    }
    const std::optional<Key> key = KeyOf(scancode);
    if (!key) return;
    if (down) Use(false);
    if (!watching()) return;
    const std::uint32_t bit = scancode == kRightShiftCode  ? kRightShift
                              : scancode == kRightCtrlCode ? kRightCtrl
                                                           : Bit(*key);
    down ? Down(bit) : Up(bit);
}

void Feed::Click(std::uint8_t button, bool down) {
    if (button < 1 || button > 3 || (down && MouseBusy())) return;
    if (down) Use(false);
    if (!watching()) return;
    const std::uint32_t bit = Bit(Key::kLeftButton) << (button - 1);
    down ? Down(bit) : Up(bit);
}

void Feed::Scroll() {
    if (MouseBusy()) return;
    Use(false);
    if (!watching()) return;
    tapped_.fetch_or(Bit(Key::kMiddleButton), std::memory_order_relaxed);
    stir_();
}

void Feed::Move(float x, float y) {
    if (pad_used_.load(std::memory_order_relaxed) && !MouseBusy()) {
        travel_ += std::hypot(x, y);
        if (travel_ > kRealTravel) Use(false);
    }
    if (!moving_.load(std::memory_order_relaxed) || (x == 0.0F && y == 0.0F)) return;
    x_.fetch_add(x, std::memory_order_relaxed);
    y_.fetch_add(y, std::memory_order_relaxed);
    stir_();
}

void Feed::ReleaseAll() {
    tapped_.store(0, std::memory_order_relaxed);
    held_.store(0, std::memory_order_relaxed);
    pad_tapped_.store(0, std::memory_order_relaxed);
    pad_held_.store(0, std::memory_order_relaxed);
    sticks_.store(0, std::memory_order_relaxed);
    triggers_.store(0, std::memory_order_relaxed);
    stir_();
}

void Feed::Pad(const PadState& now, bool used) {
    travel_ = 0.0F;
    if (used) Use(true);
    if (!watching()) return;
    const auto sticks = std::bit_cast<std::uint64_t>(now.sticks);
    const std::uint32_t before = pad_held_.exchange(now.held, std::memory_order_relaxed);
    const auto triggers = std::bit_cast<std::uint32_t>(now.triggers);
    bool moved = sticks_.exchange(sticks, std::memory_order_relaxed) != sticks;
    moved |= triggers_.exchange(triggers, std::memory_order_relaxed) != triggers;
    if ((before == now.held && !moved) || !shows_pad()) return;
    pad_tapped_.fetch_or(now.held & ~before, std::memory_order_relaxed);
    stir_();
}

void Feed::Kind(PadKind kind) {
    if (SetPadKind(kind)) relabel_();
}

void Feed::Relabel(const Letters& letters) {
    if (SetLetters(letters)) relabel_();
}

Feed::Taken Feed::Take() {
    return {
        Joined(held_.load(std::memory_order_relaxed)), Joined(tapped_.exchange(0, std::memory_order_relaxed)),
        x_.exchange(0.0F, std::memory_order_relaxed), y_.exchange(0.0F, std::memory_order_relaxed)};
}

Feed::TakenPad Feed::TakePad() {
    return {
        {pad_held_.load(std::memory_order_relaxed),
         std::bit_cast<std::array<std::int16_t, 4>>(sticks_.load(std::memory_order_relaxed)),
         std::bit_cast<std::array<std::int16_t, 2>>(triggers_.load(std::memory_order_relaxed))},
        pad_tapped_.exchange(0, std::memory_order_relaxed)};
}

}
