// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string_view>

#include "nightcap/loader/host_library.h"

namespace nightcap::darwin {

inline constexpr std::string_view kSystemConfigurationInstallName =
    "/System/Library/Frameworks/SystemConfiguration.framework/Versions/A/SystemConfiguration";

// Reachability from the default route, the primary interface, and empty preferences.
loader::HostLibrary make_systemconfiguration();

}
