// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/runtime/network_proxy.h"

#include <algorithm>
#include <charconv>
#include <utility>

namespace nightcap {
namespace runtime {
namespace {

std::string EncodeProxyCredential(std::string_view value) {
  constexpr char hex[] = "0123456789ABCDEF";
  std::string encoded;
  for (const char character : value) {
    const auto byte = static_cast<unsigned char>(character);
    if ((byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') ||
        (byte >= '0' && byte <= '9') || byte == '-' || byte == '.' ||
        byte == '_' || byte == '~') {
      encoded += static_cast<char>(byte);
    } else {
      encoded += '%';
      encoded += hex[byte >> 4];
      encoded += hex[byte & 15];
    }
  }
  return encoded;
}

}  // namespace

std::optional<NetworkProxyConfig> ReadNetworkProxy(
    const Environment& environment) {
  const std::optional<std::string> host =
      environment.Get("NIGHTCAP_HTTP_PROXY_HOST");
  const std::optional<std::string> port =
      environment.Get("NIGHTCAP_HTTP_PROXY_PORT");
  const std::string scheme =
      environment.GetOr("NIGHTCAP_HTTP_PROXY_SCHEME", "http");
  if (!host.has_value() || host->empty() || !port.has_value()) {
    return std::nullopt;
  }
  return ParseNetworkProxyConfig(
      *host, *port, scheme,
      environment.GetOr("NIGHTCAP_HTTP_PROXY_USERNAME", ""),
      environment.GetOr("NIGHTCAP_HTTP_PROXY_PASSWORD", ""));
}

std::optional<NetworkProxyConfig> ParseNetworkProxyConfig(
    std::string_view host, std::string_view port, std::string_view scheme,
    std::string_view username, std::string_view password) {
  std::string normalized_scheme;
  if (scheme == "http" || scheme == "https") {
    // Desktop resolvers commonly label the proxy selected for an HTTPS URL as
    // `https://` even when the local endpoint speaks plain HTTP CONNECT.
    normalized_scheme = "http";
  } else if (scheme == "socks" || scheme == "socks5" ||
             scheme == "socks5h") {
    normalized_scheme = "socks5h";
  } else {
    return std::nullopt;
  }
  if ((username.empty() && !password.empty()) ||
      username.find('\0') != std::string_view::npos ||
      password.find('\0') != std::string_view::npos ||
      (normalized_scheme == "socks5h" &&
       (username.size() > 255 || password.size() > 255))) {
    return std::nullopt;
  }
  if (host.empty() || port.empty() || host.find("://") != std::string::npos ||
      std::any_of(host.begin(), host.end(), [](unsigned char character) {
        return character <= 0x20 || character == 0x7f || character == '/' ||
               character == '\\' || character == '@' || character == '[' ||
               character == ']' || character == '?' || character == '#';
      })) {
    return std::nullopt;
  }
  int parsed_port = 0;
  const auto conversion =
      std::from_chars(port.data(), port.data() + port.size(), parsed_port);
  if (conversion.ec != std::errc() ||
      conversion.ptr != port.data() + port.size() || parsed_port <= 0 ||
      parsed_port > 65535) {
    return std::nullopt;
  }
  return NetworkProxyConfig{std::move(normalized_scheme), std::string(host),
                            parsed_port, std::string(username),
                            std::string(password)};
}

std::string BuildNetworkProxyUrl(const NetworkProxyConfig& proxy,
                                 bool include_credentials) {
  const bool ipv6 = proxy.host.find(':') != std::string::npos;
  const std::string credentials =
      include_credentials && !proxy.username.empty()
          ? EncodeProxyCredential(proxy.username) + ":" +
                EncodeProxyCredential(proxy.password) + "@"
          : std::string();
  return proxy.scheme + "://" + credentials + (ipv6 ? "[" : "") +
         proxy.host + (ipv6 ? "]" : "") + ":" + std::to_string(proxy.port);
}

}  // namespace runtime
}  // namespace nightcap
