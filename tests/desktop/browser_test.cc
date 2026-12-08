// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/desktop/browser.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <thread>

namespace nightcap::desktop {
namespace {

using namespace std::chrono_literals;

struct Calls {
    std::atomic<int> portal{0};
    std::atomic<int> fallback{0};
    std::atomic<int> logged{0};
};

BrowserTransport transport(Calls& calls, PortalReply reply, std::chrono::milliseconds delay = 0ms) {
    return BrowserTransport{
        [&calls, reply, delay](const std::string&) {
            std::this_thread::sleep_for(delay);
            ++calls.portal;
            return reply;
        },
        [&calls](const std::string&) {
            ++calls.fallback;
            return true;
        },
        [&calls](std::string_view) { ++calls.logged; }};
}

TEST(BrowserTest, OnlyWebLinksAreOpened) {
    EXPECT_TRUE(IsBrowserUrl("https://www.roblox.com/"));
    EXPECT_TRUE(IsBrowserUrl("http://example.invalid/"));
    EXPECT_FALSE(IsBrowserUrl("HTTPS://www.roblox.com/"));
    EXPECT_FALSE(IsBrowserUrl("file:///etc/passwd"));
    EXPECT_FALSE(IsBrowserUrl("roblox-player:1"));
    EXPECT_FALSE(IsBrowserUrl("https://a\nb"));
    Calls calls;
    BrowserLauncher launcher(transport(calls, PortalReply::kOpened));
    EXPECT_FALSE(launcher.Open("javascript:alert(1)"));
    EXPECT_TRUE(launcher.WaitUntilIdle(1s));
    EXPECT_EQ(calls.portal, 0);
}

TEST(BrowserTest, OpenDoesNotWaitForThePortal) {
    Calls calls;
    BrowserLauncher launcher(transport(calls, PortalReply::kOpened, 300ms));
    const auto started = std::chrono::steady_clock::now();
    EXPECT_TRUE(launcher.Open("https://www.roblox.com/"));
    EXPECT_LT(std::chrono::steady_clock::now() - started, 100ms);
    EXPECT_TRUE(launcher.WaitUntilIdle(5s));
    EXPECT_EQ(calls.portal, 1);
    EXPECT_EQ(calls.fallback, 0);
}

TEST(BrowserTest, FallsBackOnlyWhenThePortalFails) {
    Calls failed;
    {
        BrowserLauncher launcher(transport(failed, PortalReply::kFailed));
        EXPECT_TRUE(launcher.Open("https://www.roblox.com/"));
        EXPECT_TRUE(launcher.WaitUntilIdle(5s));
    }
    EXPECT_EQ(failed.fallback, 1);
    EXPECT_EQ(failed.logged, 0);
    Calls silent;
    {
        BrowserLauncher launcher(transport(silent, PortalReply::kNoAnswer));
        EXPECT_TRUE(launcher.Open("https://www.roblox.com/"));
        EXPECT_TRUE(launcher.WaitUntilIdle(5s));
    }
    EXPECT_EQ(silent.portal, 1);
    EXPECT_EQ(silent.fallback, 0);
    EXPECT_EQ(silent.logged, 1);
}

TEST(BrowserTest, OpensQueueInOrderOnOneWorker) {
    Calls calls;
    BrowserLauncher launcher(transport(calls, PortalReply::kOpened, 20ms));
    for (int i = 0; i < 5; ++i) EXPECT_TRUE(launcher.Open("https://www.roblox.com/" + std::to_string(i)));
    EXPECT_TRUE(launcher.WaitUntilIdle(5s));
    EXPECT_EQ(calls.portal, 5);
}

}
}
