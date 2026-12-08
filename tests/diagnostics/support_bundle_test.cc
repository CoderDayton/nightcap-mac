// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/diagnostics/support_bundle.h"

#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <gtest/gtest.h>

#include <chrono>
#include <thread>

#include "support/environment.h"
#include "support/scratch.h"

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

class SupportBundleTest : public ::testing::Test {
protected:
    SupportBundleTest()
        : environment_(
              {{"HOME", home().string()},
               {"XDG_STATE_HOME", (dir_.path() / "state").string()},
               {"XDG_DATA_HOME", (dir_.path() / "data").string()},
               {"XDG_CACHE_HOME", (dir_.path() / "cache").string()}}) {}

    fs::path home() const { return dir_.path() / "home"; }
    runtime::Paths paths() const { return runtime::Paths::FromEnvironment(environment_); }
    fs::path root() const { return paths().state_root() / "support"; }
    fs::path log() const { return dir_.path() / "session.log"; }

    std::vector<fs::path> bundles(const fs::path& where) const {
        std::vector<fs::path> found;
        std::error_code error;
        for (fs::directory_iterator it(where, error), end; !error && it != end; it.increment(error)) {
            if (it->path().filename().string().starts_with(kSupportBundlePrefix)) found.push_back(it->path());
        }
        return found;
    }

    fs::path Collect(SupportReason reason, int code) {
        const auto made = CollectFailureSupportBundle(environment_, paths(), {reason, code, log()});
        EXPECT_TRUE(made) << (made ? "" : made.error().message);
        return made && *made ? **made : fs::path();
    }

    ScratchDir dir_;
    MapEnvironment environment_;
};

TEST_F(SupportBundleTest, WritesAPrivateSanitizedBundle) {
    WriteFile(log(),
              "[vulkan] device ready\n[metal] first Roblox frame presented\nnightcap: signal 11\n"
              "  rip 0x1  " +
                  home().string() +
                  "/lib.dylib\n[window] .ROBLOSECURITY=secret-token\n"
                  "audio Private Headset\nnightcap: https://example.invalid/\n[perf] ticket gameinfo:x\n"
                  "private-user said hi\n");
    WriteFile(paths().data_root() / "current.json",
              "// state\n{\"payload_id\": \"version-abc\", \"version_name\": \"0.700.1\","
              " \"macho_uuid\": \"0123456789abcdef0123456789ABCDEF\"}");
    const fs::path bundle = Collect(SupportReason::kExitFailure, 17);
    ASSERT_FALSE(bundle.empty());
    EXPECT_EQ(mode_of(root()), 0700u);
    EXPECT_EQ(mode_of(bundle), 0700u);
    for (const char* name : {"runtime.txt", "payload.txt", "recent.log"}) EXPECT_EQ(mode_of(bundle / name), 0600u);
    const std::string runtime_text = ReadFile(bundle / "runtime.txt");
    EXPECT_EQ(
        runtime_text.rfind("schema=3\nformat=native-directory\ncontext=launch\nreason=exit-failure\nexit_code=17\n", 0),
        0u);
    EXPECT_NE(runtime_text.find("kernel_name="), std::string::npos);
    EXPECT_EQ(
        ReadFile(bundle / "payload.txt"),
        "status=active\npayload_id=version-abc\nversion_name=0.700.1\nmacho_uuid=0123456789abcdef0123456789ABCDEF\n");
    const std::string recent = ReadFile(bundle / "recent.log");
    for (const char* kept :
         {"[vulkan] device ready", "first Roblox frame presented", "nightcap: signal 11", "~/lib.dylib"}) {
        EXPECT_NE(recent.find(kept), std::string::npos) << kept;
    }
    for (const char* gone : {"secret-token", "Private Headset", "example.invalid", "ticket", "private-user"}) {
        EXPECT_EQ(recent.find(gone), std::string::npos) << gone;
    }
}

