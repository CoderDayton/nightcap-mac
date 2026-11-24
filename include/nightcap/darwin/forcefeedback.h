// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string_view>

#include "nightcap/loader/host_library.h"

namespace nightcap::darwin {

inline constexpr std::string_view kForceFeedbackInstallName =
    "/System/Library/Frameworks/ForceFeedback.framework/Versions/A/ForceFeedback";
inline constexpr std::string_view kMetalInstallName = "/System/Library/Frameworks/Metal.framework/Versions/A/Metal";

// No service is a force-feedback device: IOKit publishes no HID services to name one.
loader::HostLibrary make_forcefeedback();
loader::HostLibrary make_metal();
// Whether the client is offered a Metal device: yes unless NIGHTCAP_METAL=0, or the build has no Vulkan path.
bool metal_offered();
void set_metal_encode_thread(bool on);

}  // namespace nightcap::darwin
