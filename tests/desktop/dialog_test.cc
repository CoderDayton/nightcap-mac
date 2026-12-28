// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/desktop/dialog.h"

#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <stop_token>
#include <thread>

#include "nightcap/runtime/paths.h"
#include "support/environment.h"
#include "support/scratch.h"

namespace nightcap::desktop {
namespace {

namespace fs = std::filesystem;
using namespace std::chrono_literals;
using nightcap::test_support::MapEnvironment;
using nightcap::test_support::ReadFile;
using nightcap::test_support::ScratchDir;
using nightcap::test_support::WriteFile;

constexpr std::string_view kFakeHelper = R"(#!/usr/bin/env python3
import os, select, sys, time
log = open(os.environ["NIGHTCAP_TEST_DIALOG_LOG"], "a")
one_shot = sys.argv[1] in ("--message", "--warning")
if one_shot:
    time.sleep(float(os.environ.get("NIGHTCAP_TEST_DIALOG_SLEEP", "0")))
while True:
    packet = os.read(0, 8192)
    if not packet:
        log.write("EOF\n")
        break
    if not one_shot:
        log.write(packet.decode() + "\n")
    elif packet[:1] == b"M":
        log.write(sys.argv[1] + ":" + packet[1:].decode() + "\n")
    elif packet[:1] == b"L":
        log.write("log:" + packet[1:].decode() + "\n")
    log.flush()
    if packet[:1] == b"C" and "NIGHTCAP_TEST_DIALOG_COLOR" in os.environ:
        reply = os.environ["NIGHTCAP_TEST_DIALOG_COLOR"]
        if reply:
            os.write(0, b"C" + reply.encode())
        break
    if packet[:1] == b"K":
        for path in os.environ.get("NIGHTCAP_TEST_DIALOG_FILES", "").split("|"):
            if path:
                os.write(0, b"O" + path.encode())
        break
    if packet[:1] in (b"S", b"F"):
        if sys.argv[1] == "--alert":
            ready = select.select([0], [], [], 0.2)[0]
            log.write("parent gone\n" if ready else "parent waits\n")
            log.flush()
        break
sys.exit(int(os.environ.get("NIGHTCAP_TEST_DIALOG_EXIT", "0")))
)";

class DialogTest : public ::testing::Test {
protected:
    void SetUp() override {
        WriteFile(helper(), kFakeHelper);
        fs::permissions(helper(), fs::perms(0700));
        ::setenv("NIGHTCAP_TEST_DIALOG_LOG", log().c_str(), 1);
        ::unsetenv("NIGHTCAP_TEST_DIALOG_SLEEP");
        environment_ = MapEnvironment(
            {{"DISPLAY", ":0"},
             {"HOME", dir_.path().string()},
             {"XDG_STATE_HOME", (dir_.path() / "state").string()},
             {std::string(kFailureDialogHelperVariable), helper().string()}});
    }
    void TearDown() override {
        ::unsetenv("NIGHTCAP_TEST_DIALOG_LOG");
        ::unsetenv("NIGHTCAP_TEST_DIALOG_EXIT");
        ::unsetenv("NIGHTCAP_TEST_DIALOG_COLOR");
        ::unsetenv("NIGHTCAP_TEST_DIALOG_FILES");
    }

    fs::path helper() const { return dir_.path() / "fake_dialog"; }
    fs::path log() const { return dir_.path() / "dialog.log"; }

