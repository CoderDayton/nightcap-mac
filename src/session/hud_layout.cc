// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/hud_layout.h"

#include <algorithm>
#include <cmath>

namespace nightcap::session::hud {
namespace {

using config::OverlayPosition;

std::int32_t Clamp(std::int64_t value, std::uint32_t view, std::uint32_t size) {
    const std::int64_t room = std::max<std::int64_t>(0, std::int64_t{view} - size);
    return static_cast<std::int32_t>(std::clamp<std::int64_t>(value, 0, room));
}

}

Color RatingColor(PingRating rating) {
    switch (rating) {
    case PingRating::kGood: return kGood;
    case PingRating::kFair: return kFair;
    case PingRating::kPoor: return kPoor;
    }
    return kPoor;
}

int LitBars(PingRating rating) {
    switch (rating) {
    case PingRating::kGood: return 3;
    case PingRating::kFair: return 2;
    case PingRating::kPoor: return 1;
    }
    return 0;
}

float QuantizeScale(float raw) {
    if (!(raw > 0.0F)) return 1.0F;
    return std::clamp(std::round(raw * 4.0F) / 4.0F, 0.5F, 8.0F);
}

std::int32_t Scaled(float points, float scale) { return static_cast<std::int32_t>(std::lround(points * scale)); }

std::uint32_t BubbleHeight(float scale) {
    return static_cast<std::uint32_t>(std::max(Scaled(kBubbleHeight, scale), 1));
}

std::uint32_t PopupWidth(float text_px, float scale) {
    return static_cast<std::uint32_t>(std::ceil((kPopupLeft + kPinBox + kPinGap + kPopupRight) * scale + text_px));
}

float PopupTextRoom(std::uint32_t view_width, float scale) {
    const float room = static_cast<float>(view_width) - 2.0F * kEdgeMargin * scale -
                       (kPopupLeft + kPinBox + kPinGap + kPopupRight) * scale;
    return std::max(room, 0.0F);
}

HudColumns HudWidth(bool fps, float fps_slot, bool ping, float ping_slot, float scale) {
    HudColumns out;
    if (!fps && !ping) return out;
    float width = 2.0F * kHudPadding * scale;
    if (fps) {
        out.fps_slot = fps_slot;
        width += fps_slot;
    }
    if (ping) {
        out.ping_slot = ping_slot;
        width += (kBarsWidth + kBarsGap) * scale + ping_slot;
    }
    if (fps && ping) width += kHudGroupGap * scale;
    out.width = static_cast<std::uint32_t>(std::ceil(width));
    return out;
}

Rect PlaceBubble(OverlayPosition position, std::uint32_t view_width, std::uint32_t view_height, Size bubble,
                 std::int32_t top_margin, std::int32_t margin) {
    std::int64_t x = 0;
    switch (position) {
    case OverlayPosition::kBottomLeft: x = margin; break;
    case OverlayPosition::kTopCenter:
    case OverlayPosition::kBottomCenter: x = (std::int64_t{view_width} - bubble.width) / 2; break;
    case OverlayPosition::kTopRight:
    case OverlayPosition::kBottomRight: x = std::int64_t{view_width} - bubble.width - margin; break;
    }
    const bool bottom = position == OverlayPosition::kBottomLeft || position == OverlayPosition::kBottomCenter ||
                        position == OverlayPosition::kBottomRight;
    const std::int64_t y = bottom ? std::int64_t{view_height} - bubble.height - margin : top_margin;
    return Rect{Clamp(x, view_width, bubble.width), Clamp(y, view_height, bubble.height), bubble.width, bubble.height};
}

Placement LayOut(OverlayPosition hud_position, std::uint32_t view_width, std::uint32_t view_height, Size popup,
                 Size hud, float scale, double popup_presence, int popup_top) {
    const std::int32_t margin = Scaled(kEdgeMargin, scale);
    const std::int32_t below_bar = Scaled(kBelowTopBar, scale);
    const std::int32_t gap = Scaled(kBesideGap, scale);
    const std::int32_t top = Scaled(static_cast<float>(popup_top), scale);
    Placement out;
    const bool has_popup = popup.width > 0 && popup.height > 0;
    const bool has_hud = hud.width > 0 && hud.height > 0;
    if (has_popup) out.popup = PlaceBubble(OverlayPosition::kTopCenter, view_width, view_height, popup, top, margin);
    if (has_hud) {
        const std::int32_t hud_top = hud_position == OverlayPosition::kTopCenter ? top : below_bar;
        out.hud = PlaceBubble(hud_position, view_width, view_height, hud, hud_top, margin);
    }
    if (has_popup && has_hud && hud_position == OverlayPosition::kTopCenter) {
        const double presence = std::clamp(popup_presence, 0.0, 1.0);
        const auto claimed =
            static_cast<std::int64_t>(std::lround((static_cast<double>(popup.width) + gap) * presence));
        const std::int64_t left = std::max<std::int64_t>(0, (std::int64_t{view_width} - claimed - hud.width) / 2);
        out.hud.x = static_cast<std::int32_t>(left + claimed);
        out.popup.x = static_cast<std::int32_t>(out.hud.x - gap - std::int64_t{popup.width});
    }
    return out;
}

double StepFade(double opacity, bool shown, std::int64_t elapsed_us, std::int64_t fade_us) {
    const double step =
        fade_us <= 0 ? 1.0 : static_cast<double>(std::max<std::int64_t>(elapsed_us, 0)) / static_cast<double>(fade_us);
    return std::clamp(opacity + (shown ? step : -step), 0.0, 1.0);
}

double Smoothstep(double t) {
    t = std::clamp(t, 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

bool RenderRetry::Allowed(std::int64_t now_us, float scale) const {
    return backoff_us_ == 0 || scale != scale_ || now_us >= retry_at_us_;
}

void RenderRetry::Failed(std::int64_t now_us, float scale) {
    backoff_us_ = backoff_us_ == 0 || scale != scale_ ? kFirstRetryUs : std::min(backoff_us_ * 2, kLongestRetryUs);
    scale_ = scale;
    retry_at_us_ = now_us + backoff_us_;
}

void RenderRetry::Succeeded() {
    scale_ = 0.0F;
    backoff_us_ = 0;
    retry_at_us_ = 0;
}

}
