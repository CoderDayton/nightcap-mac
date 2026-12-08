// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QLocale>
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
    UpdatesController& updates = Make(Updater("current 0.748.0.1 0.748.0.1"));
    updates.load();
    ASSERT_TRUE(Settled(updates));
    updates.check();
    EXPECT_TRUE(updates.checking());
    EXPECT_FALSE(updates.canCheck());
    ASSERT_TRUE(Settled(updates));
    EXPECT_EQ(updates.message(), QStringLiteral("Roblox 0.748.0.1 is the newest build"));
    EXPECT_EQ(updates.state(), QStringLiteral("current"));
    EXPECT_TRUE(updates.newer().isEmpty());
    Make(Updater("available 0.748.0.1 0.749.0.2"));
    controller_->check();
    ASSERT_TRUE(Settled(*controller_));
    EXPECT_EQ(controller_->message(), QStringLiteral("Roblox 0.749.0.2 is out"));
    EXPECT_EQ(controller_->newer(), QStringLiteral("0.749.0.2"));
    EXPECT_FALSE(controller_->required());
    EXPECT_TRUE(controller_->error().isEmpty());
}

TEST_F(UpdatesBridgeTest, AQuietCheckSaysWhetherRobloxCanStillJoin) {
    UpdatesController& updates = Make(Updater("required 0.748.0.1 0.750.0.1 rejected"));
    QSignalSpy assessed(&updates, &UpdatesController::assessed);
    updates.Assess(true);
    ASSERT_TRUE(assessed.wait(5000));
    EXPECT_TRUE(updates.required());
    EXPECT_TRUE(updates.needsNightcap());
    EXPECT_EQ(updates.newer(), QStringLiteral("0.750.0.1"));
    EXPECT_TRUE(updates.message().isEmpty()) << "a quiet check says nothing";
    Make(Updater("missing - 0.750.0.1"));
    QSignalSpy again(controller_.get(), &UpdatesController::assessed);
    controller_->Assess(false);
    ASSERT_TRUE(again.wait(5000));
    EXPECT_TRUE(controller_->required());
    EXPECT_FALSE(controller_->needsNightcap());
}

TEST_F(UpdatesBridgeTest, AMissingRobloxNamesTheDownloadSize) {
    UpdatesController& updates = Make(Updater("missing - 0.750.0.1 size=160396112"));
    EXPECT_TRUE(updates.downloadSize().isEmpty());
    QSignalSpy assessed(&updates, &UpdatesController::assessed);
    updates.Assess(true);
    ASSERT_TRUE(assessed.wait(5000));
    EXPECT_EQ(updates.downloadSize(), QLocale().formattedDataSize(160396112, 0, QLocale::DataSizeSIFormat));
    Make(Updater("missing - 0.750.0.1"));
    QSignalSpy again(controller_.get(), &UpdatesController::assessed);
    controller_->Assess(true);
    ASSERT_TRUE(again.wait(5000));
    EXPECT_TRUE(controller_->downloadSize().isEmpty());
}

TEST_F(UpdatesBridgeTest, AnOfflineCheckKeepsTheSizeOfTheSameBuild) {
    const std::filesystem::path answer = root() / "answer";
    const std::filesystem::path updater = root() / "nightcap-updater";
    WriteFile(updater, "#!/bin/sh\nif [ \"$2\" = --offline ]; then cat '" + answer.string() +
                           "'; else echo 'missing - 0.750.0.1 size=160396112'; fi\n");
    ::chmod(updater.c_str(), 0700);
    UpdatesController& updates = Make(updater);
    QSignalSpy assessed(&updates, &UpdatesController::assessed);
    updates.Assess(true);
    ASSERT_TRUE(assessed.wait(5000));
    WriteFile(answer, "missing - 0.750.0.1\n");
    updates.Assess(false);
    ASSERT_TRUE(assessed.wait(5000));
    EXPECT_EQ(updates.downloadSize(), QLocale().formattedDataSize(160396112, 0, QLocale::DataSizeSIFormat))
        << "the check update.json's write sets off";
    WriteFile(answer, "missing - 0.751.0.1\n");
    updates.Assess(false);
    ASSERT_TRUE(assessed.wait(5000));
    EXPECT_TRUE(updates.downloadSize().isEmpty()) << "another build's size is unknown";
    WriteFile(answer, "current 0.751.0.1 0.751.0.1\n");
    updates.Assess(false);
    ASSERT_TRUE(assessed.wait(5000));
    EXPECT_TRUE(updates.downloadSize().isEmpty());
}

