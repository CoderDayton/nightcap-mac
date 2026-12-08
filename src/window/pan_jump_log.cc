// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "window/pan_jump_log.h"

#include <cmath>
#include <cstdio>

namespace nightcap::window {
namespace {

long Round(float value) { return std::lround(static_cast<double>(value)); }

bool IsJump(PanVector delta) {
    return std::abs(static_cast<double>(delta.x)) >= PanJumpLog::kJumpPx ||
           std::abs(static_cast<double>(delta.y)) >= PanJumpLog::kJumpPx;
}

template <typename... Args>
std::string Format(const char* format, Args... args) {
    char line[256];
    std::snprintf(line, sizeof line, format, args...);
    return line;
}

struct Describer {
    std::string operator()(const PanLogExhausted& note) const {
        return Format("  [cursor] drag logging stopped after %zu drags\n", note.pans);
    }
    std::string operator()(const PanJump& note) const {
        if (note.during_pan) {
            return Format("  [cursor] drag %zu jump: delta=%ld,%ld at #%zu relative=1 buttons=%u\n", note.pan,
                          note.delta.x, note.delta.y, note.index, note.buttons);
        }
        return Format("  [cursor] drag %zu jump: delta=%ld,%ld at release+%zu relative=0 buttons=%u\n", note.pan,
                      note.delta.x, note.delta.y, note.index, note.buttons);
    }
    std::string operator()(const PanSummary& note) const {
        std::string landing;
        if (note.landing) landing = Format(" release=%+ld,%+ld", note.landing->x, note.landing->y);
        return Format(
            "  [cursor] drag %zu: events=%zu first=%ld,%ld largest=%ld,%ld@%zu total=%ld,%ld%s next=%ld,%ld\n",
            note.pan, note.motions, note.first.x, note.first.y, note.largest.x, note.largest.y, note.largest_index,
            note.total.x, note.total.y, landing.c_str(), note.next.x, note.next.y);
    }
};

}

std::string Describe(const PanNote& note) { return std::visit(Describer{}, note); }

PanNotes PanJumpLog::Feed(const platform::MouseMotionEvent& motion) {
    if (exhausted_) return {};
    const PanVector delta{Round(motion.delta_x), Round(motion.delta_y)};
    if (motion.relative) return FeedRelative(delta, motion.buttons);
    return FeedAbsolute(PanVector{Round(motion.x), Round(motion.y)}, delta, motion.buttons);
}

PanNotes PanJumpLog::FeedRelative(PanVector delta, std::uint32_t buttons) {
    PanNotes notes;
    if (!open_) {
        if (pans_ == kPanLimit) {
            notes.push(PanLogExhausted{kPanLimit});
            exhausted_ = true;
            return notes;
        }
        open_.emplace();
        open_->pan = ++pans_;
        largest_length_ = -1.0;
        grab_origin_ = last_position_;
        watched_ = 0;
    }
    PanSummary& pan = *open_;
    if (++pan.motions == 1) pan.first = delta;
    pan.total.x += delta.x;
    pan.total.y += delta.y;
    const double length = std::hypot(static_cast<double>(delta.x), static_cast<double>(delta.y));
    if (length > largest_length_) {
        largest_length_ = length;
        pan.largest = delta;
        pan.largest_index = pan.motions;
    }
    if (IsJump(delta)) notes.push(PanJump{pan.pan, delta, true, pan.motions, buttons});
    return notes;
}

PanNotes PanJumpLog::FeedAbsolute(PanVector at, PanVector delta, std::uint32_t buttons) {
    PanNotes notes;
    if (open_) {
        if (grab_origin_) open_->landing = PanVector{at.x - grab_origin_->x, at.y - grab_origin_->y};
        open_->next = delta;
        notes.push(*open_);
        open_.reset();
        after_pan_ = 0;
        watched_ = kWatchedAfterPan;
    }
    if (watched_ > 0) {
        --watched_;
        ++after_pan_;
        if (IsJump(delta)) notes.push(PanJump{pans_, delta, false, after_pan_, buttons});
    }
    last_position_ = at;
    return notes;
}

}