TEST_F(SupportBundleTest, PayloadIsUnavailableWhenStateIsOddOrHuge) {
    WriteFile(paths().data_root() / "current.json",
              "{\"payload_id\": \"x\", \"version_name\": \"y\", \"macho_uuid\": \"z\"}");
    const fs::path first = Collect(SupportReason::kCrash, 139);
    EXPECT_EQ(ReadFile(first / "payload.txt"), "status=unavailable\n");
    fs::remove_all(first);
    WriteFile(paths().data_root() / "current.json", std::string(2u << 20, ' ') + "{}");
    EXPECT_EQ(ReadFile(Collect(SupportReason::kCrash, 139) / "payload.txt"), "status=unavailable\n");
}

TEST_F(SupportBundleTest, DisabledWritesNothing) {
    environment_.Set("NIGHTCAP_DISABLE_SUPPORT_BUNDLE", "1");
    const auto made = CollectFailureSupportBundle(environment_, paths(), {SupportReason::kCrash, 139, log()});
    ASSERT_TRUE(made);
    EXPECT_FALSE(made->has_value());
    EXPECT_FALSE(fs::exists(root()));
}

TEST_F(SupportBundleTest, RefusesBadRequestsAndRoots) {
    EXPECT_FALSE(CollectFailureSupportBundle(environment_, paths(), {SupportReason::kExitFailure, 256, log()}));
    EXPECT_FALSE(CollectFailureSupportBundle(environment_, paths(), {SupportReason::kExitFailure, -1, log()}));
    environment_.Set("NIGHTCAP_SUPPORT_OUTPUT_ROOT", paths().state_root().string());
    EXPECT_FALSE(CollectFailureSupportBundle(environment_, paths(), {SupportReason::kCrash, 139, log()}));
    environment_.Set("NIGHTCAP_SUPPORT_OUTPUT_ROOT", "relative/root");
    EXPECT_FALSE(CollectFailureSupportBundle(environment_, paths(), {SupportReason::kCrash, 139, log()}));
}

TEST_F(SupportBundleTest, LeavesAUserRootsModeAlone) {
    const fs::path shared = dir_.path() / "shared";
    fs::create_directories(shared);
    fs::permissions(shared, fs::perms(0755));
    environment_.Set("NIGHTCAP_SUPPORT_OUTPUT_ROOT", shared.string());
    const fs::path bundle = Collect(SupportReason::kCrash, 139);
    ASSERT_EQ(bundle.parent_path(), shared);
    EXPECT_EQ(mode_of(shared), 0755u);
    EXPECT_EQ(mode_of(bundle), 0700u);
}

TEST_F(SupportBundleTest, KeepsTheNewestFive) {
    fs::create_directories(root());
    const auto old = fs::file_time_type::clock::now() - std::chrono::hours(1);
    for (int i = 0; i < 7; ++i) {
        const fs::path stale = root() / ("nightcap-support-100" + std::to_string(i) + "-1");
        fs::create_directory(stale);
        fs::last_write_time(stale, old + std::chrono::seconds(i));
    }
    fs::create_directory(root() / "unrelated");
    const fs::path bundle = Collect(SupportReason::kCrash, 139);
    EXPECT_EQ(bundles(root()).size(), kSupportBundlesKept);
    EXPECT_TRUE(fs::exists(bundle));
    EXPECT_TRUE(fs::exists(root() / "nightcap-support-1006-1"));
    EXPECT_FALSE(fs::exists(root() / "nightcap-support-1002-1"));
    EXPECT_TRUE(fs::exists(root() / "unrelated"));
}

std::optional<SupportBundleRequest> records(std::string_view bytes) {
    SupportRecords parsed;
    for (const char byte : bytes) parsed.Feed(std::string_view(&byte, 1));
    return parsed.Request();
}

TEST(SupportRecordsTest, ACrashAnywhereWins) {
    using namespace std::string_view_literals;
    EXPECT_FALSE(records(""));
    EXPECT_FALSE(records("E\0"sv));
    EXPECT_FALSE(records("E"sv));
    const auto crash_then_exit = records(
        "S\x0b"
        "E\0"sv);
    ASSERT_TRUE(crash_then_exit);
    EXPECT_EQ(crash_then_exit->reason, SupportReason::kCrash);
    EXPECT_EQ(crash_then_exit->exit_code, 139);
    const auto exit_then_crash = records("E\0S\x0b"sv);
    ASSERT_TRUE(exit_then_crash);
    EXPECT_EQ(exit_then_crash->exit_code, 139);
    const auto failed = records("E\x03"sv);
    ASSERT_TRUE(failed);
    EXPECT_EQ(failed->reason, SupportReason::kExitFailure);
    EXPECT_EQ(failed->exit_code, 3);
}

