// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <string_view>

#include "nightcap/loader/host_library.h"

namespace nightcap::darwin {

inline constexpr std::string_view kCoreServicesInstallName =
    "/System/Library/Frameworks/CoreServices.framework/Versions/A/CoreServices";

// Uniform type identifiers for common file extensions, FSEvents over inotify,
// and a US ANSI UCKeyTranslate.
loader::HostLibrary make_coreservices();

}  // namespace nightcap::darwin
