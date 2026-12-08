// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "window/ime.h"

#include <SDL3/SDL.h>

#include <algorithm>

namespace nightcap::window {

ImePlan PlanIme(const ImeIntent& applied, const ImeIntent& wanted, bool remap) {
    ImePlan plan;
    const bool live = applied.caret.has_value();
    const bool same = applied.activation == wanted.activation;
    if (live && (!same || !wanted.caret)) plan.push(ImeStep{ImeVerb::kStop, {}});
    if (!wanted.caret) return plan;
    if (!same) {
        plan.push(ImeStep{ImeVerb::kStart, *wanted.caret});
    } else if (live && (remap || *wanted.caret != *applied.caret)) {
        plan.push(ImeStep{ImeVerb::kMove, *wanted.caret});
    }
    return plan;
}

bool ImeBridge::Publish(std::optional<ImeCaret> caret) {
    if (caret && (caret->width <= 0 || caret->height <= 0)) caret = kFallbackCaret;
    const std::lock_guard guard(wanted_guard_);
    if (closed_) return false;
    if (caret && !wanted_.caret) ++wanted_.activation;
    wanted_.caret = caret;
    return true;
}

bool ImeBridge::Reconcile(bool remap) {
    ImeIntent wanted;
    {
        const std::lock_guard guard(wanted_guard_);
        wanted = wanted_;
    }
    bool ok = true;
    for (const ImeStep& step : PlanIme(applied_, wanted, remap)) {
        switch (step.verb) {
        case ImeVerb::kStop:
            ok = sink_.stop() && ok;
            applied_.caret.reset();
            break;
        case ImeVerb::kStart:
            if (sink_.start(step.caret)) {
                applied_.caret = step.caret;
            } else {
                ok = false;
            }
            break;
        case ImeVerb::kMove:
            applied_.caret = step.caret;
            ok = sink_.move(step.caret) && ok;
            break;
        }
    }
    applied_.activation = wanted.activation;
    return ok;
}

void ImeBridge::Close() {
    {
        const std::lock_guard guard(wanted_guard_);
        closed_ = true;
        wanted_.caret.reset();
    }
    Reconcile();
}

namespace {

bool PlaceCaret(SDL_Window* window, const ImeCaret& caret) {
    const SDL_Rect rect{caret.x, caret.y, std::max(caret.width, 1), std::max(caret.height, 1)};
    return SDL_SetTextInputArea(window, &rect, std::clamp(caret.cursor, 0, rect.w));
}

void DropPendingText() {
    SDL_FlushEvents(SDL_EVENT_TEXT_EDITING, SDL_EVENT_TEXT_INPUT);
    SDL_FlushEvent(SDL_EVENT_TEXT_EDITING_CANDIDATES);
}

}

bool SdlImeSink::start(const ImeCaret& caret) {
    DropPendingText();
    if (!PlaceCaret(window_, caret)) return false;
    if (SDL_StartTextInput(window_)) return true;
    SDL_SetTextInputArea(window_, nullptr, 0);
    return false;
}

bool SdlImeSink::move(const ImeCaret& caret) { return PlaceCaret(window_, caret); }

bool SdlImeSink::stop() {
    const bool stopped = SDL_StopTextInput(window_);
    const bool cleared = SDL_SetTextInputArea(window_, nullptr, 0);
    DropPendingText();
    return stopped && cleared;
}

}