TEST(SupportRecordsTest, NotesACrashWhileQuitting) {
    using namespace std::string_view_literals;
    SupportRecords quitting;
    quitting.Feed("Q\0S\x0b"sv);
    EXPECT_TRUE(quitting.quitting());
    EXPECT_TRUE(quitting.Request());
    SupportRecords playing;
    playing.Feed("S\x0b"sv);
    EXPECT_FALSE(playing.quitting());
}

constexpr std::string_view kAttach =
    ".\nNightcap saved a crash report. Attach its files when you report the problem.\n\n";

TEST(CrashDialogMessageTest, NamesTheCrashAndShowsItsFrames) {
    const std::string log =
        "[perf] process rss_mib=1358\n"
        "nightcap: signal 11, fault address (nil), rip 0x7fb2e49feb60\n"
        "  rip 0x7fb2e49feb60  ~/.local/share/nightcap/payloads/v/RobloxPlayer.app/Contents/MacOS/RobloxPlayer+0x2db60 "
        " "
        "__mh_execute_header\n"
        "  frame 0x7fb2ebdce940  ~/x/RobloxPlayer+0x73fd940  _Render\n"
        "  stack 0x1  ~/x/RobloxPlayer+0x1  __mh_execute_header\n"
        "[nightcap] support bundle: ~/s\n";
    EXPECT_EQ(CrashDialogMessage(log, 11), "Roblox crashed: invalid memory access in Roblox" + std::string(kAttach) +
                                               "nightcap: signal 11, fault address (nil), rip 0x7fb2e49feb60\n"
                                               "rip 0x7fb2e49feb60 RobloxPlayer+0x2db60\n"
                                               "frame 0x7fb2ebdce940 RobloxPlayer+0x73fd940 _Render");
}

TEST(CrashDialogMessageTest, ShowsTheStackWhenThereAreNoFrames) {
    const std::string log =
        "nightcap: signal 11, fault address (nil), rip 0x564f6d5b955a\n"
        "  stack 0x7fb2e49feb60  ~/p/RobloxPlayer+0x2db60  __mh_execute_header\n";
    EXPECT_EQ(CrashDialogMessage(log, 11), "Roblox crashed: invalid memory access" + std::string(kAttach) +
                                               "nightcap: signal 11, fault address (nil), rip 0x564f6d5b955a\n"
                                               "stack 0x7fb2e49feb60 RobloxPlayer+0x2db60");
}

TEST(CrashDialogMessageTest, KeepsAnAbortsOwnMessage) {
    const std::string log =
        "free(): invalid pointer\n"
        "[nightcap] AppKit: something\n"
        "nightcap: signal 6, fault address 0x1, rip 0x2\n"
        "  rip 0x2  /usr/lib/libc.so.6+0x9a  abort\n";
    EXPECT_EQ(CrashDialogMessage(log, 6), "Roblox crashed: aborted in libc.so.6" + std::string(kAttach) +
                                              "free(): invalid pointer\n"
                                              "nightcap: signal 6, fault address 0x1, rip 0x2\n"
                                              "rip 0x2 libc.so.6+0x9a abort");
}

TEST(CrashDialogMessageTest, TakesAnUncaughtExceptionsWhat) {
    const std::string log =
        "terminate called after throwing an instance of 'std::runtime_error'\n"
        "  what():  vector too long\n"
        "nightcap: signal 6, fault address 0x1, rip 0x2\n";
    EXPECT_EQ(CrashDialogMessage(log, 6), "Roblox crashed: aborted" + std::string(kAttach) +
                                              "vector too long\n"
                                              "nightcap: signal 6, fault address 0x1, rip 0x2");
}

TEST(CrashDialogMessageTest, IgnoresUnrelatedOutputBeforeAnAbort) {
    const std::string log =
        "Warning: something the client printed\n"
        "nightcap: signal 6, fault address 0x1, rip 0x2\n";
    EXPECT_EQ(CrashDialogMessage(log, 6),
              "Roblox crashed: aborted" + std::string(kAttach) + "nightcap: signal 6, fault address 0x1, rip 0x2");
}

