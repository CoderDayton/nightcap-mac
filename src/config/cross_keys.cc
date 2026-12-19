// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/config/cross_keys.h"

#include <algorithm>
#include <optional>

namespace nightcap::config {
namespace {

constexpr std::string_view kPairKeys[] = {"network.proxy_host", "network.proxy_port", "network.proxy_scheme"};
constexpr std::string_view kSystemKeys[] = {"network.use_system_proxy", "network.proxy_host", "network.proxy_port"};
constexpr std::string_view kLoginKeys[] = {
    "network.proxy_username", "network.proxy_password", "network.proxy_host", "network.proxy_port"};
constexpr std::string_view kValidKeys[] = {
    "network.proxy_host", "network.proxy_port", "network.proxy_scheme", "network.proxy_username",
    "network.proxy_password"};

bool PairHolds(const Settings& s) {
    const NetworkSettings& n = s.network;
    return n.proxy_host.has_value() == n.proxy_port.has_value() && (!n.proxy_scheme || n.proxy_host);
}

bool SystemHolds(const Settings& s) { return !(s.network.use_system_proxy && s.network.proxy_host.has_value()); }

bool LoginHolds(const Settings& s) {
    const NetworkSettings& n = s.network;
    if (n.proxy_username.has_value() != n.proxy_password.has_value()) return false;
    return !n.proxy_username || (n.proxy_host && !n.proxy_username->empty());
}

bool ValidHolds(const Settings& s) { return !s.network.proxy_host || FixedProxy(s.network).has_value(); }

constexpr CrossKeyRule kRules[] = {
    {"proxy_pair", kPairKeys, "network.proxy_host and network.proxy_port must be configured together",
     "A fixed proxy needs both a host and a port.", &PairHolds},
    {"system_or_fixed_proxy", kSystemKeys, "network.use_system_proxy cannot be combined with a fixed proxy",
     "The system proxy and a fixed proxy cannot both be used.", &SystemHolds},
    {"proxy_login", kLoginKeys,
     "proxy_username and proxy_password require a fixed proxy and must be configured together with a nonempty "
     "username",
     "A proxy login needs a fixed proxy and a username.", &LoginHolds},
    {"proxy_valid", kValidKeys,
     "network proxy must use a valid host without a scheme, a port from 1 to 65535, an HTTP or SOCKS5 scheme, and "
     "valid credentials",
     "The fixed proxy needs a host without a scheme and a port from 1 to 65535.", &ValidHolds},
};

}

bool CrossKeyRule::involves(std::string_view key) const { return std::ranges::find(keys, key) != keys.end(); }

std::span<const CrossKeyRule> CrossKeyRules() { return kRules; }

const CrossKeyRule* BrokenCrossKeyRule(const Settings& settings) {
    for (const CrossKeyRule& rule : kRules) {
        if (!rule.holds(settings)) return &rule;
    }
    return nullptr;
}

}
