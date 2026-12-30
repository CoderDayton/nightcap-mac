// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <cstdint>

#include "nightcap/config/settings.h"
#include "nightcap/session/ping.h"

namespace nightcap::session::hud {

struct Color {
    std::uint8_t r = 0, g = 0, b = 0;
    float a = 1.0F;
};

inline constexpr Color kPanel{0x12, 0x12, 0x15, 0.75F};
inline constexpr Color kInk{0xff, 0xff, 0xff, 1.0F};
inline constexpr Color kBarOff{0xff, 0xff, 0xff, 0.25F};
inline constexpr Color kGood{0x3f, 0xd4, 0x7d, 1.0F};
inline constexpr Color kFair{0xf5, 0xc5, 0x42, 1.0F};
inline constexpr Color kPoor{0xff, 0x5a, 0x5f, 1.0F};

Color RatingColor(PingRating rating);
int LitBars(PingRating rating);

inline constexpr float kFontPoints = 15.0F;
inline constexpr float kBubbleHeight = 44.0F;
inline constexpr float kEdgeMargin = 24.0F;
inline constexpr float kBelowTopBar = 64.0F;
inline constexpr float kBesideGap = 8.0F;

inline constexpr float kPopupLeft = 14.0F;
inline constexpr float kPinBox = 20.0F;
inline constexpr float kPinGap = 6.0F;
inline constexpr float kPopupRight = 18.0F;
inline constexpr float kPinRadius = 5.6F;
inline constexpr float kPinHeadRise = 2.5F;
inline constexpr float kPinHalfWidth = 5.0F;
inline constexpr float kPinShoulder = 2.2F;
inline constexpr float kPinTipDrop = 8.0F;
inline constexpr float kPinHole = 2.2F;
inline constexpr float kFlagPoints = 18.0F;
inline constexpr float kFlagGap = 7.0F;

inline constexpr float kHudPadding = 16.0F;
inline constexpr float kHudGroupGap = 16.0F;
inline constexpr float kBarsWidth = 14.0F;
inline constexpr float kBarsGap = 6.0F;
inline constexpr float kBarWidth = 3.5F;
inline constexpr float kBarStep = 5.25F;
inline constexpr std::array<float, 3> kBarHeights = {4.5F, 8.0F, 12.0F};
inline constexpr float kBarDrop = 6.0F;

inline constexpr Color kEditPanel{0x12, 0x12, 0x15, 0.94F};
inline constexpr Color kEditButton{0xff, 0xff, 0xff, 0.12F};
inline constexpr Color kEditButtonHot{0xff, 0xff, 0xff, 0.24F};
inline constexpr Color kEditDone{0xff, 0xff, 0xff, 0.86F};
inline constexpr Color kEditDoneInk{0x12, 0x12, 0x15, 1.0F};
inline constexpr float kEditBarPadding = 12.0F;
inline constexpr float kEditBarRadius = 14.0F;
inline constexpr float kEditTextGap = 24.0F;
inline constexpr float kEditButtonHeight = 32.0F;
inline constexpr float kEditButtonPadding = 14.0F;
inline constexpr float kEditButtonRadius = 8.0F;
inline constexpr float kEditButtonGap = 8.0F;

inline constexpr Color kClose{0x00, 0x00, 0x00, 0.94F};
inline constexpr Color kCloseHot{0x38, 0x38, 0x3e, 1.0F};
inline constexpr Color kCloseEdge{0xff, 0xff, 0xff, 0.22F};
inline constexpr float kCloseSize = 34.0F;
inline constexpr float kCloseArm = 7.5F;
inline constexpr float kCloseStroke = 2.0F;
inline constexpr float kCloseKeyGap = 5.0F;
inline constexpr float kCloseKeyHeight = 17.0F;
inline constexpr float kCloseKeyPadding = 7.0F;
inline constexpr float kCloseKeyPoints = 10.5F;

inline constexpr std::int64_t kFadeUs = 200'000;

struct Size {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    friend bool operator==(const Size&, const Size&) = default;
};

struct Rect {
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    bool empty() const { return width == 0 || height == 0; }
    friend bool operator==(const Rect&, const Rect&) = default;
};

struct Placement {
    Rect popup;
    Rect hud;
};

float QuantizeScale(float raw);
std::int32_t Scaled(float points, float scale);
std::uint32_t BubbleHeight(float scale);
std::uint32_t PopupWidth(float text_px, float scale);
float PopupTextRoom(std::uint32_t view_width, float scale);

struct HudColumns {
    float fps_slot = 0;
    float ping_slot = 0;
    std::uint32_t width = 0;
};

HudColumns HudWidth(bool fps, float fps_slot, bool ping, float ping_slot, float scale);

Rect PlaceBubble(config::OverlayPosition position, std::uint32_t view_width, std::uint32_t view_height, Size bubble,
                 std::int32_t top_margin, std::int32_t margin);

Placement LayOut(config::OverlayPosition hud_position, std::uint32_t view_width, std::uint32_t view_height, Size popup,
                 Size hud, float scale, double popup_presence = 1.0, int popup_top = 12);

double StepFade(double opacity, bool shown, std::int64_t elapsed_us, std::int64_t fade_us = kFadeUs);
double Smoothstep(double t);

inline constexpr std::int64_t kFirstRetryUs = 1'000'000;
inline constexpr std::int64_t kLongestRetryUs = 60'000'000;

class RenderRetry {
public:
    bool Allowed(std::int64_t now_us, float scale) const;
    void Failed(std::int64_t now_us, float scale);
    void Succeeded();

private:
    float scale_ = 0.0F;
    std::int64_t backoff_us_ = 0;
    std::int64_t retry_at_us_ = 0;
};

}
