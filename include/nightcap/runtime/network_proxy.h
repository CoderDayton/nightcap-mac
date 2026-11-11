// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_RUNTIME_NETWORK_PROXY_H_
#define NIGHTCAP_RUNTIME_NETWORK_PROXY_H_

#include <optional>
#include <string>
#include <string_view>

#include "nightcap/runtime/environment.h"

namespace nightcap::runtime {

struct NetworkProxyConfig {
  std::string scheme = "http";
  std::string host;
  int port = 0;
  std::string username;
  std::string password;
};

std::optional<NetworkProxyConfig> ParseNetworkProxyConfig(
    std::string_view host, std::string_view port,
    std::string_view scheme = "http", std::string_view username = {},
    std::string_view password = {});
// Reads NIGHTCAP_HTTP_PROXY_HOST, _PORT, _SCHEME, _USERNAME and _PASSWORD.
std::optional<NetworkProxyConfig> ReadNetworkProxy(const Environment& environment);
std::string BuildNetworkProxyUrl(const NetworkProxyConfig& proxy,
                                 bool include_credentials = false);

}  // namespace nightcap::runtime

#endif  // NIGHTCAP_RUNTIME_NETWORK_PROXY_H_
