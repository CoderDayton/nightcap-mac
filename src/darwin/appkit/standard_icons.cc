// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "standard_icons.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <utility>

#include "graphics/cg.h"
#include "nightcap/darwin/coregraphics.h"
#include "registry.h"

namespace nightcap::darwin {

namespace {

using cg::PathData, cg::Point, cg::Rect, cg::Rgba;

constexpr std::int32_t kNoError = 0, kNoSuchIcon = -2581;

// An IconRef is the address of one of these.
struct StandardIcon {
    std::uint32_t code;
    void (*draw)(cg::Id context, const cg::Affine& unit);
};

constexpr Rgba kWhite{1, 1, 1, 1};
constexpr Rgba kBlue{0.20, 0.51, 0.96, 1};
constexpr Rgba kRed{0.90, 0.25, 0.24, 1};
constexpr Rgba kAmber{0.98, 0.74, 0.18, 1};
constexpr Rgba kInk{0.20, 0.15, 0.03, 1};

constexpr std::uint32_t four(const char (&code)[5]) {
    std::uint32_t value = 0;
    for (int i = 0; i < 4; ++i) value = value << 8 | static_cast<unsigned char>(code[i]);
    return value;
}
constexpr double radians(double degrees) { return degrees * std::numbers::pi / 180; }

// Shapes are in a unit square that counts up from the bottom.
void fill(cg::Id context, PathData shape, const cg::Affine& unit, const Rgba& color) {
    shape.transform(unit);
    cg::fill_shape(context, std::move(shape), color);
}
PathData disc(Point center, double radius) {
    PathData path;
    path.arc(center, radius, 0, 2 * std::numbers::pi, false);
    path.close();
    return path;
}
PathData round_bar(Point from, Point to, double width) {
    const double along = std::atan2(to.y - from.y, to.x - from.x), quarter = std::numbers::pi / 2;
    PathData path;
    path.arc(from, width / 2, along + quarter, along + 3 * quarter, false);
    path.arc(to, width / 2, along - quarter, along + quarter, false);
    path.close();
    return path;
}

void draw_information(cg::Id context, const cg::Affine& unit) {
    fill(context, disc({0.5, 0.5}, 0.45), unit, kBlue);
    fill(context, disc({0.5, 0.71}, 0.06), unit, kWhite);
    fill(context, round_bar({0.5, 0.54}, {0.5, 0.29}, 0.1), unit, kWhite);
}
void draw_warning(cg::Id context, const cg::Affine& unit) {
    constexpr double kCorner = 0.07;
    PathData triangle;
    triangle.arc({0.5, 0.84}, kCorner, radians(30), radians(150), false);
    triangle.arc({0.12, 0.18}, kCorner, radians(150), radians(270), false);
    triangle.arc({0.88, 0.18}, kCorner, radians(270), radians(390), false);
    triangle.close();
    fill(context, std::move(triangle), unit, kAmber);
    fill(context, round_bar({0.5, 0.62}, {0.5, 0.41}, 0.09), unit, kInk);
    fill(context, disc({0.5, 0.265}, 0.055), unit, kInk);
}
void draw_error(cg::Id context, const cg::Affine& unit) {
    fill(context, disc({0.5, 0.5}, 0.45), unit, kRed);
    fill(context, round_bar({0.35, 0.35}, {0.65, 0.65}, 0.1), unit, kWhite);
    fill(context, round_bar({0.35, 0.65}, {0.65, 0.35}, 0.1), unit, kWhite);
}
void draw_question(cg::Id context, const cg::Affine& unit) {
    constexpr Point kBowl{0.5, 0.62};
    constexpr double kRadius = 0.13, kStroke = 0.09;
    fill(context, disc({0.5, 0.5}, 0.45), unit, kBlue);
    PathData hook;
    hook.arc(kBowl, kRadius + kStroke / 2, radians(180), radians(-90), true);
    hook.arc(kBowl, kRadius - kStroke / 2, radians(-90), radians(180), false);
    hook.close();
    fill(context, std::move(hook), unit, kWhite);
    fill(context, disc({kBowl.x - kRadius, kBowl.y}, kStroke / 2), unit, kWhite);
    fill(context, round_bar({0.5, kBowl.y - kRadius}, {0.5, 0.42}, kStroke), unit, kWhite);
    fill(context, disc({0.5, 0.265}, 0.055), unit, kWhite);
}

constexpr std::array<StandardIcon, 4> kIcons{{
    {four("note"), draw_information},
    {four("caut"), draw_warning},
    {four("stop"), draw_error},
    {four("ques"), draw_question},
}};

std::int32_t get_icon_ref(std::int16_t, std::uint32_t creator, std::uint32_t code, const void** icon) {
    if (icon == nullptr) return kNoSuchIcon;
    const auto* const found = std::ranges::find(kIcons, code, &StandardIcon::code);
    const bool known = host_displays() && creator == four("macs") && found != kIcons.end();
    *icon = known ? found : nullptr;
    return known ? kNoError : kNoSuchIcon;
}
std::int32_t release_icon_ref(const void*) { return kNoError; }

std::int32_t plot_icon_ref(cg::Id context, const Rect* rect, std::int16_t, std::int16_t, const void*, std::uint32_t,
                           const void* icon) {
    const auto* const found = std::ranges::find_if(
        kIcons, [&](const StandardIcon& known) { return static_cast<const void*>(&known) == icon; });
    if (found == kIcons.end() || rect == nullptr) return kNoSuchIcon;
    found->draw(context, {rect->size.width, 0, 0, rect->size.height, rect->origin.x, rect->origin.y});
    return kNoError;
}

}  // namespace

void define_icon_lookup(loader::HostLibrary& core_services) {
    define(core_services, "_GetIconRef", &get_icon_ref);
    define(core_services, "_ReleaseIconRef", &release_icon_ref);
}
void define_icon_drawing(loader::HostLibrary& application_services) {
    define(application_services, "_PlotIconRefInContext", &plot_icon_ref);
}

}  // namespace nightcap::darwin
