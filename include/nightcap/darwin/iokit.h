// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <cstdint>
#include <string_view>

#include "nightcap/loader/host_library.h"

namespace nightcap::darwin {

inline constexpr std::string_view kIOKitInstallName = "/System/Library/Frameworks/IOKit.framework/Versions/A/IOKit";

// An empty registry and HID manager, plus battery power sources from sysfs.
// The client also imports four SystemConfiguration calls through IOKit.
loader::HostLibrary make_iokit();

inline constexpr std::uint32_t kDisplayService = 2;
void set_video_memory_size(std::uint64_t bytes);

}
