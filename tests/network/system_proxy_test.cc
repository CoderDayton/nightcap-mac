// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/network/system_proxy.h"

#include <gtest/gtest.h>

#include <chrono>
#include <string>

namespace nightcap::network {
namespace {

bool known_failure(const std::string& message, std::string_view timeout_text) {
    return message == "system proxy resolver is unavailable" || message == timeout_text ||
           message.starts_with("could not resolve system proxy: ") ||
           message == "system proxy resolver returned no connection method" ||
           message == "authenticated system proxies are not supported" ||
           message == "system proxy has no valid host and port" ||
           message == "system proxy must use HTTP, HTTPS, or SOCKS5";
}

void expect_returns_within(std::chrono::milliseconds timeout, std::string_view timeout_text) {
    const auto started = std::chrono::steady_clock::now();
    const auto result = resolve_system_proxy(timeout);
    const auto took = std::chrono::steady_clock::now() - started;
    EXPECT_LT(took, timeout + std::chrono::seconds(1));
    if (!result) {
        EXPECT_TRUE(known_failure(result.error().message, timeout_text)) << result.error().message;
    }
}

TEST(ResolveSystemProxyTest, ReturnsWithinTheTimeout) {
    expect_returns_within(std::chrono::seconds(1), "system proxy lookup took over 1 s");
}

TEST(ResolveSystemProxyTest, AZeroTimeoutStillReturns) {
    expect_returns_within(std::chrono::milliseconds(0), "system proxy lookup took over 1 s");
}

TEST(ResolveSystemProxyTest, CanBeCalledRepeatedly) {
    for (int i = 0; i < 3; ++i)
        expect_returns_within(std::chrono::milliseconds(500), "system proxy lookup took over 1 s");
}

}
}
