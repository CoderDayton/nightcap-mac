// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/network/proxy.h"

#include <arpa/inet.h>
#include <netinet/in.h>

#include <algorithm>
#include <utility>

namespace nightcap::network {
namespace {

constexpr std::string_view kNoHostAndPort = "system proxy has no valid host and port";
constexpr std::string_view kUnsupported = "system proxy must use HTTP, HTTPS, or SOCKS5";
constexpr std::string_view kAuthenticated = "authenticated system proxies are not supported";
constexpr std::string_view kNoMethod = "system proxy resolver returned no connection method";
constexpr std::string_view kBadCredentials = "system proxy has invalid credentials";
constexpr std::string_view kForbiddenHostBytes = "/\\@[]?#%";
constexpr std::string_view kEncodedZone = "%25";
constexpr std::size_t kSocksCredentialLimit = 255;

char ascii_lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

bool iequals(std::string_view a, std::string_view b) {
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) { return ascii_lower(x) == ascii_lower(y); });
}

std::optional<ProxyScheme> parse_scheme(std::string_view scheme) {
    if (iequals(scheme, "http") || iequals(scheme, "https")) return ProxyScheme::kHttp;
    if (iequals(scheme, "socks") || iequals(scheme, "socks5") || iequals(scheme, "socks5h"))
        return ProxyScheme::kSocks5h;
    return std::nullopt;
}

bool unreserved(char c);

bool valid_address_bytes(std::string_view host) {
    if (host.empty()) return false;
    for (const char c : host) {
        const auto byte = static_cast<unsigned char>(c);
        if (byte <= 0x20 || byte == 0x7f || kForbiddenHostBytes.find(c) != std::string_view::npos) return false;
    }
    return true;
}

bool valid_host(std::string_view host) {
    if (host.find(':') == std::string_view::npos) return valid_address_bytes(host);
    const std::size_t percent = host.find('%');
    const std::string_view address = host.substr(0, percent);
    if (!valid_address_bytes(address)) return false;
    if (percent != std::string_view::npos) {
        const std::string_view zone = host.substr(percent + 1);
        if (zone.empty() || !std::ranges::all_of(zone, unreserved)) return false;
    }
    const std::string text(address);
    in6_addr parsed{};
    return ::inet_pton(AF_INET6, text.c_str(), &parsed) == 1;
}

bool valid_credentials(ProxyScheme scheme, std::string_view username, std::string_view password) {
    if (username.find('\0') != std::string_view::npos || password.find('\0') != std::string_view::npos) return false;
    if (!password.empty() && username.empty()) return false;
    return scheme != ProxyScheme::kSocks5h ||
           (username.size() <= kSocksCredentialLimit && password.size() <= kSocksCredentialLimit);
}

std::optional<std::uint16_t> parse_port(std::string_view text) {
    if (text.empty()) return std::nullopt;
    std::uint32_t value = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') return std::nullopt;
        value = std::min<std::uint32_t>(value * 10 + static_cast<std::uint32_t>(c - '0'), 65536);
    }
    if (value == 0 || value > 65535) return std::nullopt;
    return static_cast<std::uint16_t>(value);
}

bool unreserved(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.' ||
           c == '_' || c == '~';
}

int hex_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

std::optional<std::string_view> authority_of(std::string_view uri) {
    const std::size_t separator = uri.find("://");
    if (separator == std::string_view::npos) return std::nullopt;
    const std::string_view rest = uri.substr(separator + 3);
    return rest.substr(0, rest.find_first_of("/?#"));
}

std::optional<Proxy> reject(std::string* why, std::string_view reason) {
    if (why != nullptr) *why = std::string(reason);
    return std::nullopt;
}

}

std::string_view scheme_name(ProxyScheme scheme) {
    switch (scheme) {
    case ProxyScheme::kHttp: return "http";
    case ProxyScheme::kSocks5h: return "socks5h";
    }
    return "http";
}

std::optional<Proxy> parse_proxy(const ProxyFields& fields) {
    const auto scheme = parse_scheme(fields.scheme);
    if (!scheme || !valid_host(fields.host)) return std::nullopt;
    const auto port = parse_port(fields.port);
    if (!port || !valid_credentials(*scheme, fields.username, fields.password)) return std::nullopt;
    return Proxy{*scheme, std::string(fields.host), *port, std::string(fields.username), std::string(fields.password)};
}

std::optional<Proxy> proxy_from_environment(const runtime::Environment& environment) {
    const auto host = environment.Get("NIGHTCAP_HTTP_PROXY_HOST");
    if (!host || host->empty()) return std::nullopt;
    const auto port = environment.Get("NIGHTCAP_HTTP_PROXY_PORT");
    if (!port) return std::nullopt;
    std::string scheme = environment.Get("NIGHTCAP_HTTP_PROXY_SCHEME").value_or("");
    if (scheme.empty()) scheme = "http";
    const std::string username = environment.Get("NIGHTCAP_HTTP_PROXY_USERNAME").value_or("");
    const std::string password = environment.Get("NIGHTCAP_HTTP_PROXY_PASSWORD").value_or("");
    return parse_proxy({scheme, *host, *port, username, password});
}

std::string proxy_url(const Proxy& proxy, Credentials credentials) {
    std::string url(scheme_name(proxy.scheme));
    url += "://";
    if (credentials == Credentials::kInclude && !proxy.username.empty()) {
        url += percent_encode(proxy.username);
        url += ':';
        url += percent_encode(proxy.password);
        url += '@';
    }
    if (proxy.host.find(':') != std::string::npos) {
        const std::size_t percent = proxy.host.find('%');
        url += '[';
        url += std::string_view(proxy.host).substr(0, percent);
        if (percent != std::string::npos) {
            url += kEncodedZone;
            url += std::string_view(proxy.host).substr(percent + 1);
        }
        url += ']';
    } else {
        url += proxy.host;
    }
    url += ':';
    url += std::to_string(proxy.port);
    return url;
}

