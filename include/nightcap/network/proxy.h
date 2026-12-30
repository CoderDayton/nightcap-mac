// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/runtime/env.h"

namespace nightcap::network {

enum class ProxyScheme { kHttp, kSocks5h };

std::string_view scheme_name(ProxyScheme scheme);

struct Proxy {
    ProxyScheme scheme = ProxyScheme::kHttp;
    std::string host;
    std::uint16_t port = 0;
    std::string username;
    std::string password;
    friend bool operator==(const Proxy&, const Proxy&) = default;
};

struct ProxyFields {
    std::string_view scheme = "http";
    std::string_view host;
    std::string_view port;
    std::string_view username;
    std::string_view password;
};

std::optional<Proxy> parse_proxy(const ProxyFields& fields);
std::optional<Proxy> proxy_from_environment(const runtime::Environment& environment);

enum class Credentials { kOmit, kInclude };

std::string proxy_url(const Proxy& proxy, Credentials credentials = Credentials::kOmit);
std::string percent_encode(std::string_view bytes);
std::optional<std::string> percent_decode(std::string_view text);
std::optional<Proxy> parse_proxy_uri(std::string_view uri, std::string* why);
Result<std::optional<Proxy>> select_system_proxy(std::span<const std::string> candidates);

// The port of a plain HTTP proxy on this computer; nullopt for any other proxy.
std::optional<std::uint16_t> local_proxy_port(const std::optional<Proxy>& proxy);

// Marks an HTTPS_PROXY that Nightcap added, so the next start can drop it.
inline constexpr const char* kProxyAddedVariable = "NIGHTCAP_PROXY_ADDED";
// Adds a plain HTTP proxy on this computer to a process's `environment`. True when it wasn't there.
bool add_local_proxy(const std::optional<Proxy>& proxy, std::vector<std::string>& environment);

}
