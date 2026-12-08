// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/diagnostics/session_log.h"

#include <poll.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <gtest/gtest.h>

#include <chrono>
#include <regex>
#include <thread>

#include "nightcap/diagnostics/support_bundle.h"
#include "nightcap/runtime/text_file.h"
#include "support/environment.h"
#include "support/scratch.h"

extern char** environ;

namespace nightcap::diagnostics {
namespace {

namespace fs = std::filesystem;
using namespace std::chrono_literals;
using nightcap::test_support::MapEnvironment;
using nightcap::test_support::ReadFile;
using nightcap::test_support::ScratchDir;
using nightcap::test_support::WriteFile;

mode_t mode_of(const fs::path& path) {
    struct stat info{};
    EXPECT_EQ(::lstat(path.c_str(), &info), 0);
    return info.st_mode & 07777;
}

void say(std::string_view text) { ASSERT_TRUE(runtime::WriteAll(STDOUT_FILENO, text)); }

class SessionLogTest : public ::testing::Test {
protected:
    SessionLogTest()
        : environment_(
              {{"HOME", dir_.path().string()},
               {"XDG_STATE_HOME", (dir_.path() / "state").string()},
               {"XDG_CONFIG_HOME", (dir_.path() / "config").string()}}),
          paths_(runtime::Paths::FromEnvironment(environment_)) {}

    SessionLog Start(std::chrono::system_clock::time_point when = std::chrono::system_clock::now(),
                     std::uint64_t cap = kSessionLogByteCap) {
        return SessionLog::Start(environment_, paths_, SessionLogOptions{NIGHTCAP_DIAGNOSTICS_HELPER, when, cap});
    }

    fs::path sessions() const { return paths_.logs_root() / "sessions"; }

