// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <gtest/gtest.h>

#include <chrono>
#include <cstdlib>
#include <functional>
#include <string>

#include "instance/fixtures.h"
#include "nightcap/webview/host.h"

namespace nightcap::webview {
namespace {

using Clock = std::chrono::steady_clock;
using instance::testing::ScopedVariable;

int closed_local_port() {
    const int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t size = sizeof address;
    ::bind(fd, reinterpret_cast<sockaddr*>(&address), sizeof address);
    ::getsockname(fd, reinterpret_cast<sockaddr*>(&address), &size);
    ::close(fd);
    return ntohs(address.sin_port);
}

class WebViewHelperTest : public ::testing::Test {
protected:
    void SetUp() override {
        const char* gate = std::getenv("NIGHTCAP_WEBVIEW_TEST");
        if (gate == nullptr || std::string(gate) != "1")
            GTEST_SKIP() << "set NIGHTCAP_WEBVIEW_TEST=1 to run the real helper";
        if (std::getenv("DISPLAY") == nullptr && std::getenv("WAYLAND_DISPLAY") == nullptr)
            GTEST_SKIP() << "no display";
        if (std::getenv("XDG_DATA_HOME") == nullptr || std::getenv("XDG_CACHE_HOME") == nullptr) {
            GTEST_SKIP() << "set throwaway XDG_DATA_HOME and XDG_CACHE_HOME";
        }
    }

    bool wait_for(Helper& helper, const std::function<bool(const Event&)>& wanted,
                  std::chrono::seconds limit = std::chrono::seconds(30)) {
        const auto deadline = Clock::now() + limit;
        while (Clock::now() < deadline && helper.running()) {
            pollfd entry{helper.wake_fd(), POLLIN, 0};
            ::poll(&entry, 1, 200);
            for (Event& event : helper.drain()) {
                const bool match = wanted(event);
                events_.push_back(std::move(event));
                if (match) return true;
            }
        }
        return false;
    }

    std::vector<Event> events_;
};

TEST_F(WebViewHelperTest, TheRealHelperLoadsLocalContentSyncsTheSignInAndClosesCleanly) {
    const ScopedVariable host("NIGHTCAP_HTTP_PROXY_HOST", "127.0.0.1");
    const ScopedVariable port("NIGHTCAP_HTTP_PROXY_PORT", std::to_string(closed_local_port()));
    const ScopedVariable scheme("NIGHTCAP_HTTP_PROXY_SCHEME", "http");
    const ScopedVariable helper_path("NIGHTCAP_WEBVIEW_HELPER", std::string(NIGHTCAP_WEBVIEW_HELPER_BINARY));
    auto launched =
        launch(NIGHTCAP_WEBVIEW_HELPER_BINARY, {"https://www.roblox.com/nightcap-helper-test", SignIn::kRetain});
    ASSERT_TRUE(launched) << launched.error().message;
    Helper& helper = **launched;
    ASSERT_TRUE(wait_for(helper, [](const Event& e) { return e.kind == EventKind::kReady; })) << "the window came up";
    ASSERT_TRUE(wait_for(helper, [](const Event& e) {
        return e.kind == EventKind::kNavigationState && e.state.stage == NavigationStage::kFailedProvisional;
    })) << "the first load ran once and failed at the closed local proxy";
    ASSERT_TRUE(wait_for(helper, [](const Event& e) {
        return e.kind == EventKind::kNavigationState && e.state.stage == NavigationStage::kFinished;
    })) << "the error page is shown";

    ASSERT_TRUE(helper.send(Control::evaluate("location.href = 'about:blank';")));
    ASSERT_TRUE(wait_for(helper, [](const Event& e) {
        return e.kind == EventKind::kNavigationState && e.state.stage == NavigationStage::kFinished &&
               e.state.url == "about:blank";
    })) << "local content loads";

    ASSERT_TRUE(helper.send(Control::sign_in_set("NIGHTCAPTESTTOKEN")));
    ASSERT_TRUE(wait_for(helper, [](const Event& e) {
        return e.kind == EventKind::kSignIn && e.text == "NIGHTCAPTESTTOKEN";
    })) << "the installed sign-in is captured back";
    ASSERT_TRUE(helper.send(Control::of(ControlOp::kSignInClear)));
    ASSERT_TRUE(wait_for(helper, [](const Event& e) { return e.kind == EventKind::kSignedOut; }))
        << "the clear is reported once";

    const Clock::time_point before = Clock::now();
    ASSERT_TRUE(helper.send(Control::of(ControlOp::kClose)));
    EXPECT_FALSE(wait_for(helper, [](const Event&) { return false; }, std::chrono::seconds(10)));
    EXPECT_FALSE(helper.running());
    EXPECT_LT(Clock::now() - before, std::chrono::milliseconds(1900)) << "the helper left on its own, not by SIGTERM";
    std::size_t signed_out = 0;
    for (const Event& event : events_) signed_out += event.kind == EventKind::kSignedOut;
    EXPECT_EQ(signed_out, 1u);
}

}
}
