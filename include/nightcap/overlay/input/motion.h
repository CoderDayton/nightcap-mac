// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <atomic>
#include <memory>

#include "nightcap/overlay/input/feed.h"
#include "nightcap/overlay/input/pad.h"
#include "nightcap/overlay/input/picture.h"
#include "nightcap/overlay/stack.h"

namespace nightcap::overlay {

// How lit each key is and where the dot is. It outlives a picture, so changing the size doesn't let go of a held key.
struct KeysPose {
    std::atomic<bool> wanted{false};
    // The rest is only touched while the stack steps.
    float shown = 0.0F;
    std::array<float, kKeyCount> lit{};
    std::array<float, kPadKeyCount> pad{};
    std::array<float, 2> pulled{};  // the triggers, 0 to 1
    Point pull;                     // what the mouse did lately, dying down
    Point dot;                      // from its rest, 0 to 1 of its reach
};

class LiveKeys final : public Live {
public:
    LiveKeys(KeysPicture picture, std::shared_ptr<KeysPose> pose, std::shared_ptr<Feed> feed)
        : picture_(std::move(picture)), pose_(std::move(pose)), feed_(std::move(feed)) {}

    bool Step(float seconds, graphics::OverlayPieces& pieces) override;

private:
    bool MoveDot(float seconds, float x, float y);

    KeysPicture picture_;
    std::shared_ptr<KeysPose> pose_;
    std::shared_ptr<Feed> feed_;
};

class LivePad final : public Live {
public:
    LivePad(PadPicture picture, std::shared_ptr<KeysPose> pose, std::shared_ptr<Feed> feed)
        : picture_(std::move(picture)), pose_(std::move(pose)), feed_(std::move(feed)) {}

    bool Step(float seconds, graphics::OverlayPieces& pieces) override;

private:
    PadPicture picture_;
    std::shared_ptr<KeysPose> pose_;
    std::shared_ptr<Feed> feed_;
};

}