TEST_F(UpdatesBridgeTest, AnAutomaticDownloadTellsTheUpdater) {
    const std::filesystem::path calls = root() / "calls";
    const std::filesystem::path updater = root() / "nightcap-updater";
    WriteFile(updater, "#!/bin/sh\necho \"$*\" >> '" + calls.string() + "'\n");
    ::chmod(updater.c_str(), 0700);
    UpdatesController& updates = Make(updater);
    QSignalSpy downloaded(&updates, &UpdatesController::downloaded);
    updates.DownloadAutomatically();
    ASSERT_TRUE(downloaded.wait(5000));
    updates.download();
    ASSERT_TRUE(downloaded.wait(5000));
    ASSERT_TRUE(QTest::qWaitFor([&] { return !updates.checking(); }, 5000));
    const std::string text = test_support::ReadFile(calls);
    EXPECT_NE(text.find("update --automatic\n"), std::string::npos) << text;
    EXPECT_NE(text.find("update\n"), std::string::npos) << text;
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
           "echo '" +
           std::string(stderr_line) +
           "' >&2\n"
           "exit " +
           std::to_string(code) + "\n";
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

// A build that failed its test launch is told about once, and only while the installed one still joins games.
TEST_F(UpdatesBridgeTest, ARejectedBuildIsToldAboutOnce) {
    std::filesystem::create_directories(root() / "data");
    UpdatesController& updates = Make(Updater("available 0.749.0.1 0.750.0.1 rejected"));
    QSignalSpy assessed(&updates, &UpdatesController::assessed);
    updates.Assess(false);
    ASSERT_TRUE(assessed.wait(5000));
    EXPECT_EQ(updates.rejectionNotice(), QStringLiteral("0.750.0.1"));
    EXPECT_FALSE(updates.rejectionSeen());
    updates.noticeSeen();
    EXPECT_TRUE(updates.rejectionNotice().isEmpty());
    EXPECT_TRUE(updates.rejectionSeen()) << "Home stops offering it";

    Make(Updater("available 0.749.0.1 0.750.0.1 rejected"));
    QSignalSpy restarted(controller_.get(), &UpdatesController::assessed);
    controller_->Assess(false);
    ASSERT_TRUE(restarted.wait(5000));
    EXPECT_TRUE(controller_->rejectionNotice().isEmpty()) << "seen in an earlier launcher";

    Make(Updater("available 0.749.0.1 0.751.0.1 rejected"));
    QSignalSpy newer(controller_.get(), &UpdatesController::assessed);
    controller_->Assess(false);
    ASSERT_TRUE(newer.wait(5000));
    EXPECT_EQ(controller_->rejectionNotice(), QStringLiteral("0.751.0.1")) << "a later build is told about again";
    EXPECT_FALSE(controller_->rejectionSeen());

    Make(Updater("required 0.749.0.1 0.752.0.1 rejected"));
    QSignalSpy cannot_join(controller_.get(), &UpdatesController::assessed);
    controller_->Assess(false);
    ASSERT_TRUE(cannot_join.wait(5000));
    EXPECT_TRUE(controller_->rejectionNotice().isEmpty()) << "Home already says Roblox needs a Nightcap update";
    EXPECT_FALSE(controller_->rejectionSeen());
}

// A start that opened the launcher to wait for a Roblox update: the stand-in updater answers `assess` from a
// file, and `update` makes Roblox current; the stand-in game writes what it was started with.
class WaitingJoinTest : public BridgeTest {
protected:
    Backend& Open(std::string_view state, bool automatic) {
        put(root() / "state", std::string(state) + "\n");
        const std::filesystem::path updater = root() / "nightcap-updater";
        WriteFile(updater,
                  "#!/bin/sh\n"
                  "echo \"$*\" >> '" +
                      (root() / "calls").string() +
                      "'\n"
                      "case \"$1\" in\n"
                      "  assess) cat '" +
                      (root() / "state").string() +
                      "' ;;\n"
                      "  update) echo 'current 0.749.0.1 0.749.0.1' > '" +
                      (root() / "state").string() +
                      "' ;;\n"
                      "esac\n");
        ::chmod(updater.c_str(), 0700);
        const std::filesystem::path game = root() / "bin" / "nightcap";
        std::filesystem::create_directories(game.parent_path());
        WriteFile(game, "#!/bin/sh\necho \"$* $NIGHTCAP_FROM_LAUNCHER\" >> '" + (root() / "game").string() + "'\n");
        ::chmod(game.c_str(), 0700);
        if (!automatic) {
            std::filesystem::create_directories(config_file().parent_path());
            WriteFile(config_file(), "version: 1\nupdates:\n  automatic: false\n");
        }
        BackendOptions options = ScratchOptions(root(), audio_);
        options.updater = updater;
        options.pending_join = {"roblox-player:1+launchmode:play", "--vr"};
        backend_ = std::make_unique<Backend>(std::move(options));
        backend_->start();
        return *backend_;
    }
    static void put(const std::filesystem::path& file, const std::string& text) { WriteFile(file, text); }
    std::string Calls() const { return test_support::ReadFile(root() / "calls"); }
    std::string Game() const {
        return std::filesystem::exists(root() / "game") ? test_support::ReadFile(root() / "game") : std::string();
    }
    static constexpr std::string_view kJoined = "roblox-player:1+launchmode:play --vr 1\n";
};

TEST_F(WaitingJoinTest, ItJoinsOnceRobloxIsUpdated) {
    Backend& backend = Open("required 0.747.0.1 0.749.0.1", true);
    ASSERT_TRUE(backend.pendingJoin());
    backend.updates()->Assess(false);
    ASSERT_TRUE(WaitFor([&] { return Game() == kJoined; })) << Calls() << Game();
    EXPECT_NE(Calls().find("update --automatic\n"), std::string::npos) << Calls();
    EXPECT_FALSE(backend.pendingJoin());
}

TEST_F(WaitingJoinTest, WithUpdatesOffItWaitsForJoinGame) {
    Backend& backend = Open("required 0.747.0.1 0.749.0.1", false);
    QSignalSpy assessed(backend.updates(), &UpdatesController::assessed);
    backend.updates()->Assess(false);
    ASSERT_TRUE(assessed.wait(5000));
    QTest::qWait(300);
    EXPECT_EQ(Calls().find("update"), std::string::npos) << Calls();
    EXPECT_TRUE(backend.pendingJoin());
    EXPECT_TRUE(Game().empty());
    backend.joinNow();
    ASSERT_TRUE(WaitFor([&] { return Game() == kJoined; })) << Game();
}

TEST_F(WaitingJoinTest, AFirstInstallWaitsForDownload) {
    Backend& backend = Open("missing - 0.749.0.1", true);
    QSignalSpy assessed(backend.updates(), &UpdatesController::assessed);
    backend.updates()->Assess(false);
    ASSERT_TRUE(assessed.wait(5000));
    QTest::qWait(300);
    EXPECT_EQ(Calls().find("update"), std::string::npos) << Calls();
    EXPECT_TRUE(backend.pendingJoin());
    backend.updates()->download();
    ASSERT_TRUE(WaitFor([&] { return Game() == kJoined; })) << Calls() << Game();
    EXPECT_NE(Calls().find("update\n"), std::string::npos) << Calls();
}

TEST_F(WaitingJoinTest, ARobloxThatStillJoinsPlaysFirstAndUpdatesLater) {
    Backend& backend = Open("available 0.748.0.1 0.749.0.1", true);
    backend.updates()->Assess(false);
    ASSERT_TRUE(WaitFor([&] { return Game() == kJoined; })) << Game();
    QTest::qWait(300);
    EXPECT_EQ(Calls().find("update"), std::string::npos) << "nothing installs while the game starts: " << Calls();
}

class NightcapUpdatesBridgeTest : public BridgeTest {
protected:
    // A stand-in updater: `check-latest --product nightcap` prints `check`; `update --product nightcap` sends a
    // progress packet and exits with `code`.
    std::filesystem::path Updater(std::string_view check, int code = 0, std::string_view stderr_line = "") {
        const std::filesystem::path file = root() / "nightcap-updater";
        WriteFile(file,
                  "#!/bin/sh\n"
                  "echo \"$*\" >> '" +
                      (root() / "calls").string() +
                      "'\n"
                      "if [ \"$1\" = check-latest ]; then echo '" +
                      std::string(check) +
                      "'; exit 0; fi\n"
                      "/usr/bin/python3 -I -c 'import os, socket\n"
                      "s = socket.socket(fileno=int(os.environ[\"NIGHTCAP_UPDATE_PROGRESS_FD\"]))\n"
                      "s.send(b\"%55\")'\n"
                      "sleep 0.3\n"
                      "echo '" +
                      std::string(stderr_line) +
                      "' >&2\n"
                      "exit " +
                      std::to_string(code) + "\n");
        ::chmod(file.c_str(), 0700);
        return file;
    }
    NightcapUpdatesController& Make(std::optional<std::filesystem::path> updater) {
        controller_ =
            std::make_unique<NightcapUpdatesController>(QStringLiteral("0.1.0"), std::move(updater), &worker_);
        return *controller_;
    }
    std::string Calls() { return test_support::ReadFile(root() / "calls"); }

    Worker worker_;
    std::unique_ptr<NightcapUpdatesController> controller_;
};

constexpr std::string_view kNewerAppImage =
    R"({"installed":"0.1.0","latest":"0.2.0","page":"https://example.invalid/v0.2.0","kind":"appimage",)"
    R"("package":"","checked_at":1,"newer":true,"can_install":true,"command":"","note":""})";

TEST_F(NightcapUpdatesBridgeTest, LoadAsksQuietlyAndCheckAsksGithub) {
    NightcapUpdatesController& updates = Make(Updater(kNewerAppImage));
    updates.load();
    ASSERT_TRUE(QTest::qWaitFor([&] { return !updates.checking() && updates.newer(); }, 5000));
    EXPECT_EQ(updates.latest(), QStringLiteral("0.2.0"));
    EXPECT_EQ(updates.installKind(), QStringLiteral("AppImage"));
    EXPECT_TRUE(updates.canInstall());
    EXPECT_TRUE(updates.message().isEmpty()) << "a quiet load says nothing";
    updates.check();
    ASSERT_TRUE(QTest::qWaitFor([&] { return !updates.checking(); }, 5000));
    EXPECT_EQ(updates.message(), QStringLiteral("Nightcap 0.2.0 is out"));
    EXPECT_EQ(Calls(), "check-latest --product nightcap\ncheck-latest --product nightcap --force\n");
}

TEST_F(NightcapUpdatesBridgeTest, FlatpakGetsTheCommandInsteadOfUpdate) {
    NightcapUpdatesController& updates = Make(Updater(
        R"({"installed":"0.1.0","latest":"0.2.0","kind":"flatpak","newer":true,"can_install":false,)"
        R"("command":"flatpak update io.github.CoderDayton.nightcap-mac","note":"Flatpak installs its own updates."})"));
    updates.load();
    ASSERT_TRUE(QTest::qWaitFor([&] { return updates.newer(); }, 5000));
    EXPECT_FALSE(updates.canInstall());
    EXPECT_EQ(updates.command(), QStringLiteral("flatpak update io.github.CoderDayton.nightcap-mac"));
    updates.install();
    EXPECT_FALSE(updates.installing());
}

TEST_F(NightcapUpdatesBridgeTest, UpdateShowsProgressThenAsksForARestart) {
    if (!std::filesystem::exists("/usr/bin/python3")) GTEST_SKIP() << "needs /usr/bin/python3 for the stand-in updater";
    NightcapUpdatesController& updates = Make(Updater(kNewerAppImage));
    updates.load();
    ASSERT_TRUE(QTest::qWaitFor([&] { return updates.canInstall(); }, 5000));
    updates.install();
    ASSERT_TRUE(updates.installing());
    EXPECT_FALSE(updates.canInstall());
    ASSERT_TRUE(QTest::qWaitFor([&] { return updates.percent() == 55; }, 5000));
    ASSERT_TRUE(QTest::qWaitFor([&] { return !updates.installing(); }, 5000));
    EXPECT_TRUE(updates.restartNeeded());
    EXPECT_FALSE(updates.canInstall());
    EXPECT_EQ(updates.message(), QStringLiteral("Nightcap 0.2.0 is installed. Restart Nightcap to use it"));
    EXPECT_NE(Calls().find("update --product nightcap\n"), std::string::npos);
}

TEST_F(NightcapUpdatesBridgeTest, AFailedUpdateShowsTheReason) {
    if (!std::filesystem::exists("/usr/bin/python3")) GTEST_SKIP() << "needs /usr/bin/python3 for the stand-in updater";
    NightcapUpdatesController& updates =
        Make(Updater(kNewerAppImage, 1, "[native-updater] the administrator prompt was dismissed"));
    updates.load();
    ASSERT_TRUE(QTest::qWaitFor([&] { return updates.canInstall(); }, 5000));
    updates.install();
    ASSERT_TRUE(QTest::qWaitFor([&] { return !updates.installing(); }, 5000));
    EXPECT_EQ(updates.error(), QStringLiteral("Nightcap was not updated: the administrator prompt was dismissed"));
    EXPECT_TRUE(updates.canInstall());
    EXPECT_FALSE(updates.restartNeeded());
}

TEST_F(NightcapUpdatesBridgeTest, NoUpdaterMeansNoChecks) {
    NightcapUpdatesController& updates = Make(std::nullopt);
    updates.load();
    updates.check();
    EXPECT_FALSE(updates.checking());
    EXPECT_FALSE(updates.canCheck());
    EXPECT_EQ(updates.version(), QStringLiteral("0.1.0"));
}

}
}
