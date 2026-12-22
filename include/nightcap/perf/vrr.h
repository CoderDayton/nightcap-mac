// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace nightcap::perf {

// A connected screen, named as desktops name it (DP-3, HDMI-A-1, eDP-1).
struct VrrConnector {
    std::string name;
    bool capable = false;
};

enum class VrrScreenState { kUnknown, kCapable, kIncapable };

std::string DrmConnectorName(std::uint32_t type, std::uint32_t number);

// Asks the kernel which connected screens can do variable refresh.
std::vector<VrrConnector> ReadVrrConnectors(const std::filesystem::path& dri = "/dev/dri");

// The named screen's state. An unmatched or empty name is incapable only when no screen is capable.
VrrScreenState VrrScreen(std::span<const VrrConnector> connectors, std::string_view name);

}
