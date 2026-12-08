// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/webview/host.h"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <unistd.h>

#include <gtest/gtest.h>

#include <chrono>
#include <map>
#include <string>

#include "instance/fixtures.h"
#include "support/environment.h"

namespace nightcap::webview {
namespace {

using instance::testing::ScopedVariable;
using instance::testing::slurp;
using instance::testing::TempDir;
using instance::testing::wait_for_file;
using Clock = std::chrono::steady_clock;

const std::filesystem::path kFake = NIGHTCAP_WEBVIEW_FAKE_HELPER;
const Cookie kTheme{"RBXThemeOverride", "dark", ".roblox.com", "/", false, -1};

using nightcap::test_support::MapEnvironment;

class HostTest : public ::testing::Test {
protected:
    std::unique_ptr<Helper> start(const char* mode,
                                  HelperStart request = {"https://www.roblox.com/home", SignIn::kRetain}) {
        const ScopedVariable out("FAKE_OUT", dir_.path().string());
        const ScopedVariable fake_mode("FAKE_MODE", std::string(mode));
        auto launched = launch(kFake, std::move(request));
        EXPECT_TRUE(launched) << (launched ? "" : launched.error().message);
        return launched ? std::move(*launched) : nullptr;
    }

    std::vector<Event> run_until_stopped(Helper& helper, std::chrono::milliseconds limit = std::chrono::seconds(8)) {
        std::vector<Event> events;
        const auto deadline = Clock::now() + limit;
        while (helper.running() && Clock::now() < deadline) {
            pollfd entry{helper.wake_fd(), POLLIN, 0};
            ::poll(&entry, 1, 200);
            for (Event& event : helper.drain()) events.push_back(std::move(event));
        }
        return events;
    }

    std::string report() { return wait_for_file(dir_.path() / "report"); }

    static pid_t pid_in(const std::string& report) {
        const std::size_t at = report.find("pid=");
        return at == std::string::npos ? -1 : static_cast<pid_t>(std::stol(report.substr(at + 4)));
    }

    static bool gone(pid_t pid) { return pid > 0 && ::kill(pid, 0) != 0 && errno == ESRCH; }

