// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <string_view>

#include "nightcap/loader/host_library.h"

namespace nightcap::darwin {

inline constexpr std::string_view kForceFeedbackInstallName =
    "/System/Library/Frameworks/ForceFeedback.framework/Versions/A/ForceFeedback";
inline constexpr std::string_view kMetalInstallName = "/System/Library/Frameworks/Metal.framework/Versions/A/Metal";

// No service is a force-feedback device: IOKit publishes no HID services to name one.
loader::HostLibrary make_forcefeedback();
// The device functions only, answering "no Metal device", which keeps the client on OpenGL (docs/DARWIN_METAL.md).
loader::HostLibrary make_metal();

}  // namespace nightcap::darwin
