// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>
#include <signal.h>
#include <sys/stat.h>

#include <chrono>
#include <stop_token>
#include <thread>

#include "nightcap/settings/roblox_updates.h"
#include "support/scratch.h"

namespace nightcap::settings {
namespace {

namespace fs = std::filesystem;
using test_support::WriteFile;

class RobloxUpdatesTest : public ::testing::Test {
protected:
    fs::path Script(std::string_view body) {
        const fs::path file = scratch_.path() / "nightcap-updater";
        WriteFile(file, "#!/bin/sh\n" + std::string(body));
        ::chmod(file.c_str(), 0700);
        return file;
    }

    test_support::ScratchDir scratch_;
};

TEST_F(RobloxUpdatesTest, ReadsTheInstalledAndLatestSeenBuilds) {
    WriteFile(scratch_.path() / "current.json",
              R"({"version_name":"0.748.0.1","client_version":"version-aa","payload_id":"version-aa-11"})");
    WriteFile(scratch_.path() / "update.json",
              R"({"checked_at":1795147794,"latest_seen":{"version_name":"0.749.0.2","client_version":"version-bb"}})");
    const Result<RobloxUpdates> read = ReadRobloxUpdates(scratch_.path());
    ASSERT_TRUE(read) << read.error().message;
    EXPECT_EQ(read->installed, (RobloxBuild{"0.748.0.1", "version-aa"}));
    EXPECT_EQ(read->latest_seen, (RobloxBuild{"0.749.0.2", "version-bb"}));
    EXPECT_EQ(read->checked_at, 1795147794);
}

TEST_F(RobloxUpdatesTest, NothingInstalledIsNotAnError) {
    const Result<RobloxUpdates> read = ReadRobloxUpdates(scratch_.path());
    ASSERT_TRUE(read);
    EXPECT_FALSE(read->installed);
    EXPECT_FALSE(read->latest_seen);
    WriteFile(scratch_.path() / "update.json", R"({"latest_seen":null,"checked_at":"soon"})");
    ASSERT_TRUE(ReadRobloxUpdates(scratch_.path()));
}

TEST_F(RobloxUpdatesTest, BrokenStateIsReported) {
    WriteFile(scratch_.path() / "current.json", "{not json");
    const Result<RobloxUpdates> read = ReadRobloxUpdates(scratch_.path());
    ASSERT_FALSE(read);
    EXPECT_NE(read.error().message.find("current.json"), std::string::npos);
}

TEST_F(RobloxUpdatesTest, CheckReadsTheUpdatersAnswer) {
    const fs::path updater =
        Script("[ \"$1\" = check-latest ] || exit 9\necho 'note' >&2\necho '0.749.0.2 version-bb'\n");
    const Result<RobloxBuild> latest = CheckLatestRoblox(updater);
    ASSERT_TRUE(latest) << latest.error().message;
    EXPECT_EQ(*latest, (RobloxBuild{"0.749.0.2", "version-bb"}));
}

TEST_F(RobloxUpdatesTest, CheckFailureCarriesTheUpdatersReason) {
    const Result<RobloxBuild> failed = CheckLatestRoblox(Script("echo 'nightcap-updater: no network' >&2\nexit 1\n"));
    ASSERT_FALSE(failed);
    EXPECT_EQ(failed.error().message, "nightcap-updater: no network");
    EXPECT_FALSE(CheckLatestRoblox(Script("echo nonsense\n")));
    EXPECT_FALSE(CheckLatestRoblox(scratch_.path() / "missing"));
}

TEST_F(RobloxUpdatesTest, AssessNamesStudio) {
    const fs::path updater =
        Script("[ \"$*\" = 'assess --product studio --offline' ] && echo 'available 0.749.0.1 0.750.0.1'\n");
    const Result<RobloxAssessment> studio = AssessInstalledRoblox(updater, false, {}, RobloxApp::kStudio);
    ASSERT_TRUE(studio) << studio.error().message;
    EXPECT_EQ(studio->newest, "0.750.0.1");
}

TEST_F(RobloxUpdatesTest, AssessReadsTheStateOnlineOrOffline) {
    const fs::path updater = Script(
        "[ \"$1\" = assess ] || exit 9\n"
        "if [ \"$2\" = --offline ]; then echo 'available 0.749.0.1 0.750.0.1'; "
        "else echo 'required 0.749.0.1 0.751.0.1'; fi\n");
    const Result<RobloxAssessment> online = AssessInstalledRoblox(updater, true);
    ASSERT_TRUE(online) << online.error().message;
    EXPECT_EQ(online->state, "required");
    EXPECT_EQ(online->installed, "0.749.0.1");
    EXPECT_EQ(online->newest, "0.751.0.1");
    const Result<RobloxAssessment> offline = AssessInstalledRoblox(updater, false);
    ASSERT_TRUE(offline);
    EXPECT_EQ(offline->state, "available");
    const Result<RobloxAssessment> missing = AssessInstalledRoblox(Script("echo 'missing - -'\n"), true);
    ASSERT_TRUE(missing);
    EXPECT_EQ(missing->installed, "");
    EXPECT_EQ(missing->newest, "");
    EXPECT_FALSE(online->stale);
    const Result<RobloxAssessment> stale =
        AssessInstalledRoblox(Script("echo 'available 0.749.0.1 0.750.0.1 stale'\n"), true);
    ASSERT_TRUE(stale);
    EXPECT_TRUE(stale->stale);
    EXPECT_FALSE(missing->download_bytes);
    const Result<RobloxAssessment> sized =
        AssessInstalledRoblox(Script("echo 'missing - 0.750.0.1 size=160396112'\n"), true);
    ASSERT_TRUE(sized);
    EXPECT_EQ(sized->download_bytes, std::optional<std::uint64_t>(160396112));
    const Result<RobloxAssessment> junk = AssessInstalledRoblox(Script("echo 'missing - 0.750.0.1 size=12x'\n"), true);
    ASSERT_TRUE(junk);
    EXPECT_FALSE(junk->download_bytes);
    EXPECT_FALSE(AssessInstalledRoblox(Script("echo 'odd 1 2'\n"), true));
    EXPECT_FALSE(AssessInstalledRoblox(Script("echo 'oops' >&2\nexit 1\n"), true));
}

TEST_F(RobloxUpdatesTest, CheckStopsWhenCancelledOrSlow) {
    const fs::path updater = Script("exec sleep 30\n");
    std::stop_source stop;
    std::jthread cancel([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        stop.request_stop();
    });
    const auto started = std::chrono::steady_clock::now();
    const Result<RobloxBuild> cancelled = CheckLatestRoblox(updater, stop.get_token());
    ASSERT_FALSE(cancelled);
    EXPECT_EQ(cancelled.error().message, "the check was cancelled");
    const Result<RobloxBuild> slow = CheckLatestRoblox(updater, {}, std::chrono::milliseconds(150));
    ASSERT_FALSE(slow);
    EXPECT_EQ(slow.error().message, "the updater did not answer in time");
    EXPECT_LT(std::chrono::steady_clock::now() - started, std::chrono::seconds(5));
}

TEST_F(RobloxUpdatesTest, ACancelledUpdaterThatIgnoresTermIsStillStopped) {
    const fs::path updater = Script("trap '' TERM\nexec sleep 30\n");
    const auto started = std::chrono::steady_clock::now();
    EXPECT_FALSE(CheckLatestRoblox(updater, {}, std::chrono::milliseconds(150)));
    EXPECT_LT(std::chrono::steady_clock::now() - started, std::chrono::seconds(5));
}

TEST_F(RobloxUpdatesTest, TheUpdaterDoesNotInheritABlockedTerm) {
    const fs::path updater = Script("exec sleep 30\n");
    sigset_t term;
    sigemptyset(&term);
    sigaddset(&term, SIGTERM);
    sigset_t old;
    ASSERT_EQ(::pthread_sigmask(SIG_BLOCK, &term, &old), 0);
    const auto started = std::chrono::steady_clock::now();
    EXPECT_FALSE(CheckLatestRoblox(updater, {}, std::chrono::milliseconds(150)));
    const auto took = std::chrono::steady_clock::now() - started;
    ::pthread_sigmask(SIG_SETMASK, &old, nullptr);
    EXPECT_LT(took, std::chrono::seconds(1)) << "SIGTERM should end it without waiting for SIGKILL";
}

}
}
