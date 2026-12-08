// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/vr/bindings.h"

namespace nightcap::vr {
namespace {

using enum Action;

constexpr Binding kSimple[] = {
    {kAimPose, kBoth, "input/aim/pose"},     {kGripPose, kBoth, "input/grip/pose"}, {kHaptic, kBoth, "output/haptic"},
    {kTrigger, kBoth, "input/select/click"}, {kMenu, kBoth, "input/menu/click"},
};

constexpr Binding kTouch[] = {
    {kAimPose, kBoth, "input/aim/pose"},
    {kGripPose, kBoth, "input/grip/pose"},
    {kHaptic, kBoth, "output/haptic"},
    {kTrigger, kBoth, "input/trigger/value"},
    {kGrip, kBoth, "input/squeeze/value"},
    {kStick, kBoth, "input/thumbstick"},
    {kStickClick, kBoth, "input/thumbstick/click"},
    {kPrimary, kLeft, "input/x/click"},
    {kSecondary, kLeft, "input/y/click"},
    {kPrimary, kRight, "input/a/click"},
    {kSecondary, kRight, "input/b/click"},
    {kMenu, kLeft, "input/menu/click"},
};

// Index has no menu button an app may use, so the left B opens the menu.
constexpr Binding kIndex[] = {
    {kAimPose, kBoth, "input/aim/pose"},
    {kGripPose, kBoth, "input/grip/pose"},
    {kHaptic, kBoth, "output/haptic"},
    {kTrigger, kBoth, "input/trigger/value"},
    {kGrip, kBoth, "input/squeeze/value"},
    {kStick, kBoth, "input/thumbstick"},
    {kStickClick, kBoth, "input/thumbstick/click"},
    {kPrimary, kBoth, "input/a/click"},
    {kSecondary, kRight, "input/b/click"},
    {kMenu, kLeft, "input/b/click"},
};

constexpr Binding kVive[] = {
    {kAimPose, kBoth, "input/aim/pose"},
    {kGripPose, kBoth, "input/grip/pose"},
    {kHaptic, kBoth, "output/haptic"},
    {kTrigger, kBoth, "input/trigger/value"},
    {kGrip, kBoth, "input/squeeze/click"},
    {kStick, kBoth, "input/trackpad"},
    {kStickClick, kBoth, "input/trackpad/click"},
    {kMenu, kBoth, "input/menu/click"},
};

constexpr Binding kWindowsMixedReality[] = {
    {kAimPose, kBoth, "input/aim/pose"},
    {kGripPose, kBoth, "input/grip/pose"},
    {kHaptic, kBoth, "output/haptic"},
    {kTrigger, kBoth, "input/trigger/value"},
    {kGrip, kBoth, "input/squeeze/click"},
    {kStick, kBoth, "input/thumbstick"},
    {kStickClick, kBoth, "input/thumbstick/click"},
    {kPrimary, kBoth, "input/trackpad/click"},
    {kMenu, kBoth, "input/menu/click"},
};

constexpr Binding kHands[] = {
    {kAimPose, kBoth, "input/aim/pose"},
    {kGripPose, kBoth, "input/grip/pose"},
    {kTrigger, kBoth, "input/pinch_ext/value"},
    {kGrip, kBoth, "input/grasp_ext/value"},
};

constexpr Profile kProfiles[] = {
    {"/interaction_profiles/khr/simple_controller", {}, kSimple},
    {"/interaction_profiles/oculus/touch_controller", {}, kTouch},
    {"/interaction_profiles/valve/index_controller", {}, kIndex},
    {"/interaction_profiles/htc/vive_controller", {}, kVive},
    {"/interaction_profiles/microsoft/motion_controller", {}, kWindowsMixedReality},
    {"/interaction_profiles/ext/hand_interaction_ext", "XR_EXT_hand_interaction", kHands},
};

}

std::span<const Profile> Profiles() { return kProfiles; }

}
