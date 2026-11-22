// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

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
