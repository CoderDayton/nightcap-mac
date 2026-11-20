// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <gtest/gtest.h>
#include <sys/stat.h>

#include <chrono>
#include <stop_token>
#include <thread>

#include "nightcap/settings/roblox_updates.h"
#include "support/scratch_dir.h"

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
  const fs::path updater = Script("[ \"$1\" = check-latest ] || exit 9\necho 'note' >&2\necho '0.749.0.2 version-bb'\n");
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

}
}
