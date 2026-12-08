// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <variant>

#include "nightcap/platform/event.h"

namespace nightcap::window {

struct PanVector {
    long x = 0;
    long y = 0;
    bool operator==(const PanVector&) const = default;
};

struct PanJump {
    std::size_t pan = 0;
    PanVector delta;
    bool during_pan = true;
    std::size_t index = 0;
    std::uint32_t buttons = 0;
    bool operator==(const PanJump&) const = default;
};

struct PanSummary {
    std::size_t pan = 0;
    std::size_t motions = 0;
    PanVector first;
    PanVector largest;
    std::size_t largest_index = 0;
    PanVector total;
    std::optional<PanVector> landing;
    PanVector next;
    bool operator==(const PanSummary&) const = default;
};

struct PanLogExhausted {
    std::size_t pans = 0;
    bool operator==(const PanLogExhausted&) const = default;
};

using PanNote = std::variant<PanSummary, PanJump, PanLogExhausted>;

std::string Describe(const PanNote& note);

class PanNotes final {
public:
    void push(PanNote note) { notes_[size_++] = std::move(note); }
    const PanNote* begin() const { return notes_.data(); }
    const PanNote* end() const { return notes_.data() + size_; }
    std::size_t size() const { return size_; }
    bool empty() const { return size_ == 0; }

private:
    std::array<PanNote, 2> notes_{};
    std::size_t size_ = 0;
};

class PanJumpLog final {
public:
    static constexpr double kJumpPx = 100.0;
    static constexpr std::size_t kWatchedAfterPan = 3;
    static constexpr std::size_t kPanLimit = 300;

    PanNotes Feed(const platform::MouseMotionEvent& motion);

private:
    PanNotes FeedRelative(PanVector delta, std::uint32_t buttons);
    PanNotes FeedAbsolute(PanVector at, PanVector delta, std::uint32_t buttons);

    std::size_t pans_ = 0;
    bool exhausted_ = false;
    std::optional<PanSummary> open_;
    double largest_length_ = -1.0;
    std::optional<PanVector> grab_origin_;
    std::optional<PanVector> last_position_;
    std::size_t watched_ = 0;
    std::size_t after_pan_ = 0;
};

}
