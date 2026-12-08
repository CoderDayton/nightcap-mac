// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace nightcap::webview {

inline constexpr std::string_view kDefaultAppId = "org.nightcap.WebViewHelper";

using EnvironmentMap = std::map<std::string, std::string, std::less<>>;

struct HostEnvironment {
    std::vector<std::pair<std::string, std::string>> changes;
    std::string app_id;
    bool sandbox_disabled = false;
    bool software_compositing = false;
    bool trace = false;
    bool trace_bodies = false;
    friend bool operator==(const HostEnvironment&, const HostEnvironment&) = default;
};

bool is_freebsd_kernel(std::string_view kernel);
HostEnvironment decide_host_environment(std::optional<std::string_view> kernel, const EnvironmentMap& environment);

}