TEST(CrashDialogMessageTest, NeedsNoReportInTheLog) {
    EXPECT_EQ(CrashDialogMessage("", 7), "Roblox crashed: bus error" + std::string(kAttach) + "signal 7");
}

TEST_F(SupportBundleTest, ChannelBundlesOnlyFailures) {
    WriteFile(log(), "nightcap: signal 11\n");
    for (const std::string_view sent : {std::string_view("E\0", 2), std::string_view("S\x0b", 2)}) {
        int ends[2];
        ASSERT_EQ(::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends), 0);
        ASSERT_EQ(::write(ends[0], sent.data(), sent.size()), 2);
        ::close(ends[0]);
        EXPECT_EQ(WatchSupportChannel(environment_, paths(), ends[1], log()), 0);
        ::close(ends[1]);
    }
    const std::vector<fs::path> made = bundles(root());
    ASSERT_EQ(made.size(), 1u);
    EXPECT_NE(ReadFile(made.front() / "runtime.txt").find("reason=crash\nexit_code=139\n"), std::string::npos);
    EXPECT_NE(ReadFile(made.front() / "recent.log").find("nightcap: signal 11"), std::string::npos);
}

TEST_F(SupportBundleTest, WatchNeedsALogAndAProgramThatRuns) {
    EXPECT_FALSE(SupportWatch::Start({NIGHTCAP_DIAGNOSTICS_HELPER, {}, {}, -1}));
    const auto missing = SupportWatch::Start({dir_.path() / "absent", {}, log(), -1});
    ASSERT_FALSE(missing);
    EXPECT_NE(missing.error().message.find("cannot start the support watcher"), std::string::npos);
    const auto failing = SupportWatch::Start({"/bin/false", {}, log(), -1});
    ASSERT_FALSE(failing);
    EXPECT_NE(failing.error().message.find("did not start"), std::string::npos);
}

TEST_F(SupportBundleTest, WatcherCollectsAfterACrashRecord) {
    WriteFile(log(), "nightcap: signal 11\n");
    const fs::path dump = dir_.path() / "environment.txt";
    int output[2];
    ASSERT_EQ(::pipe2(output, O_CLOEXEC), 0);
    std::vector<std::string> environment = {
        "HOME=" + home().string(),
        "XDG_STATE_HOME=" + (dir_.path() / "state").string(),
        "XDG_DATA_HOME=" + (dir_.path() / "data").string(),
        "NIGHTCAP_TEST_ENVIRONMENT_DUMP=" + dump.string(),
        "NIGHTCAP_CLIENT_SETTINGS_OVERRIDES_JSON={\"big\":1}",
        "NIGHTCAP_SUPPORT_LOG=/elsewhere"};
    {
        Result<SupportWatch> watch = SupportWatch::Start({NIGHTCAP_DIAGNOSTICS_HELPER, environment, log(), output[1]});
        ASSERT_TRUE(watch) << watch.error().message;
        SupportWatch::ReportExit(0);
        SupportWatch::ReportSignal(11);
    }
    ::close(output[1]);
    std::string printed;
    char buffer[512];
    for (ssize_t got; (got = ::read(output[0], buffer, sizeof buffer)) > 0;)
        printed.append(buffer, static_cast<std::size_t>(got));
    ::close(output[0]);
    EXPECT_NE(printed.find("[nightcap] support bundle: " + root().string()), std::string::npos) << printed;
    const std::vector<fs::path> made = bundles(root());
    ASSERT_EQ(made.size(), 1u);
    EXPECT_NE(ReadFile(made.front() / "runtime.txt").find("reason=crash\nexit_code=139\n"), std::string::npos);
    const std::string seen = ReadFile(dump);
    EXPECT_EQ(seen.find("NIGHTCAP_CLIENT_SETTINGS_OVERRIDES_JSON"), std::string::npos);
    EXPECT_NE(seen.find("NIGHTCAP_SUPPORT_LOG=" + log().string() + "\n"), std::string::npos);
    EXPECT_EQ(seen.find("/elsewhere"), std::string::npos);
    SupportWatch::ReportSignal(11);
}

}
}
