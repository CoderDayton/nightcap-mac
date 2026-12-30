// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/overlay/panels.h"

#include <algorithm>
#include <cmath>

namespace nightcap::overlay {
namespace {

constexpr Color kInk{0xff, 0xff, 0xff, 1.0F};
constexpr Color kSoftInk{0xff, 0xff, 0xff, 0.72F};
constexpr Color kFaint{0xff, 0xff, 0xff, 0.2F};
constexpr Color kButton{0x00, 0x00, 0x00, 0.94F};
constexpr Color kButtonHot{0x38, 0x38, 0x3e, 1.0F};
constexpr Color kPanel{0x12, 0x12, 0x15, 0.96F};

constexpr float kText = 13.0F;
constexpr float kSmallText = 12.0F;
constexpr float kKeyText = 10.5F;

constexpr float kRound = 34.0F;
constexpr float kCross = 5.3F;
constexpr float kCrossStroke = 2.0F;
constexpr float kButtonPadding = 14.0F;
constexpr float kButtonGap = 10.0F;
constexpr float kHintGap = 18.0F;
constexpr float kKeyGap = 5.0F;
constexpr float kKeyHeight = 17.0F;
constexpr float kKeyPadding = 7.0F;

constexpr float kCardWidth = 236.0F;
constexpr float kCardHeight = 98.0F;
constexpr float kCardRadius = 12.0F;
constexpr float kCardPadding = 14.0F;
constexpr float kTitleMiddle = 21.0F;
constexpr float kSizeMiddle = 50.0F;
constexpr float kOpacityMiddle = 76.0F;
constexpr float kRowHeight = 24.0F;
constexpr float kTrackLeft = 74.0F;
constexpr float kTrackLength = 104.0F;
constexpr float kTrackThickness = 4.0F;
constexpr float kKnob = 6.0F;
constexpr float kKnobHot = 7.5F;
constexpr float kEyeButton = 28.0F;

constexpr float kGrip = 4.0F;
constexpr float kGripHot = 6.0F;

Rect Around(float left, float top, float width, float height) {
    return Rect{
        static_cast<std::int32_t>(std::lround(left)), static_cast<std::int32_t>(std::lround(top)),
        static_cast<std::uint32_t>(std::lround(width)), static_cast<std::uint32_t>(std::lround(height))};
}

std::uint32_t Whole(float pixels) { return static_cast<std::uint32_t>(std::max(1.0F, std::ceil(pixels))); }

std::string Percent(float value) { return std::to_string(std::lround(value * 100.0F)) + "%"; }

}

float SizeAt(float along) { return std::lerp(kSmallestSize, kLargestSize, std::clamp(along, 0.0F, 1.0F)); }

float AlongSize(float size) { return (size - kSmallestSize) / (kLargestSize - kSmallestSize); }

Toolbar Panels::PaintToolbar(const ToolbarLook& look) {
    const float scale = look.scale, edge = std::max(1.0F, scale);
    const std::optional<TextMask> hint =
        text_(look.nothing_on ? "No overlays are on. Turn them on in Settings."
                              : "Drag to move, scroll to resize, hold Shift for a grid",
              kText * scale);
    const std::optional<TextMask> reset = text_("Reset", kText * scale), key = text_(look.key, kKeyText * scale);
    if (!hint || !reset || !key) return {};

    const float round = std::round(kRound * scale), key_high = std::round(kKeyHeight * scale);
    const float key_wide =
        look.key.empty() ? 0.0F : std::max(key_high, static_cast<float>(key->width) + 2.0F * kKeyPadding * scale);
    const float reset_wide =
        look.nothing_on ? 0.0F : std::round(static_cast<float>(reset->width) + 2.0F * kButtonPadding * scale);
    const float reset_left = static_cast<float>(hint->width) + std::round(kHintGap * scale);
    const float column = reset_left + (look.nothing_on ? 0.0F : reset_wide + std::round(kButtonGap * scale));
    const float column_wide = std::ceil(std::max(round, key_wide)), middle = column + column_wide / 2.0F;
    const float high = round + (look.key.empty() ? 0.0F : std::round(kKeyGap * scale) + key_high);
    Canvas canvas(Whole(column + column_wide), Whole(high));

    const auto pill = [&](Point from, Point to, bool hot) {
        const float radius = (to.y - from.y) / 2.0F;
        canvas.Round(from, to, radius, hot ? kButtonHot : kButton);
        canvas.Outline(from, to, radius, edge, kFaint);
    };
    canvas.Text(*hint, 0.0F, round / 2.0F, kSoftInk);

    Toolbar bar;
    if (!look.nothing_on) {
        pill({reset_left, 0.0F}, {reset_left + reset_wide, round}, look.hot == Button::kReset);
        canvas.Text(*reset, reset_left + kButtonPadding * scale, round / 2.0F, kInk);
        bar.reset = Around(reset_left, 0.0F, reset_wide, round);
    }
    pill({middle - round / 2.0F, 0.0F}, {middle + round / 2.0F, round}, look.hot == Button::kClose);
    const float arm = kCross * scale, center = round / 2.0F;
    canvas.Line({middle - arm, center - arm}, {middle + arm, center + arm}, kCrossStroke * scale, kInk);
    canvas.Line({middle - arm, center + arm}, {middle + arm, center - arm}, kCrossStroke * scale, kInk);
    if (!look.key.empty()) {
        pill({middle - key_wide / 2.0F, high - key_high}, {middle + key_wide / 2.0F, high}, false);
        canvas.Text(*key, middle - static_cast<float>(key->width) / 2.0F, high - key_high / 2.0F, kInk);
    }
    bar.close = Around(column, 0.0F, column_wide, high);
    bar.bitmap = canvas.Take(++ids_);
    return bar;
}

Card Panels::PaintCard(const CardLook& look) {
    const float scale = look.scale;
    const std::optional<TextMask> name = text_(look.name, kText * scale), size = text_("Size", kSmallText * scale),
                                  opacity = text_("Opacity", kSmallText * scale),
                                  size_now = text_(Percent(look.style.size), kSmallText * scale),
                                  opacity_now = text_(Percent(look.style.opacity), kSmallText * scale);
    if (!name || !size || !opacity || !size_now || !opacity_now) return {};
    const float wide = std::round(kCardWidth * scale), high = std::round(kCardHeight * scale);
    const float left = kCardPadding * scale, right = wide - left;
    Canvas canvas(Whole(wide), Whole(high));
    canvas.Round({0.0F, 0.0F}, {wide, high}, kCardRadius * scale, kPanel);
    canvas.Outline({0.0F, 0.0F}, {wide, high}, kCardRadius * scale, std::max(1.0F, scale), kFaint);

    Card card;
    card.track = kTrackLeft * scale;
    card.track_length = kTrackLength * scale;
    canvas.Text(*name, left, kTitleMiddle * scale, look.style.hidden ? kSoftInk : kInk);

    const float eye_wide = kEyeButton * scale, eye_middle = kTitleMiddle * scale;
    const Point eye{right - eye_wide / 2.0F + 4.0F * scale, eye_middle};
    card.eye = Around(eye.x - eye_wide / 2.0F, eye_middle - eye_wide / 2.0F, eye_wide, eye_wide);
    if (look.hot == Button::kEye) {
        const float half = eye_wide / 2.0F - 2.0F * scale;
        canvas.Round({eye.x - half, eye.y - half}, {eye.x + half, eye.y + half}, 6.0F * scale, kFaint);
    }
    canvas.Eye(eye, 7.5F * scale, 4.8F * scale, 1.5F * scale, look.style.hidden ? kSoftInk : kInk);
    if (look.style.hidden) {
        const float reach = 6.0F * scale;
        canvas.Line({eye.x - reach, eye.y + reach}, {eye.x + reach, eye.y - reach}, 1.75F * scale, kInk);
    }

    const auto slider = [&](const TextMask& label, const TextMask& now, float at, float along, bool hot) {
        const float middle = at * scale, half = kTrackThickness * scale / 2.0F;
        const float knob = card.track + card.track_length * std::clamp(along, 0.0F, 1.0F);
        canvas.Text(label, left, middle, kSoftInk);
        canvas.Text(now, right - static_cast<float>(now.width), middle, kInk);
        canvas.Round({card.track, middle - half}, {card.track + card.track_length, middle + half}, half, kFaint);
        canvas.Round({card.track, middle - half}, {std::max(knob, card.track + 2.0F * half), middle + half}, half,
                     kSoftInk);
        canvas.Disc({knob, middle}, (hot ? kKnobHot : kKnob) * scale, kInk);
        const float beyond = kKnobHot * scale;
        return Around(card.track - beyond, middle - kRowHeight * scale / 2.0F, card.track_length + 2.0F * beyond,
                      kRowHeight * scale);
    };
    card.size = slider(*size, *size_now, kSizeMiddle, AlongSize(look.style.size), look.hot == Button::kSize);
    card.opacity = slider(*opacity, *opacity_now, kOpacityMiddle, look.style.opacity, look.hot == Button::kOpacity);
    card.bitmap = canvas.Take(++ids_);
    return card;
}

std::shared_ptr<const graphics::OverlayBitmap> Panels::PaintGrip(float scale, bool hot) {
    const float radius = (hot ? kGripHot : kGrip) * scale, rim = std::max(1.0F, 1.5F * scale);
    const std::uint32_t whole = 2 * Whole(radius + rim);
    const Point center{static_cast<float>(whole) / 2.0F, static_cast<float>(whole) / 2.0F};
    Canvas canvas(whole, whole);
    canvas.Disc(center, radius + rim, kButton);
    canvas.Disc(center, radius, kInk);
    return canvas.Take(++ids_);
}

}
