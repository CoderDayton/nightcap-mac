// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "nightcap/loader/host_library.h"

namespace nightcap::darwin {

inline constexpr std::string_view kFoundationInstallName = "/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation";
inline constexpr std::string_view kCoreFoundationInstallName =
    "/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation";

// Nightcap's Foundation, written on its Objective-C runtime. Add libobjc
// first: the classes are defined into that runtime on the first call.
loader::HostLibrary make_foundation();

// Only what Foundation's own objects need so far: the class that the
// compiler's @"..." literals point at.
loader::HostLibrary make_corefoundation();

// The address of an Objective-C class symbol no framework we implement defines:
// a stand-in class whose messages log once and return nil. Null for other symbols.
std::optional<std::uintptr_t> missing_class_address(std::string_view symbol);

// The directory NSBundle reports as the main bundle (RobloxPlayer.app).
void set_main_bundle_path(std::string path);

}
