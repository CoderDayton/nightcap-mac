// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/overlay/input/keys_overlay.h"

#include <cmath>
#include <utility>

namespace nightcap::overlay {
namespace {

// As the frame rate's pill has them.
constexpr float kMargin = 24.0F;
constexpr float kStatsHeight = 44.0F;
constexpr float kStatsGap = 8.0F;

}

KeysOverlay::KeysOverlay(std::shared_ptr<Stack> stack, TextDrawer text)
    : stack_(std::move(stack)),
      text_(std::move(text)),
      feed_(std::make_shared<Feed>(
          [stack = std::weak_ptr(stack_)] {
              if (const auto still = stack.lock()) still->Stir();
          },
          [stack = std::weak_ptr(stack_)] {
              if (const auto still = stack.lock()) still->Nudge();
          })) {}

KeysOverlay::~KeysOverlay() { Stop(); }

void KeysOverlay::Wake() {
    {
        const std::lock_guard guard(lock_);
        woken_ = true;
    }
    changed_.notify_one();
}

void KeysOverlay::SetInGame(bool in_game) {
    {
        const std::lock_guard guard(lock_);
        in_game_ = in_game;
    }
    Wake();
}

void KeysOverlay::Apply(const KeysSettings& settings) {
    {
        const std::lock_guard guard(lock_);
        settings_ = settings;
    }
    if (!settings.on) {
        Stop();
        return;
    }
    if (worker_.joinable()) {
        Wake();
        return;
    }
    SetFeed(feed_);
    attachment_ = stack_->Attach([this] { Wake(); });
    worker_ = std::thread([this] { Run(); });
}

void KeysOverlay::Stop() {
    if (!worker_.joinable()) return;
    {
        const std::lock_guard guard(lock_);
        stopping_ = true;
    }
    changed_.notify_one();
    worker_.join();
    stopping_ = false;
    SetFeed(nullptr);
    feed_->Watch(false, false);
    pose_->wanted = false;
    layer_ = {Item::kKeys, {}};
    stack_->Show({&layer_, 1});
    attachment_.reset();
    drawn_.reset();
    live_.reset();
}

void KeysOverlay::Run() {
    std::unique_lock guard(lock_);
    while (!stopping_) {
        woken_ = false;
        const KeysSettings settings = settings_;
        const bool in_game = in_game_;
        guard.unlock();
        Refresh(settings, in_game);
        guard.lock();
        changed_.wait(guard, [this] { return stopping_ || woken_; });
    }
}

void KeysOverlay::Refresh(const KeysSettings& settings, bool in_game) {
    const bool wanted = stack_->editing() || (in_game && !stack_->hidden(Item::kKeys));
    const std::uint32_t height = stack_->height();
    if (wanted && height > 0) {
        const Style style = stack_->StyleOf(Item::kKeys);
        const float scale = stack_->scale();
        KeysLook look{settings.style, settings.preset, settings.mouse, scale * style.size, style.opacity};
        if (drawn_ != look) {
            if (std::optional<KeysPicture> picture = PaintKeys(look, text_, last_id_ + 1)) {
                last_id_ += 2;
                layer_.layer = {picture->bitmap, 0, 0, 1.0F, picture->size.width, picture->size.height};
                layer_.radius = picture->radius;
                layer_.solid = picture->solid;
                layer_.name = settings.mouse == MouseParts::kOff ? "Keys" : "Keys and mouse";
                layer_.live = live_ = std::make_shared<LiveKeys>(std::move(*picture), pose_, feed_);
            }
            drawn_ = look;
        }
        const bool above = settings.above_stats && !stack_->moved(Item::kStats) && !stack_->hidden(Item::kStats);
        const float lift = above ? kStatsHeight * stack_->StyleOf(Item::kStats).size + kStatsGap : 0.0F;
        layer_.layer.x = static_cast<std::int32_t>(std::lround(kMargin * scale));
        layer_.layer.y = static_cast<std::int32_t>(height) - static_cast<std::int32_t>(layer_.layer.height) -
                         static_cast<std::int32_t>(std::lround((kMargin + lift) * scale));
        if (live_ != nullptr) stack_->Show({&layer_, 1});
    }
    feed_->Watch(wanted, settings.mouse == MouseParts::kMovement);
    if (pose_->wanted.exchange(wanted) != wanted) stack_->Stir();
}

}
