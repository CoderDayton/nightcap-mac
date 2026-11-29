// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QSignalSpy>
#include <sys/stat.h>

#include "ui/bridge_fixture.h"

namespace nightcap::ui::testing {
namespace {

using test_support::WriteFile;

class UpdatesBridgeTest : public BridgeTest {
 protected:
  void Installed() {
    WriteFile(root() / "data" / "current.json", R"({"version_name":"0.748.0.1","client_version":"version-aa"})");
  }
  std::filesystem::path Updater(std::string_view answer) {
    const std::filesystem::path file = root() / "nightcap-updater";
    WriteFile(file, "#!/bin/sh\necho '" + std::string(answer) + "'\n");
    ::chmod(file.c_str(), 0700);
    return file;
  }
  UpdatesController& Make(std::optional<std::filesystem::path> updater) {
    controller_ = std::make_unique<UpdatesController>(root() / "data", std::move(updater), &worker_);
    return *controller_;
  }
  bool Settled(UpdatesController& controller) {
    QSignalSpy changed(&controller, &UpdatesController::changed);
    return changed.wait(5000);
  }

  Worker worker_;
  std::unique_ptr<UpdatesController> controller_;
};

TEST_F(UpdatesBridgeTest, ShowsTheInstalledBuild) {
  UpdatesController& updates = Make(std::nullopt);
  EXPECT_EQ(updates.installed(), QStringLiteral("Reading…"));
  updates.load();
  ASSERT_TRUE(Settled(updates));
  EXPECT_EQ(updates.installed(), QStringLiteral("Not installed yet"));
  EXPECT_FALSE(updates.canCheck()) << "no updater was found";
  Installed();
  updates.load();
  ASSERT_TRUE(Settled(updates));
  EXPECT_EQ(updates.installed(), QStringLiteral("Roblox 0.748.0.1"));
}

TEST_F(UpdatesBridgeTest, CheckNowSaysWhetherANewerBuildIsOut) {
  Installed();
  UpdatesController& updates = Make(Updater("0.748.0.1 version-aa"));
  updates.load();
  ASSERT_TRUE(Settled(updates));
  updates.check();
  EXPECT_TRUE(updates.checking());
  EXPECT_FALSE(updates.canCheck());
  ASSERT_TRUE(Settled(updates));
  EXPECT_EQ(updates.message(), QStringLiteral("Roblox 0.748.0.1 is the newest build"));
  Make(Updater("0.749.0.2 version-bb"));
  controller_->load();
  ASSERT_TRUE(Settled(*controller_));
  controller_->check();
  ASSERT_TRUE(Settled(*controller_));
  EXPECT_TRUE(controller_->message().startsWith(QStringLiteral("Roblox 0.749.0.2 is out")));
  EXPECT_TRUE(controller_->error().isEmpty());
}

TEST_F(UpdatesBridgeTest, AFailedCheckShowsTheReason) {
  UpdatesController& updates = Make(Updater("garbage"));
  updates.check();
  ASSERT_TRUE(Settled(updates));
  EXPECT_TRUE(updates.message().isEmpty());
  EXPECT_TRUE(updates.error().startsWith(QStringLiteral("Cannot check for a new Roblox: ")));
}

// A stand-in updater that sends progress packets on the socket it was given, the way the real one does.
std::string PacketUpdater(int code, std::string_view stderr_line) {
  return "#!/bin/sh\n"
         "/usr/bin/python3 -I -c 'import os, socket\n"
         "s = socket.socket(fileno=int(os.environ[\"NIGHTCAP_UPDATE_PROGRESS_FD\"]))\n"
         "s.send(b\"PDownloading RobloxPlayer.zip... 40 of 100 MiB at 9.0 MiB/s\")\n"
         "s.send(b\"%40\")'\n"
         "sleep 0.3\n"
         "echo '" + std::string(stderr_line) + "' >&2\n"
         "exit " + std::to_string(code) + "\n";
}

TEST_F(UpdatesBridgeTest, DownloadShowsTheUpdatersProgressThenTheNewBuild) {
  if (!std::filesystem::exists("/usr/bin/python3")) GTEST_SKIP() << "needs /usr/bin/python3 for the stand-in updater";
  const std::filesystem::path updater = root() / "nightcap-updater";
  WriteFile(updater, PacketUpdater(0, "[native-updater] installed"));
  ::chmod(updater.c_str(), 0700);
  UpdatesController& updates = Make(updater);
  QSignalSpy downloaded(&updates, &UpdatesController::downloaded);
  updates.download();
  ASSERT_TRUE(updates.downloading());
  EXPECT_FALSE(updates.canDownload());
  ASSERT_TRUE(QTest::qWaitFor([&] { return updates.percent() == 40; }, 5000));
  EXPECT_EQ(updates.progress(), QStringLiteral("Downloading RobloxPlayer.zip… 40 of 100 MiB at 9.0 MiB/s"));
  Installed();
  ASSERT_TRUE(downloaded.wait(5000));
  EXPECT_FALSE(updates.downloading());
  EXPECT_TRUE(updates.downloadError().isEmpty());
  ASSERT_TRUE(QTest::qWaitFor([&] { return updates.installedName() == QStringLiteral("0.748.0.1"); }, 5000));
}

TEST_F(UpdatesBridgeTest, AFailedDownloadShowsTheUpdatersReason) {
  if (!std::filesystem::exists("/usr/bin/python3")) GTEST_SKIP() << "needs /usr/bin/python3 for the stand-in updater";
  const std::filesystem::path updater = root() / "nightcap-updater";
  WriteFile(updater, PacketUpdater(1, "[native-updater] the download from setup.rbxcdn.com failed"));
  ::chmod(updater.c_str(), 0700);
  UpdatesController& updates = Make(updater);
  updates.download();
  ASSERT_TRUE(QTest::qWaitFor([&] { return !updates.downloading(); }, 5000));
  EXPECT_EQ(updates.downloadError(), QStringLiteral("the download from setup.rbxcdn.com failed"));
  EXPECT_TRUE(updates.canDownload());
  updates.dismissDownloadError();
  EXPECT_TRUE(updates.downloadError().isEmpty());
}

}
}
