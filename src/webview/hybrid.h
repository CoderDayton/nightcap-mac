// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace nightcap::webview {

inline constexpr std::string_view kHybridHandlerName = "RobloxWKHybrid";
inline constexpr std::size_t kMaxHybridIdentifierBytes = 128;
inline constexpr std::size_t kMaxHybridCallbackBytes = 1024;

enum class HybridFeature { kCaptchaShown, kCaptchaSuccess };

struct HybridEvent {
    HybridFeature feature = HybridFeature::kCaptchaShown;
    bool has_callback = false;
    friend bool operator==(const HybridEvent&, const HybridEvent&) = default;
};

bool is_hybrid_command(std::string_view command);
bool is_challenge_solved_feature(std::string_view feature);
std::string_view feature_name(HybridFeature feature);
std::optional<HybridEvent> parse_hybrid_event(std::string_view command);
// The command's module, function and feature names for the log; never its values.
std::string describe_hybrid_command(std::string_view command);

}
