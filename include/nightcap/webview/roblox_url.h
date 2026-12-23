// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

#include "nightcap/base/result.h"

namespace nightcap::webview {

inline constexpr std::size_t kMaxUrlBytes = 16384;
inline constexpr std::size_t kMaxLogTokenBytes = 128;

struct Url {
    std::string_view scheme;
    std::optional<std::string_view> userinfo;
    std::optional<std::string_view> host;
    std::optional<std::string_view> port;
    std::string_view path;
    std::optional<std::string_view> query;
    std::optional<std::string_view> fragment;
};

std::optional<Url> parse_url(std::string_view text);

bool is_roblox_host(std::string_view host);

Result<void> validate_host_url(std::string_view url);
Result<std::string> normalize_host_url(std::string_view input);

enum class PageAccess { kBlocked, kAllowed, kPrivileged };
PageAccess classify_navigation(std::string_view uri);
bool is_launch_link(std::string_view uri);
// Where Roblox's sign-in page sends Studio's login code; Studio reads it in its navigation delegate.
bool is_studio_auth_link(std::string_view uri);
// Where Studio's own pages send it messages; Studio reads them in its navigation delegate and nothing answers there.
bool is_studio_message(std::string_view uri);
// The roblox://experiences/start deeplink for a launch link, which the running client joins
// without relaunching. Returns roblox:// links unchanged, and nothing for a join it can't express.
std::optional<std::string> in_app_join_link(std::string_view uri);

bool is_essential_resource(std::string_view uri);
bool http_error_hides_page(std::string_view uri);
bool retries_interrupted_resource(std::string_view uri);
bool is_challenge_page(std::string_view uri);

std::string log_token(std::string_view text, std::string_view fallback = "none");
std::string log_path(std::string_view uri);
std::string log_url(std::string_view uri);

}