    ScratchDir dir_;
    MapEnvironment environment_;
    runtime::Paths paths_;
};

TEST_F(SessionLogTest, DisabledTouchesNothing) {
    environment_.Set("NIGHTCAP_DISABLE_SESSION_LOG", "1");
    const SessionLog log = Start();
    EXPECT_FALSE(log.active());
    EXPECT_FALSE(log.attempted());
    EXPECT_FALSE(fs::exists(paths_.logs_root()));
}

TEST_F(SessionLogTest, TeesIntoAPrivateRedactedFile) {
    SessionLog log = Start();
    ASSERT_TRUE(log) << log.error();
    say(log.Header(environment_, paths_, "metal"));
    say("openURLs:roblox-player:1+gameinfo:SECRET+launchmode:play\n");
    say("tail without newline");
    log.Stop();
    EXPECT_TRUE(std::regex_match(log.path().filename().string(), std::regex(R"(\d{4}-\d\d-\d\d_\d\d-\d\d-\d\d\.log)")));
    EXPECT_EQ(mode_of(log.path()), 0600u);
    EXPECT_EQ(mode_of(paths_.logs_root()), 0700u);
    EXPECT_EQ(mode_of(sessions()), 0700u);
    EXPECT_EQ(fs::canonical(log.latest_path()), fs::canonical(log.path()));
    const std::string text = ReadFile(log.path());
    EXPECT_EQ(text.rfind("[nightcap] version=", 0), 0u);
    for (const char* part :
         {" commit=", " target=", "[nightcap] cpu=\"", " ram=", " gpu=\"", " gpu_driver=\"",
          "[nightcap] log=~/state/nightcap/logs/sessions/", " graphics=metal", " display=none",
          " config=~/config/nightcap/config.yaml", "openURLs:roblox-player:[redacted]\n", "tail without newline"}) {
        EXPECT_NE(text.find(part), std::string::npos) << part;
    }
    EXPECT_EQ(text.find("SECRET"), std::string::npos);
    EXPECT_TRUE(std::regex_search(text, std::regex(R"(started=\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d[+-]\d\d:\d\d )")));
}

TEST_F(SessionLogTest, HeaderNamesThePackageAndDisplay) {
    environment_.Set("FLATPAK_ID", "io.github.CoderDayton.nightcap-mac");
    environment_.Set("WAYLAND_DISPLAY", "wayland-0");
    const std::string header = SessionLog().Header(environment_, paths_, "");
    EXPECT_NE(header.find(" package=flatpak "), std::string::npos);
    EXPECT_NE(header.find(" display=wayland "), std::string::npos);
    EXPECT_NE(header.find(" graphics=unknown\n"), std::string::npos);
    EXPECT_NE(header.find("[nightcap] log=unknown\n"), std::string::npos);
}

TEST_F(SessionLogTest, SameSecondGetsASuffix) {
    const auto when = std::chrono::system_clock::now();
    fs::path first;
    {
        const SessionLog log = Start(when);
        ASSERT_TRUE(log) << log.error();
        first = log.path();
    }
    const SessionLog second = Start(when);
    ASSERT_TRUE(second) << second.error();
    EXPECT_EQ(second.path().stem().string(), first.stem().string() + "-2");
    EXPECT_EQ(fs::canonical(second.latest_path()), fs::canonical(second.path()));
}

TEST_F(SessionLogTest, KeepsTheNewestTwenty) {
    fs::create_directories(sessions());
    const auto old = fs::file_time_type::clock::now() - std::chrono::hours(48);
    for (int i = 0; i < 25; ++i) {
        const fs::path file = sessions() / ("2020-01-01_00-00-" + std::to_string(10 + i) + ".log");
        WriteFile(file, "old");
        fs::last_write_time(file, old + std::chrono::minutes(i));
    }
    WriteFile(sessions() / "notes.txt", "kept");
    const SessionLog log = Start();
    ASSERT_TRUE(log) << log.error();
    std::size_t logs = 0;
    for (const auto& entry : fs::directory_iterator(sessions())) logs += entry.path().extension() == ".log";
    EXPECT_EQ(logs, kSessionLogsKept);
    EXPECT_TRUE(fs::exists(log.path()));
    EXPECT_TRUE(fs::exists(sessions() / "2020-01-01_00-00-34.log"));
    EXPECT_TRUE(fs::exists(sessions() / "2020-01-01_00-00-16.log"));
    EXPECT_FALSE(fs::exists(sessions() / "2020-01-01_00-00-15.log"));
    EXPECT_TRUE(fs::exists(sessions() / "notes.txt"));
}

TEST_F(SessionLogTest, CapsOneLog) {
    SessionLog log = Start(std::chrono::system_clock::now(), 4096);
    ASSERT_TRUE(log) << log.error();
    for (int i = 0; i < 400; ++i) say("a fairly chatty client line number " + std::to_string(i) + "\n");
    log.Stop();
    const std::string text = ReadFile(log.path());
    EXPECT_LE(text.size(), 4096 + kLogTruncatedLine.size());
    EXPECT_TRUE(text.ends_with(kLogTruncatedLine));
}

TEST_F(SessionLogTest, WriterHoldsNoInheritedDescriptor) {
    int ends[2];
    ASSERT_EQ(::pipe(ends), 0);
    SessionLog log = Start();
    ASSERT_TRUE(log) << log.error();
    ::close(ends[1]);
    pollfd entry{ends[0], POLLIN, 0};
    ASSERT_EQ(::poll(&entry, 1, 2000), 1);
    char byte;
    EXPECT_EQ(::read(ends[0], &byte, 1), 0);
    ::close(ends[0]);
}

TEST_F(SessionLogTest, MissingWriterIsAnError) {
    const SessionLog log =
        SessionLog::Start(environment_, paths_, SessionLogOptions{dir_.path() / "absent-writer", {}, 0});
    EXPECT_FALSE(log);
    EXPECT_TRUE(log.attempted());
    EXPECT_EQ(log.error().rfind("cannot start session log writer: ", 0), 0u) << log.error();
    EXPECT_TRUE(fs::is_empty(sessions()));
    EXPECT_TRUE(runtime::WriteAll(STDOUT_FILENO, ""));
}

TEST_F(SessionLogTest, AChildHoldingThePipesDoesNotStallShutdown) {
    SessionLog log = Start();
    ASSERT_TRUE(log) << log.error();
    const pid_t child = ::fork();
    if (child == 0) {
        ::sleep(10);
        ::_exit(0);
    }
    const auto started = std::chrono::steady_clock::now();
    log.Stop();
    EXPECT_LT(std::chrono::steady_clock::now() - started, 3s);
    ::kill(child, SIGKILL);
    ::waitpid(child, nullptr, 0);
}

TEST_F(SessionLogTest, TheSupportWatcherDoesNotHoldThePipes) {
    SessionLog log = Start();
    ASSERT_TRUE(log) << log.error();
    std::vector<std::string> environment = {
        "HOME=" + dir_.path().string(), "XDG_STATE_HOME=" + (dir_.path() / "state").string()};
    Result<SupportWatch> watch =
        SupportWatch::Start({NIGHTCAP_DIAGNOSTICS_HELPER, environment, log.path(), log.terminal_stderr()});
    ASSERT_TRUE(watch) << watch.error().message;
    const auto started = std::chrono::steady_clock::now();
    log.Stop();
    EXPECT_LT(std::chrono::steady_clock::now() - started, 500ms);
}

TEST_F(SessionLogTest, CopyLogReadsTheNewestSessionTail) {
    const Result<std::string> none = ReadLatestSessionLog(paths_.logs_root());
    ASSERT_FALSE(none);
    EXPECT_EQ(none.error().message, "No log yet. Start Nightcap once, then copy it.");
    {
        SessionLog log = Start(std::chrono::system_clock::now() - 10s);
        ASSERT_TRUE(log) << log.error();
        say("first session\n");
    }
    SessionLog log = Start();
    ASSERT_TRUE(log) << log.error();
    say(std::string(3000, 'x') + "\nsecond session\n");
    log.Stop();
    const Result<std::string> latest = ReadLatestSessionLog(paths_.logs_root());
    ASSERT_TRUE(latest) << latest.error().message;
    EXPECT_NE(latest->find("second session"), std::string::npos);
    EXPECT_EQ(latest->find("first session"), std::string::npos);
    const Result<std::string> tail = ReadLatestSessionLog(paths_.logs_root(), 1000);
    ASSERT_TRUE(tail);
    EXPECT_EQ(tail->size(), 1000u);
    EXPECT_TRUE(tail->ends_with("second session\n"));
}

TEST_F(SessionLogTest, CopyLogStartsOnACharacterBoundary) {
    SessionLog log = Start();
    ASSERT_TRUE(log) << log.error();
    std::string accents;
    for (int i = 0; i < 600; ++i) accents += "\xc3\xa9";
    say(accents + "\nend\n");
    log.Stop();
    const Result<std::string> tail = ReadLatestSessionLog(paths_.logs_root(), 1000);
    ASSERT_TRUE(tail) << tail.error().message;
    ASSERT_FALSE(tail->empty());
    EXPECT_NE(static_cast<unsigned char>(tail->front()) & 0xc0, 0x80);
    EXPECT_EQ(tail->size(), 999u);
    EXPECT_TRUE(tail->ends_with("\nend\n"));
}

}
}
