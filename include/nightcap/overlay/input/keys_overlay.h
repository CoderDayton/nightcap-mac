// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

#include "nightcap/overlay/input/feed.h"
#include "nightcap/overlay/input/motion.h"
#include "nightcap/overlay/input/picture.h"
#include "nightcap/overlay/stack.h"

namespace nightcap::overlay {

struct KeysSettings {
    bool on = false;
    KeyStyle style = KeyStyle::kKeycaps;
    KeyPreset preset = KeyPreset::kAction;
    MouseParts mouse = MouseParts::kMovement;
    bool above_stats = false;  // the frame rate and ping start in the same corner
    friend bool operator==(const KeysSettings&, const KeysSettings&) = default;
};

// The keys and mouse the player presses. A thread of its own draws the picture, and sleeps until that has to change.
class KeysOverlay {
public:
    KeysOverlay(std::shared_ptr<Stack> stack, TextDrawer text);
    ~KeysOverlay();
    KeysOverlay(const KeysOverlay&) = delete;
    KeysOverlay& operator=(const KeysOverlay&) = delete;

    // From one thread at a time.
    void Apply(const KeysSettings& settings);
    void SetInGame(bool in_game);

private:
    void Run();
    void Refresh(const KeysSettings& settings, bool in_game);
    void Wake();
    void Stop();

    std::shared_ptr<Stack> stack_;
    TextDrawer text_;
    std::shared_ptr<Feed> feed_;
    std::shared_ptr<KeysPose> pose_ = std::make_shared<KeysPose>();
    std::unique_ptr<Stack::Attachment> attachment_;

    // Never held while calling the stack, which calls Wake with its own lock held.
    std::mutex lock_;
    std::condition_variable changed_;
    KeysSettings settings_;
    bool in_game_ = false;
    bool woken_ = false;
    bool stopping_ = false;
    std::thread worker_;

    // Only the worker's.
    std::optional<KeysLook> drawn_;
    std::shared_ptr<LiveKeys> live_;
    ItemLayer layer_{Item::kKeys, {}};
    std::uint64_t last_id_ = 0;
};

}