std::string percent_encode(std::string_view bytes) {
    constexpr std::string_view kHex = "0123456789ABCDEF";
    std::string encoded;
    encoded.reserve(bytes.size());
    for (const char c : bytes) {
        if (unreserved(c)) {
            encoded += c;
            continue;
        }
        const auto byte = static_cast<unsigned char>(c);
        encoded += '%';
        encoded += kHex[byte >> 4];
        encoded += kHex[byte & 0x0f];
    }
    return encoded;
}

std::optional<std::string> percent_decode(std::string_view text) {
    std::string decoded;
    decoded.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '%') {
            decoded += text[i];
            continue;
        }
        if (text.size() - i < 3) return std::nullopt;
        const int high = hex_value(text[i + 1]);
        const int low = hex_value(text[i + 2]);
        if (high < 0 || low < 0) return std::nullopt;
        decoded += static_cast<char>(high * 16 + low);
        i += 2;
    }
    return decoded;
}

std::optional<Proxy> parse_proxy_uri(std::string_view uri, std::string* why) {
    const auto found = authority_of(uri);
    if (!found) return reject(why, kNoHostAndPort);
    const std::string_view scheme = uri.substr(0, uri.find("://"));
    std::string_view authority = *found;
    std::optional<std::string_view> userinfo;
    if (const std::size_t at = authority.rfind('@'); at != std::string_view::npos) {
        userinfo = authority.substr(0, at);
        authority = authority.substr(at + 1);
    }
    std::string_view host;
    std::string bracketed;
    std::string_view port;
    if (!authority.empty() && authority.front() == '[') {
        const std::size_t close = authority.find(']');
        if (close == std::string_view::npos) return reject(why, kNoHostAndPort);
        host = authority.substr(1, close - 1);
        const std::string_view after = authority.substr(close + 1);
        if (after.empty() || after.front() != ':' || host.find(':') == std::string_view::npos) {
            return reject(why, kNoHostAndPort);
        }
        port = after.substr(1);
        if (const std::size_t zone = host.find(kEncodedZone); zone != std::string_view::npos) {
            bracketed = std::string(host.substr(0, zone)) + "%" + std::string(host.substr(zone + kEncodedZone.size()));
            host = bracketed;
        }
    } else {
        const std::size_t colon = authority.rfind(':');
        if (colon == std::string_view::npos) return reject(why, kNoHostAndPort);
        host = authority.substr(0, colon);
        port = authority.substr(colon + 1);
        if (host.find_first_of("[]") != std::string_view::npos) return reject(why, kNoHostAndPort);
    }
    if (host.empty() || port.empty()) return reject(why, kNoHostAndPort);
    const auto scheme_kind = parse_scheme(scheme);
    if (!scheme_kind) return reject(why, kUnsupported);
    if (!valid_host(host) || !parse_port(port)) return reject(why, kNoHostAndPort);
    std::string username;
    std::string password;
    if (userinfo) {
        const std::size_t colon = userinfo->find(':');
        auto user = percent_decode(userinfo->substr(0, colon));
        auto pass = colon == std::string_view::npos ? std::optional<std::string>(std::string())
                                                    : percent_decode(userinfo->substr(colon + 1));
        if (!user || !pass) return reject(why, kBadCredentials);
        username = std::move(*user);
        password = std::move(*pass);
    }
    if (!valid_credentials(*scheme_kind, username, password)) return reject(why, kBadCredentials);
    return parse_proxy({scheme, host, port, username, password});
}

Result<std::optional<Proxy>> select_system_proxy(std::span<const std::string> candidates) {
    std::string reason(kNoMethod);
    for (const std::string& candidate : candidates) {
        if (iequals(candidate, "direct://")) return std::optional<Proxy>();
        if (const auto authority = authority_of(candidate);
            authority && authority->find('@') != std::string_view::npos) {
            reason = kAuthenticated;
            continue;
        }
        std::string why;
        if (auto proxy = parse_proxy_uri(candidate, &why)) return proxy;
        reason = std::move(why);
    }
    return fail(std::move(reason));
}

std::optional<std::uint16_t> local_proxy_port(const std::optional<Proxy>& proxy) {
    if (!proxy || proxy->scheme != ProxyScheme::kHttp || !proxy->username.empty() ||
        (proxy->host != "127.0.0.1" && proxy->host != "localhost")) {
        return std::nullopt;
    }
    return proxy->port;
}

bool add_local_proxy(const std::optional<Proxy>& proxy, std::vector<std::string>& environment) {
    const std::optional<std::uint16_t> port = local_proxy_port(proxy);
    if (!port) return false;
    // The tools that look for it compare the whole address, with the host as a number.
    const std::string url = "http://127.0.0.1:" + std::to_string(*port);
    for (const std::string_view name : {"HTTPS_PROXY=", "https_proxy=", "ALL_PROXY=", "all_proxy="}) {
        if (std::ranges::find(environment, std::string(name) + url) != environment.end()) return false;
    }
    const std::string marker = std::string(kProxyAddedVariable) + '=';
    std::erase_if(environment, [&marker](const std::string& entry) {
        return entry.starts_with("HTTPS_PROXY=") || entry.starts_with(marker);
    });
    environment.push_back("HTTPS_PROXY=" + url);
    environment.push_back(marker + '1');
    return true;
}

}