    ScratchDir dir_;
    MapEnvironment environment_;
};

TEST(DialogPolicyTest, NeedsADisplayAndNoSwitchOff) {
    EXPECT_TRUE(DialogsEnabled(MapEnvironment({{"DISPLAY", ":0"}})));
    EXPECT_TRUE(DialogsEnabled(MapEnvironment({{"WAYLAND_DISPLAY", "wayland-0"}, {"NIGHTCAP_HEADLESS", "0"}})));
    EXPECT_FALSE(DialogsEnabled(MapEnvironment({{"DISPLAY", ""}})));
    for (const char* name : {"NIGHTCAP_DISABLE_FAILURE_DIALOG", "NIGHTCAP_ISOLATED_CANARY", "NIGHTCAP_HEADLESS"}) {
        EXPECT_FALSE(DialogsEnabled(MapEnvironment({{"DISPLAY", ":0"}, {name, "1"}}))) << name;
    }
}

TEST(DialogPolicyTest, TextIsCutAtACodePoint) {
    std::string text(kDialogTextBytes - 1, 'a');
    text += "\xc3\xa9tail";
    EXPECT_EQ(DialogText(text).size(), kDialogTextBytes - 1);
    EXPECT_EQ(DialogText("short"), "short");
}

TEST_F(DialogTest, OneShotDialogsPassTheMessage) {
    EXPECT_TRUE(ShowFailureDialog(environment_, "Already running."));
    const std::optional<DialogHelper> helper = DialogHelper::Find(environment_);
    ASSERT_TRUE(helper);
    EXPECT_TRUE(helper->Show(DialogKind::kWarning, "Sign in again."));
    EXPECT_EQ(ReadFile(log()), "--message:Already running.\n--warning:Sign in again.\n");
}

TEST_F(DialogTest, MessagesStayOutOfTheArguments) {
    const fs::path logs = runtime::Paths::FromEnvironment(environment_).logs_root();
    fs::create_directories(logs);
    EXPECT_TRUE(ShowFailureDialog(environment_, "Private detail."));
    EXPECT_EQ(ReadFile(log()), "--message:Private detail.\nlog:" + logs.string() + "\n");
}

TEST_F(DialogTest, DisabledOrMissingHelperShowsNothing) {
    environment_.Set("NIGHTCAP_ISOLATED_CANARY", "1");
    EXPECT_FALSE(ShowFailureDialog(environment_, "x"));
    EXPECT_FALSE(DialogHelper::Find(environment_));
    EXPECT_FALSE(DialogHelper::Find(MapEnvironment(
        {{"DISPLAY", ":0"}, {std::string(kFailureDialogHelperVariable), (dir_.path() / "absent").string()}})));
    EXPECT_FALSE(fs::exists(log()));
}

TEST_F(DialogTest, MonitorSendsPacketsAndFinishes) {
    const std::optional<DialogHelper> helper = DialogHelper::Find(environment_);
    ASSERT_TRUE(helper);
    {
        std::optional<DialogMonitor> monitor = helper->StartMonitor("--progress-monitor");
        ASSERT_TRUE(monitor);
        EXPECT_GE(monitor->channel(), 3);
        EXPECT_TRUE(monitor->Send('M', "Updating Roblox"));
        EXPECT_TRUE(monitor->SendPercent(147));
    }
    EXPECT_EQ(ReadFile(log()), "MUpdating Roblox\n%100\nS\n");
    {
        std::optional<DialogMonitor> monitor = helper->StartMonitor("--progress-monitor");
        ASSERT_TRUE(monitor);
        monitor->Finish('F');
        EXPECT_FALSE(monitor->Send('M', "late"));
    }
    EXPECT_EQ(ReadFile(log()), "MUpdating Roblox\n%100\nS\nF\n");
}

TEST_F(DialogTest, AlertsSendTheirPartsAndReadTheButtonFromTheExit) {
    const std::optional<DialogHelper> helper = DialogHelper::Find(environment_);
    ASSERT_TRUE(helper);
    ::setenv("NIGHTCAP_TEST_DIALOG_EXIT", std::to_string(kAlertExitFirstButton + 1).c_str(), 1);
    EXPECT_EQ(helper->Ask("Roblox", "Leave Roblox?", {"Continue", "Cancel"}), std::optional<std::size_t>(1));
    EXPECT_EQ(ReadFile(log()), "HRoblox\nMLeave Roblox?\nBContinue\nBCancel\nF\nparent waits\n")
        << "the channel stays open while the alert is up, so the helper sees the game go";
    ::setenv("NIGHTCAP_TEST_DIALOG_EXIT", std::to_string(kAlertExitFirstButton + 1).c_str(), 1);
    EXPECT_FALSE(helper->Ask("Roblox", "x", {"OK"})) << "a button that was not offered";
    ::setenv("NIGHTCAP_TEST_DIALOG_EXIT", "1", 1);
    EXPECT_FALSE(helper->Ask("Roblox", "x", {"OK"}));
}

TEST_F(DialogTest, AColorPickerAnswersCancelsAndStops) {
    const std::optional<DialogHelper> helper = DialogHelper::Find(environment_);
    ASSERT_TRUE(helper);
    std::stop_source stop;
    ::setenv("NIGHTCAP_TEST_DIALOG_COLOR", "#0080ff", 1);
    EXPECT_EQ(helper->PickColor("#ff3300", stop.get_token()), std::optional<std::string>("#0080ff"));
    EXPECT_EQ(ReadFile(log()), "C#ff3300\n");
    ::setenv("NIGHTCAP_TEST_DIALOG_COLOR", "", 1);
    EXPECT_FALSE(helper->PickColor("#ff3300", stop.get_token())) << "cancelled";
    ::unsetenv("NIGHTCAP_TEST_DIALOG_COLOR");
    const std::jthread stopper([&stop] {
        std::this_thread::sleep_for(200ms);
        stop.request_stop();
    });
    EXPECT_FALSE(helper->PickColor("#ff3300", stop.get_token()));
    EXPECT_FALSE(helper->PickColor("#ff3300", stop.get_token())) << "stopped before it started";
}

TEST_F(DialogTest, AFileWindowAnswersEveryPathOrNone) {
    const std::optional<DialogHelper> helper = DialogHelper::Find(environment_);
    ASSERT_TRUE(helper);
    FileQuestion question;
    question.kind = FileQuestion::Kind::kOpenMany;
    question.title = "Import";
    question.location = "/tmp/";
    question.types = {"Places (*.rbxl)", "All files (*)"};
    ::setenv("NIGHTCAP_TEST_DIALOG_FILES", "/tmp/a b.rbxl|/tmp/c.rbxl", 1);
    EXPECT_EQ(helper->PickFiles(question), (std::vector<std::string>{"/tmp/a b.rbxl", "/tmp/c.rbxl"}));
    EXPECT_EQ(ReadFile(log()), "HImport\nO/tmp/\nTPlaces (*.rbxl)\nTAll files (*)\nKmany\n");
    ::setenv("NIGHTCAP_TEST_DIALOG_FILES", "", 1);
    EXPECT_TRUE(helper->PickFiles(question).empty());
    ::unsetenv("NIGHTCAP_TEST_DIALOG_FILES");
}

std::size_t thread_count() {
    std::size_t count = 0;
    for ([[maybe_unused]] const auto& task : fs::directory_iterator("/proc/self/task")) ++count;
    return count;
}

TEST_F(DialogTest, WarningsAreShownOnceWhileOpenWithoutAThreadEach) {
    ::setenv("NIGHTCAP_TEST_DIALOG_SLEEP", "0.2", 1);
    const std::size_t threads = thread_count();
    {
        WarningDialogs warnings(DialogHelper::Find(environment_));
        const auto started = std::chrono::steady_clock::now();
        EXPECT_TRUE(warnings.Show("Signed out."));
        EXPECT_FALSE(warnings.Show("Signed out."));
        EXPECT_TRUE(warnings.Show("Sign in again."));
        for (int i = 0; i < 5; ++i) EXPECT_FALSE(warnings.Show("Sign in again."));
        EXPECT_LT(std::chrono::steady_clock::now() - started, 150ms);
        EXPECT_LE(thread_count(), threads + 1);
        EXPECT_TRUE(warnings.WaitUntilClosed(10s));
        EXPECT_TRUE(warnings.Show("Signed out."));
        EXPECT_TRUE(warnings.WaitUntilClosed(10s));
    }
    const std::string seen = ReadFile(log());
    EXPECT_NE(seen.find("--warning:Signed out.\n"), std::string::npos);
    EXPECT_NE(seen.find("--warning:Sign in again.\n"), std::string::npos);
    EXPECT_EQ(std::count(seen.begin(), seen.end(), '\n'), 3);
    EXPECT_FALSE(WarningDialogs(std::nullopt).Show("x"));
}

}
}
