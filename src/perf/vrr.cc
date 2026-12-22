// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/perf/vrr.h"

#include <drm/drm.h>
#include <drm/drm_mode.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <system_error>

namespace nightcap::perf {
namespace {

constexpr std::uint32_t kConnected = 1;

bool Ask(int fd, unsigned long request, void* argument) {
    int result = 0;
    do {
        result = ::ioctl(fd, request, argument);
    } while (result != 0 && (errno == EINTR || errno == EAGAIN));
    return result == 0;
}

template <typename T>
std::uint64_t Address(std::vector<T>& values) {
    return reinterpret_cast<std::uintptr_t>(values.data());
}

bool IsVrrCapable(int fd, std::uint32_t property, std::uint64_t value) {
    drm_mode_get_property info{};
    info.prop_id = property;
    return Ask(fd, DRM_IOCTL_MODE_GETPROPERTY, &info) &&
           std::strncmp(info.name, "vrr_capable", sizeof(info.name)) == 0 && value != 0;
}

void ReadCard(int fd, std::vector<VrrConnector>& found) {
    drm_mode_card_res resources{};
    if (!Ask(fd, DRM_IOCTL_MODE_GETRESOURCES, &resources)) return;
    std::vector<std::uint32_t> ids(resources.count_connectors);
    resources = {};
    resources.count_connectors = static_cast<std::uint32_t>(ids.size());
    resources.connector_id_ptr = Address(ids);
    if (!Ask(fd, DRM_IOCTL_MODE_GETRESOURCES, &resources)) return;
    ids.resize(std::min<std::size_t>(ids.size(), resources.count_connectors));
    for (const std::uint32_t id : ids) {
        // Room for one mode keeps the kernel from probing the screen again.
        drm_mode_modeinfo mode{};
        drm_mode_get_connector connector{};
        connector.connector_id = id;
        connector.count_modes = 1;
        connector.modes_ptr = reinterpret_cast<std::uintptr_t>(&mode);
        if (!Ask(fd, DRM_IOCTL_MODE_GETCONNECTOR, &connector) || connector.connection != kConnected) continue;
        std::vector<std::uint32_t> properties(connector.count_props);
        std::vector<std::uint64_t> values(connector.count_props);
        connector.count_encoders = 0;
        connector.count_modes = 1;
        connector.modes_ptr = reinterpret_cast<std::uintptr_t>(&mode);
        connector.props_ptr = Address(properties);
        connector.prop_values_ptr = Address(values);
        if (!Ask(fd, DRM_IOCTL_MODE_GETCONNECTOR, &connector)) continue;
        VrrConnector screen{DrmConnectorName(connector.connector_type, connector.connector_type_id), false};
        const std::size_t count = std::min<std::size_t>(properties.size(), connector.count_props);
        for (std::size_t i = 0; i < count && !screen.capable; ++i)
            screen.capable = IsVrrCapable(fd, properties[i], values[i]);
        found.push_back(std::move(screen));
    }
}

}

std::string DrmConnectorName(std::uint32_t type, std::uint32_t number) {
    // The kernel's names, by connector type.
    static constexpr std::array<std::string_view, 21> kNames{
        "Unknown", "VGA",    "DVI-I", "DVI-D", "DVI-A",   "Composite", "SVIDEO", "LVDS",      "Component", "DIN", "DP",
        "HDMI-A",  "HDMI-B", "TV",    "eDP",   "Virtual", "DSI",       "DPI",    "Writeback", "SPI",       "USB"};
    const std::string_view name = type < kNames.size() ? kNames[type] : kNames[0];
    return std::string(name) + '-' + std::to_string(number);
}

std::vector<VrrConnector> ReadVrrConnectors(const std::filesystem::path& dri) {
    std::vector<VrrConnector> found;
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator(dri, error)) {
        if (!entry.path().filename().string().starts_with("card")) continue;
        const int fd = ::open(entry.path().c_str(), O_RDWR | O_CLOEXEC);
        if (fd < 0) continue;
        ReadCard(fd, found);
        ::close(fd);
    }
    return found;
}

VrrScreenState VrrScreen(std::span<const VrrConnector> connectors, std::string_view name) {
    if (connectors.empty()) return VrrScreenState::kUnknown;
    const auto match = std::ranges::find(connectors, name, &VrrConnector::name);
    if (match != connectors.end()) return match->capable ? VrrScreenState::kCapable : VrrScreenState::kIncapable;
    return std::ranges::any_of(connectors, &VrrConnector::capable) ? VrrScreenState::kUnknown
                                                                   : VrrScreenState::kIncapable;
}

}
