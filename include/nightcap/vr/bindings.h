// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_VR_BINDINGS_H_
#define NIGHTCAP_VR_BINDINGS_H_

#include <span>
#include <string_view>

namespace nightcap::vr {

enum class Action { kTrigger, kGrip, kStick, kStickClick, kPrimary, kSecondary, kMenu, kAimPose, kGripPose, kHaptic };
inline constexpr std::size_t kActionCount = 10;

enum Hands : unsigned { kLeft = 1, kRight = 2, kBoth = 3 };

// `component` follows /user/hand/<side>/, as in "input/trigger/value".
struct Binding {
    Action action;
    Hands hands;
    std::string_view component;
};

struct Profile {
    std::string_view path;
    // An instance extension the profile needs, or empty.
    std::string_view extension;
    std::span<const Binding> bindings;
};

std::span<const Profile> Profiles();

}

#endif