    TempDir dir_;
};

TEST_F(HostTest, SendsTheStartRequestWithACleanProcessState) {
    const int leaked = ::open("/dev/null", O_RDONLY);
    ASSERT_GE(leaked, 0);
    sigset_t term, old;
    sigemptyset(&term);
    sigaddset(&term, SIGTERM);
    ::pthread_sigmask(SIG_BLOCK, &term, &old);
    struct sigaction ignore{}, previous{};
    ignore.sa_handler = SIG_IGN;
    ::sigaction(SIGINT, &ignore, &previous);
    const ScopedVariable overrides("NIGHTCAP_CLIENT_SETTINGS_OVERRIDES_JSON", std::string(1 << 20, 'x'));
    const ScopedVariable extra("NIGHTCAP_CLIENT_SETTINGS_OVERRIDES_JSON_EXTRA", "1");
    const HelperStart request{"www:home?x=1", SignIn::kSet, "TOKEN", {kTheme}, true};
    auto helper = start("report", request);
    ::sigaction(SIGINT, &previous, nullptr);
    ::pthread_sigmask(SIG_SETMASK, &old, nullptr);
    ::close(leaked);
    ASSERT_TRUE(helper);
    const std::string text = report();
    HelperStart normalized = request;
    normalized.url = "https://www.roblox.com/home?x=1";
    EXPECT_EQ(slurp(dir_.path() / "request"), encode_start(normalized).value());
    EXPECT_NE(text.find("argc=1\n"), std::string::npos) << text;
    EXPECT_NE(text.find("fds=0,1,2,198,\n"), std::string::npos) << text;
    EXPECT_NE(text.find("term_default=1\n"), std::string::npos) << text;
    EXPECT_NE(text.find("SigBlk:\t0000000000000000\n"), std::string::npos) << text;
    // glibc keeps signals 32 and 33 for itself: no spawn can reset them, and some containers start with them ignored.
    const std::size_t ignored = text.find("SigIgn:\t");
    ASSERT_NE(ignored, std::string::npos) << text;
    EXPECT_EQ(std::stoull(text.substr(ignored + 8, 16), nullptr, 16) & ~0x180000000ull, 0u) << text;
    EXPECT_NE(text.find("overrides=0\nextra=yes\n"), std::string::npos) << text;
    EXPECT_TRUE(helper->running());
    const Clock::time_point before = Clock::now();
    helper->close();
    helper->close();
    EXPECT_LT(Clock::now() - before, std::chrono::milliseconds(500)) << "close does not wait";
    run_until_stopped(*helper);
    EXPECT_FALSE(helper->running());
    EXPECT_TRUE(gone(pid_in(text))) << "the helper was reaped";
    EXPECT_FALSE(helper->send(Control::of(ControlOp::kGoBack))) << "nothing is sent after exit";
}

TEST_F(HostTest, RejectsBadUrlsAndHelpersBeforeSpawning) {
    const auto bad_url = launch(kFake, {"https://example.org/login"});
    ASSERT_FALSE(bad_url);
    EXPECT_NE(bad_url.error().message.find("roblox.com"), std::string::npos);
    EXPECT_FALSE(std::filesystem::exists(dir_.path() / "report"));
    for (const std::filesystem::path& helper :
         {std::filesystem::path("/nonexistent/helper"), std::filesystem::path("relative"), dir_.path()}) {
        const auto launched = launch(helper, {"https://www.roblox.com/"});
        ASSERT_FALSE(launched) << helper;
        EXPECT_NE(launched.error().message.find("executable regular file"), std::string::npos);
    }
}

TEST_F(HostTest, FindsASymlinkedInstall) {
    std::filesystem::create_directories(dir_.path() / "bin");
    std::filesystem::create_symlink(kFake, dir_.path() / "bin" / "nightcap_webview_helper");
    const MapEnvironment environment({{"NIGHTCAP_PROJECT_ROOT", dir_.path().string()}});
    const auto found = find_helper(environment);
    ASSERT_TRUE(found);
    EXPECT_EQ(*found, std::filesystem::canonical(kFake));
    const ScopedVariable out("FAKE_OUT", dir_.path().string());
    auto helper = launch(dir_.path() / "bin" / "nightcap_webview_helper", {"https://www.roblox.com/"});
    ASSERT_TRUE(helper) << "a symlinked helper is launched";
    report();
    (*helper)->close();
    run_until_stopped(**helper);
}

std::vector<Control> received_controls(const std::string& bytes) {
    std::vector<Control> controls;
    std::size_t at = 0;
    while (at < bytes.size()) {
        const std::size_t newline = bytes.find('\n', at);
        const std::size_t size = std::stoul(bytes.substr(at, newline - at));
        auto control = decode_control(std::string_view(bytes).substr(newline + 1, size));
        EXPECT_TRUE(control);
        if (control) controls.push_back(std::move(*control));
        at = newline + 1 + size;
    }
    return controls;
}

Control large_cookie(int index) {
    Cookie cookie = kTheme;
    cookie.value = std::to_string(index) + "-" + std::string(16000, 'v');
    return Control::set_cookie(cookie);
}

TEST_F(HostTest, ABurstOf64ControlsArrivesIntactAndInOrder) {
    auto helper = start("burst");
    ASSERT_TRUE(helper);
    report();
    for (int i = 0; i < 64; ++i) ASSERT_TRUE(helper->send(large_cookie(i))) << i;
    ASSERT_TRUE(helper->send(Control::of(ControlOp::kClose)));
    instance::testing::put(dir_.path() / "go", "");
    run_until_stopped(*helper);
    const std::vector<Control> controls = received_controls(slurp(dir_.path() / "controls"));
    ASSERT_EQ(controls.size(), 65u);
    for (int i = 0; i < 64; ++i) EXPECT_EQ(controls[static_cast<std::size_t>(i)], large_cookie(i)) << i;
    EXPECT_EQ(controls.back().op, ControlOp::kClose);
}

TEST_F(HostTest, AFullQueueRefusesInsteadOfDroppingSilently) {
    auto helper = start("burst");
    ASSERT_TRUE(helper);
    report();
    int accepted = 0;
    while (accepted < 1000 && helper->send(large_cookie(accepted))) ++accepted;
    EXPECT_GE(accepted, 64);
    EXPECT_LT(accepted, 1000) << "the queue is bounded";
    EXPECT_FALSE(helper->send(large_cookie(accepted)));
    instance::testing::put(dir_.path() / "go", "");
    const auto deadline = Clock::now() + std::chrono::seconds(5);
    bool closed = false;
    while (!closed && Clock::now() < deadline) {
        pollfd entry{helper->wake_fd(), POLLIN, 0};
        ::poll(&entry, 1, 200);
        helper->drain();
        closed = helper->send(Control::of(ControlOp::kClose));
    }
    ASSERT_TRUE(closed);
    run_until_stopped(*helper);
    const std::vector<Control> controls = received_controls(slurp(dir_.path() / "controls"));
    ASSERT_EQ(controls.size(), static_cast<std::size_t>(accepted) + 1);
    for (int i = 0; i < accepted; ++i) EXPECT_EQ(controls[static_cast<std::size_t>(i)], large_cookie(i)) << i;
}

TEST_F(HostTest, EventsQueuedJustBeforeExitAreAllDrained) {
    auto helper = start("events");
    ASSERT_TRUE(helper);
    std::vector<Event> events;
    const auto deadline = Clock::now() + std::chrono::seconds(8);
    while (Clock::now() < deadline) {
        const bool was_running = helper->running();
        pollfd entry{helper->wake_fd(), POLLIN, 0};
        ::poll(&entry, 1, 200);
        for (Event& event : helper->drain()) events.push_back(std::move(event));
        if (!helper->running()) {
            EXPECT_TRUE(was_running);
            break;
        }
        EXPECT_TRUE(events.size() <= 42u);
    }
    EXPECT_FALSE(helper->running());
    ASSERT_EQ(events.size(), 42u) << "running() turns false only after every event";
    EXPECT_EQ(events.front().kind, EventKind::kReady);
    for (std::size_t i = 1; i <= 40; ++i) EXPECT_EQ(events[i].text, "command " + std::to_string(i - 1));
    EXPECT_EQ(events.back(), (Event{.kind = EventKind::kSignIn, .text = "LAST"}));
    EXPECT_TRUE(gone(pid_in(report())));
    EXPECT_TRUE(helper->drain().empty());
}

TEST_F(HostTest, CloseEscalatesAgainstAHelperThatIgnoresSigterm) {
    auto helper = start("ignore_term");
    ASSERT_TRUE(helper);
    const std::string text = report();
    const Clock::time_point before = Clock::now();
    helper->close();
    EXPECT_LT(Clock::now() - before, std::chrono::milliseconds(500));
    run_until_stopped(*helper, std::chrono::seconds(10));
    const auto took = Clock::now() - before;
    EXPECT_FALSE(helper->running());
    EXPECT_LT(took, std::chrono::seconds(5));
    EXPECT_GT(took, std::chrono::seconds(3)) << "the helper had 2 s for the close and 2 s for SIGTERM";
    EXPECT_TRUE(gone(pid_in(text)));
    helper->close();
}

TEST_F(HostTest, DestroyingAHelperClosesIt) {
    std::string text;
    {
        auto helper = start("report");
        ASSERT_TRUE(helper);
        text = report();
    }
    const auto deadline = Clock::now() + std::chrono::seconds(5);
    while (!gone(pid_in(text)) && Clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    EXPECT_TRUE(gone(pid_in(text)));
}

}
}
