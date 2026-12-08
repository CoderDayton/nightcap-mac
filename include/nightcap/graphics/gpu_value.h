// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_GRAPHICS_GPU_VALUE_H_
#define NIGHTCAP_GRAPHICS_GPU_VALUE_H_

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>

namespace nightcap::graphics {

// graphics.gpu names a GPU as "<name>@<id>", the id being its Vulkan device
// UUID in 32 lowercase hex digits, or as a name alone.
struct GpuValue {
    std::string_view name;
    std::string_view id;
};

inline constexpr std::size_t kGpuIdLength = 32;

inline GpuValue ParseGpuValue(std::string_view value) {
    const std::size_t at = value.rfind('@');
    if (at == std::string_view::npos || value.size() - at - 1 != kGpuIdLength) return {value, {}};
    const std::string_view id = value.substr(at + 1);
    const bool hex = std::ranges::all_of(id, [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
    return hex ? GpuValue{value.substr(0, at), id} : GpuValue{value, {}};
}

inline std::string FormatGpuValue(std::string_view name, std::string_view id) {
    return id.empty() ? std::string(name) : std::string(name) + "@" + std::string(id);
}

}

#endif
