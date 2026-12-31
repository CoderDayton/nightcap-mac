// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "appkit/anti_afk/anti_afk.h"

#include <cstdlib>
#include <variant>

namespace nightcap::darwin::appkit {
namespace {

// kVK_F14, which the client reads as Scroll Lock. It types nothing.
constexpr std::uint32_t kScrollLock = 107;
// Half a stick's travel: less can be drift, which Roblox's deadzone hides from the game.
constexpr int kStickPush = 16384;

// The pointer moving doesn't count: it can cross a window the game isn't listening to.
bool Deliberate(const platform::PlatformEventPayload& payload) {
    if (const auto* key = std::get_if<platform::KeyEvent>(&payload)) return key->pressed;
    if (const auto* button = std::get_if<platform::MouseButtonEvent>(&payload)) return button->pressed;
    if (const auto* pad = std::get_if<platform::GamepadButtonEvent>(&payload)) return pad->pressed;
    if (const auto* axis = std::get_if<platform::GamepadAxisEvent>(&payload)) {
        return std::abs(static_cast<int>(axis->value)) >= kStickPush;
    }
    return std::holds_alternative<platform::MouseWheelEvent>(payload);
}

}

void AntiAfk::Saw(const platform::PlatformEvent& event) {
    if (Deliberate(event.payload)) last_ns_ = event.timestamp_ns;
}

bool AntiAfk::Tap(std::uint64_t now_ns, int window, std::vector<RawEvent>& out) {
    if (now_ns < last_ns_ + kQuietNs) return false;
    last_ns_ = now_ns;
    RawEvent key;
    key.kind = EventKind::kKeyDown;
    key.window = window;
    key.key = kScrollLock;
    out.push_back(key);
    key.kind = EventKind::kKeyUp;
    out.push_back(key);
    return true;
}

}
