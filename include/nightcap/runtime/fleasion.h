// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_RUNTIME_FLEASION_H_
#define NIGHTCAP_RUNTIME_FLEASION_H_

#include <filesystem>
#include <optional>

#include "nightcap/runtime/environment.h"

namespace nightcap::runtime {

// True when something accepts TCP connections on 127.0.0.1:`port` within
// `timeout_ms`. Env mode needs Fleasion's proxy up before Roblox starts.
bool FleasionProxyReachable(int port, int timeout_ms);

// Whether Sober is deployed in the system or user Flatpak installation.
// On Linux, Fleasion's Env Proxy mode refuses to start without it. Unknown
// inside Nightcap's own Flatpak, which cannot see the host's installations.
std::optional<bool> SoberInstalled(const Environment& environment, const std::filesystem::path& home,
                                   const std::filesystem::path& system_flatpak = "/var/lib/flatpak");

}

#endif
