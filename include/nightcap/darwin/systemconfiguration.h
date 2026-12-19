// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string_view>

#include "nightcap/loader/host_library.h"

namespace nightcap::darwin {

inline constexpr std::string_view kSystemConfigurationInstallName =
    "/System/Library/Frameworks/SystemConfiguration.framework/Versions/A/SystemConfiguration";

inline constexpr std::string_view kNetworkInstallName =
    "/System/Library/Frameworks/Network.framework/Versions/A/Network";

// Reachability from the default route, the primary interface, and empty preferences.
loader::HostLibrary make_systemconfiguration();

// nw_path_monitor reporting the host's up interfaces once when started.
loader::HostLibrary make_network();

}
