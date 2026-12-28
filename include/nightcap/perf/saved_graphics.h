// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace nightcap::perf {

inline constexpr std::string_view kQualityOverrideFlag = "DFIntDebugFRMQualityLevelOverride";

struct SavedGraphics {
    std::optional<long long> saved_quality;
    std::optional<long long> graphics_quality;
    std::optional<long long> optimization_mode;
    std::optional<bool> max_quality;
    std::optional<long long> frame_rate_cap;
};

SavedGraphics ParseSavedGraphics(std::string_view settings_xml);
std::optional<long long> FlagNumber(std::string_view client_settings_json, std::string_view name);
std::string DescribeSavedGraphics(const SavedGraphics& saved, std::optional<long long> quality_override);

}
