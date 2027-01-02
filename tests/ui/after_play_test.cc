// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QAction>
#include <QCoreApplication>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTimer>

#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>

#include "app/settings_app.h"
#include "app/tray.h"
#include "nightcap/instance/channel.h"
#include "nightcap/instance/instance_lock.h"
#include "ui/bridge_fixture.h"

namespace nightcap::ui::testing {
namespace {

namespace fs = std::filesystem;
using test_support::WriteFile;

// A stand-in game is up: the instance lock is held and the channel answers.
struct FakeGame {
    std::optional<instance::InstanceLock> lock;
    std::shared_ptr<instance::Channel> channel;

    void Quit() {
        if (channel) channel->stop();
        channel.reset();
        lock.reset();
    }
};

class AfterPlayTest : public BridgeTest {
protected:
    void SetUp() override {
        auto dir = instance::InstanceDir::at(root() / "instance");
        ASSERT_TRUE(dir) << dir.error().message;
        dir_.emplace(std::move(*dir));
    }

    fs::path Script(const std::string& name, const std::string& body) {
        const fs::path program = root() / "bin" / name;
        WriteFile(program, "#!/bin/sh\n" + body);
        fs::permissions(program, fs::perms::owner_all);
        return program;
    }

    Backend& StartWith(const std::string& launcher_settings, std::optional<fs::path> updater = std::nullopt) {
        WriteFile(config_file(), "version: 1\nlauncher:\n" + launcher_settings);
        Script("nightcap", "exit 0\n");
        const fs::path args = root() / "launcher-args";
        const fs::path launcher =
            Script("nightcap_launcher", "for a in \"$@\"; do echo \"$a\"; done > '" + args.string() + ".tmp' && mv '" +
                                            args.string() + ".tmp' '" + args.string() + "'\n");
        Backend& backend = Start([&](BackendOptions& options) {
            options.game_program = root() / "bin" / "nightcap";
            options.launcher_program = launcher;
            options.running = *dir_;
            options.updater = updater;
            options.cache.studio_lock = root() / "studio.lock";
        });
        backend.set_game_end_poll(std::chrono::milliseconds(50));
        return backend;
    }

    void StartGame(FakeGame& game) {
        auto lock = instance::InstanceLock::acquire(dir_->lock_path());
        ASSERT_TRUE(lock && lock->owned());
        game.lock.emplace(std::move(*lock));
        auto channel = instance::Channel::start(*dir_, {});
        ASSERT_TRUE(channel) << channel.error().message;
        game.channel = std::move(*channel);
    }

    // Play, then the game window shows.
    void PlayUntilShown(Backend& backend) {
        backend.launch()->play();
        ASSERT_TRUE(backend.launch()->starting());
        backend.launch()->Shown();
    }

    std::string LauncherArgs() const {
        std::ifstream in(root() / "launcher-args");
        std::stringstream text;
        text << in.rdbuf();
        return text.str();
    }

    std::optional<instance::InstanceDir> dir_;
};

// "-" for a divider; a label in brackets is greyed out.
std::string Menu(Tray& tray) {
    std::string text;
    for (const QAction* action : tray.menu().actions()) {
        const std::string label = action->isSeparator() ? "-" : action->text().toStdString();
        text += action->isEnabled() || action->isSeparator() ? label : "(" + label + ")";
        text += '|';
    }
    return text;
}

TEST_F(AfterPlayTest, TheTrayMenuFollowsTheGame) {
    Backend& backend = StartWith("  after_play: keep\noverlay:\n  location: true\n");
    SettingsApp app(&backend);
    Tray tray(&backend, &app);
    EXPECT_EQ(Menu(tray),
              "&Open Launcher|-|(&Show Server Location)|(&Copy Server Link)|(&Rejoin Last Server)|-|(Close &Game)|"
              "Close &Launcher|");
    FakeGame game;
    StartGame(game);
    backend.restart()->probe();
    EXPECT_TRUE(WaitFor([&] {
        return Menu(tray) ==
               "&Open Launcher|-|&Show Server Location|(&Copy Server Link)|(&Rejoin Last Server)|-|Close &Game|"
               "Close &Launcher|";
    })) << Menu(tray);
}

TEST_F(AfterPlayTest, ShowServerLocationAsksTheGameAndNeedsTheOverlayOn) {
    Backend& backend = StartWith("  after_play: keep\noverlay:\n  location: false\n");
    auto lock = instance::InstanceLock::acquire(dir_->lock_path());
    ASSERT_TRUE(lock && lock->owned());
    std::atomic<int> asked{0};
    instance::ChannelOptions options;
    options.on_show_location = [&asked] { ++asked; };
    auto channel = instance::Channel::start(*dir_, std::move(options));
    ASSERT_TRUE(channel) << channel.error().message;
    SettingsApp app(&backend);
    Tray tray(&backend, &app);
    backend.restart()->probe();
    ASSERT_TRUE(WaitFor([&] { return backend.restart()->running(); }));
    EXPECT_NE(Menu(tray).find("(&Show Server Location)"), std::string::npos) << "the overlay is off";
    backend.restart()->showLocation();
    EXPECT_TRUE(WaitFor([&] { return asked == 1; }, 5000));
    (*channel)->stop();
}

TEST_F(AfterPlayTest, CloseLauncherQuitsWithTheWindowHidden) {
    Backend& backend = StartWith("  after_play: minimize\n");
    SettingsApp app(&backend);
    ASSERT_TRUE(app.Load(QStringLiteral("home")));
    Tray tray(&backend, &app);
    app.window()->hide();
    constexpr int kStillRunning = 7;
    QTimer watchdog;
    watchdog.setSingleShot(true);
    QObject::connect(&watchdog, &QTimer::timeout, [] { QCoreApplication::exit(kStillRunning); });
    watchdog.start(2000);
    QTimer::singleShot(0, [&tray] { tray.menu().actions().constLast()->trigger(); });
    EXPECT_EQ(QCoreApplication::exec(), 0) << "the launcher would stay behind with no window";
}

TEST_F(AfterPlayTest, ClosingDuringAGameWithMinimizeKeepsTheLauncherInTheTray) {
    Backend& backend = StartWith("  after_play: minimize\n");
    SettingsApp app(&backend);
    ASSERT_TRUE(app.Load(QStringLiteral("home")));
    Tray tray(&backend, &app);
    tray.set_available([] { return true; });
    QQuickWindow* window = app.window();
    FakeGame game;
    StartGame(game);
    backend.restart()->probe();
    ASSERT_TRUE(WaitFor([&] { return backend.restart()->running(); }));

    window->show();
    EXPECT_FALSE(window->close()) << "it would quit";
    EXPECT_FALSE(window->isVisible());

    window->show();
    window->setProperty("quitting", true);
    EXPECT_TRUE(window->close()) << "a real quit was kept back";
    EXPECT_FALSE(window->property("quitting").toBool()) << "the next close would quit too";

    game.Quit();
    backend.restart()->probe();
    ASSERT_TRUE(WaitFor([&] { return !backend.restart()->running(); }));
    window->show();
    EXPECT_TRUE(window->close()) << "with no game, closing quits";
}

TEST_F(AfterPlayTest, ClosingDuringAGameQuitsWithoutATrayOrWithStayOpen) {
    FakeGame game;
    StartGame(game);
    for (const auto& [setting, tray_there] : {std::pair{"minimize", false}, std::pair{"keep", true}}) {
        Backend& backend = StartWith("  after_play: " + std::string(setting) + "\n");
        SettingsApp app(&backend);
        ASSERT_TRUE(app.Load(QStringLiteral("home")));
        Tray tray(&backend, &app);
        tray.set_available([there = tray_there] { return there; });
        backend.restart()->probe();
        ASSERT_TRUE(WaitFor([&] { return backend.restart()->running(); }));
        app.window()->show();
        EXPECT_TRUE(app.window()->close()) << setting;
    }
}

TEST_F(AfterPlayTest, CloseWithReopenLeavesALauncherWaitingForTheGame) {
    Backend& backend = StartWith("  after_play: close\n  reopen_after_game: true\n");
    QSignalSpy shown(&backend, &Backend::gameShown);
    PlayUntilShown(backend);
    ASSERT_EQ(shown.count(), 1);
    EXPECT_EQ(shown.at(0).at(0).toString(), QStringLiteral("close"));
    ASSERT_TRUE(WaitFor([&] { return fs::exists(root() / "launcher-args"); }));
    EXPECT_EQ(LauncherArgs(), "--after-game\n");
}

TEST_F(AfterPlayTest, CloseAloneLeavesNothingBehind) {
    Backend& backend = StartWith("  after_play: close\n");
    QSignalSpy shown(&backend, &Backend::gameShown);
    PlayUntilShown(backend);
    ASSERT_EQ(shown.count(), 1);
    EXPECT_EQ(shown.at(0).at(0).toString(), QStringLiteral("close"));
    QTest::qWait(300);
    EXPECT_FALSE(fs::exists(root() / "launcher-args"));
}

TEST_F(AfterPlayTest, MinimizeWithReopenShowsTheLauncherOnceTheGameEnds) {
    Backend& backend = StartWith("  after_play: minimize\n  reopen_after_game: true\n");
    FakeGame game;
    StartGame(game);
    QSignalSpy shown(&backend, &Backend::gameShown);
    QSignalSpy ended(&backend, &Backend::gameEnded);
    PlayUntilShown(backend);
    ASSERT_EQ(shown.count(), 1);
    EXPECT_EQ(shown.at(0).at(0).toString(), QStringLiteral("minimize"));
    QTest::qWait(400);
    EXPECT_EQ(ended.count(), 0) << "the game is still up";
    game.Quit();
    ASSERT_TRUE(WaitFor([&] { return ended.count() == 1; }, 5000));
    QTest::qWait(300);
    EXPECT_EQ(ended.count(), 1);
    EXPECT_FALSE(fs::exists(root() / "launcher-args"));
}

TEST_F(AfterPlayTest, ReopenWaitsOutARestartsGap) {
    Backend& backend = StartWith("  after_play: minimize\n  reopen_after_game: true\n");
    FakeGame game;
    StartGame(game);
    QSignalSpy ended(&backend, &Backend::gameEnded);
    PlayUntilShown(backend);
    QTest::qWait(150);
    game.Quit();
    QTest::qWait(60);
    StartGame(game);
    QTest::qWait(500);
    EXPECT_EQ(ended.count(), 0) << "the restart's gap counted as the end";
    game.Quit();
    EXPECT_TRUE(WaitFor([&] { return ended.count() == 1; }, 5000));
}

TEST_F(AfterPlayTest, MinimizeAloneNeverReopens) {
    Backend& backend = StartWith("  after_play: minimize\n");
    FakeGame game;
    StartGame(game);
    QSignalSpy ended(&backend, &Backend::gameEnded);
    PlayUntilShown(backend);
    game.Quit();
    QTest::qWait(600);
    EXPECT_EQ(ended.count(), 0);
}

TEST_F(AfterPlayTest, KeepShowsTheGameClosedSoonAfterItEnds) {
    Backend& backend = StartWith("  after_play: keep\n");
    FakeGame game;
    StartGame(game);
    QSignalSpy ended(&backend, &Backend::gameEnded);
    PlayUntilShown(backend);
    RestartController* restart = backend.restart();
    restart->probe();
    ASSERT_TRUE(WaitFor([&] { return restart->running(); }));
    game.Quit();
    EXPECT_TRUE(WaitFor([&] { return !restart->running(); }, 1500)) << "the launcher still shows the game running";
    EXPECT_EQ(ended.count(), 0) << "keep never raises the launcher";
}

TEST_F(AfterPlayTest, TheGameClosingChecksForUpdatesAgain) {
    const fs::path calls = root() / "calls";
    const fs::path updater = Script(
        "nightcap-updater", "echo \"$*\" >> '" + calls.string() +
                                "'\n"
                                "case \"$1\" in\n"
                                "  check-latest) echo '{\"latest\":\"0.1.0\",\"kind\":\"source\",\"newer\":false}' ;;\n"
                                "  assess) echo 'current 0.749.0.1 0.749.0.1' ;;\n"
                                "esac\n");
    Backend& backend = StartWith("  after_play: keep\n", updater);
    const auto count = [&](const std::string& call) {
        std::ifstream in(calls);
        int found = 0;
        for (std::string line; std::getline(in, line);) found += line.starts_with(call) ? 1 : 0;
        return found;
    };
    // An offline backend gives Nightcap's own check no updater.
    backend.nightcapUpdates()->set_updater(updater);
    backend.start();
    ASSERT_TRUE(WaitFor([&] { return count("check-latest") == 1; }, 5000));
    FakeGame game;
    StartGame(game);
    PlayUntilShown(backend);
    QTest::qWait(300);
    const int assessed = count("assess");
    EXPECT_EQ(count("check-latest"), 1) << "nothing is checked while the game runs";
    game.Quit();
    EXPECT_TRUE(WaitFor([&] { return count("check-latest") == 2; }, 5000)) << "Nightcap wasn't checked again";
    EXPECT_TRUE(WaitFor([&] { return count("assess") > assessed; }, 5000)) << "Roblox wasn't checked again";
}

// The stand-in updater assesses Roblox from a file, so a release can come out while the game runs.
class ReleaseDuringPlayTest : public AfterPlayTest {
protected:
    // Plays with Roblox current, publishes `answer`, quits, and returns once the launcher has heard it.
    Backend& PlayThroughARelease(const std::string& answer) {
        const fs::path state = root() / "state";
        WriteFile(state, "current 0.748.0.1 0.748.0.1\n");
        const fs::path updater = Script("nightcap-updater", "echo \"$*\" >> '" + (root() / "calls").string() +
                                                                "'\n"
                                                                "[ \"$1\" = assess ] && cat '" +
                                                                state.string() +
                                                                "'\n"
                                                                "exit 0\n");
        Backend& backend = StartWith("  after_play: keep\n", updater);
        backend.start();
        FakeGame game;
        StartGame(game);
        PlayUntilShown(backend);
        QTest::qWait(200);
        WriteFile(state, answer + "\n");
        game.Quit();
        EXPECT_TRUE(WaitFor([&] { return backend.updates()->newer() == QStringLiteral("0.749.0.1"); }, 5000));
        QTest::qWait(500);
        return backend;
    }
    bool Downloaded() const {
        return test_support::ReadFile(root() / "calls").find("update --automatic") != std::string::npos;
    }
};

TEST_F(ReleaseDuringPlayTest, OneThatStillJoinsWaitsForDownload) {
    Backend& backend = PlayThroughARelease("available 0.748.0.1 0.749.0.1");
    EXPECT_FALSE(Downloaded()) << "Play would be held up by a download nobody asked for";
    EXPECT_TRUE(backend.updates()->waits());
}

TEST_F(ReleaseDuringPlayTest, OneTheInstalledBuildCannotJoinWithoutDownloads) {
    Backend& backend = PlayThroughARelease("required 0.748.0.1 0.749.0.1");
    EXPECT_TRUE(Downloaded());
    EXPECT_FALSE(backend.updates()->waits());
}

// The stand-in updater answers for each app from its own file; a Studio download runs until `finish` exists.
class StudioUpdateTest : public AfterPlayTest {
protected:
    Backend& Open(const std::string& studio, const std::string& launcher_settings = "  after_play: keep\n") {
        const std::string at = root().string();
        WriteFile(root() / "player", "current 0.748.0.1 0.748.0.1\n");
        WriteFile(root() / "studio", studio + "\n");
        const fs::path updater = Script("nightcap-updater", "echo \"$*\" >> '" + at +
                                                                "/calls'\n"
                                                                "case \"$*\" in\n"
                                                                "  'assess --product studio'*) cat '" +
                                                                at +
                                                                "/studio' ;;\n"
                                                                "  assess*) cat '" +
                                                                at +
                                                                "/player' ;;\n"
                                                                "  'update --product studio'*)\n"
                                                                "    while [ ! -e '" +
                                                                at +
                                                                "/finish' ]; do sleep 0.05; done ;;\n"
                                                                "esac\n");
        return StartWith(launcher_settings, updater);
    }
    void HoldStudio(Backend& backend) {
        auto lock = instance::InstanceLock::acquire(root() / "studio.lock");
        ASSERT_TRUE(lock && lock->owned());
        studio_.emplace(std::move(*lock));
        backend.studio()->probe();
        ASSERT_TRUE(backend.studio()->running());
    }
    void Assess(UpdatesController* updates) {
        QSignalSpy assessed(updates, &UpdatesController::assessed);
        updates->Assess(false);
        ASSERT_TRUE(assessed.wait(5000));
    }
    bool Called(const std::string& call) const {
        return fs::exists(root() / "calls") &&
               test_support::ReadFile(root() / "calls").find(call + "\n") != std::string::npos;
    }
    void TearDown() override {
        WriteFile(root() / "finish", "");
        AfterPlayTest::TearDown();
    }
    static constexpr const char* kUpdateStudio = "update --product studio --automatic";
    std::optional<instance::InstanceLock> studio_;
};

TEST_F(StudioUpdateTest, ANewerStudioInstallsOnceStudioCloses) {
    Backend& backend = Open("available 0.750.0.1 0.751.0.1");
    HoldStudio(backend);
    Assess(backend.studio()->updates());
    QTest::qWait(200);
    EXPECT_FALSE(Called(kUpdateStudio)) << "it installed under a running Studio";
    studio_.reset();
    backend.studio()->probe();
    EXPECT_TRUE(WaitFor([&] { return Called(kUpdateStudio); }, 5000));
}

TEST_F(StudioUpdateTest, AStudioThatCameOutWhileItWasOpenWaitsForDownload) {
    Backend& backend = Open("current 0.750.0.1 0.750.0.1");
    HoldStudio(backend);
    Assess(backend.studio()->updates());
    WriteFile(root() / "studio", "available 0.750.0.1 0.751.0.1\n");
    studio_.reset();
    backend.studio()->probe();
    ASSERT_TRUE(WaitFor([&] { return backend.studio()->updates()->behind(); }, 5000));
    QTest::qWait(200);
    EXPECT_TRUE(backend.studio()->updates()->waits());
    EXPECT_FALSE(Called(kUpdateStudio));
}

TEST_F(StudioUpdateTest, AFirstStudioAndTheSettingOffWaitForDownload) {
    Backend& first = Open("missing - 0.751.0.1");
    Assess(first.studio()->updates());
    QTest::qWait(200);
    EXPECT_FALSE(Called(kUpdateStudio));
    Backend& off = Open("available 0.750.0.1 0.751.0.1", "  after_play: keep\nupdates:\n  automatic: false\n");
    Assess(off.studio()->updates());
    QTest::qWait(200);
    EXPECT_FALSE(Called(kUpdateStudio));
}

TEST_F(StudioUpdateTest, AStudioDownloadDoesNotHoldUpThePlayers) {
    Backend& backend = Open("available 0.750.0.1 0.751.0.1");
    Assess(backend.studio()->updates());
    ASSERT_TRUE(WaitFor([&] { return Called(kUpdateStudio); }, 5000));
    ASSERT_TRUE(backend.studio()->updates()->downloading());
    WriteFile(root() / "player", "available 0.748.0.1 0.749.0.1\n");
    Assess(backend.updates());
    EXPECT_TRUE(WaitFor([&] { return Called("update --automatic"); }, 5000));
    EXPECT_TRUE(backend.studio()->updates()->downloading());
}

TEST_F(StudioUpdateTest, CloseMinimizesWhileStudioDownloads) {
    Backend& backend = Open("available 0.750.0.1 0.751.0.1", "  after_play: close\n  reopen_after_game: true\n");
    Assess(backend.studio()->updates());
    ASSERT_TRUE(WaitFor([&] { return backend.studio()->updates()->downloading(); }, 5000));
    QSignalSpy shown(&backend, &Backend::gameShown);
    PlayUntilShown(backend);
    ASSERT_EQ(shown.count(), 1);
    EXPECT_EQ(shown.at(0).at(0).toString(), QStringLiteral("minimize"));
    QTest::qWait(300);
    EXPECT_FALSE(fs::exists(root() / "launcher-args")) << "a second launcher waits for the game";
}

TEST_F(AfterPlayTest, StopGameAsksTheRunningGameToQuit) {
    Backend& backend = StartWith("  after_play: minimize\n");
    auto lock = instance::InstanceLock::acquire(dir_->lock_path());
    ASSERT_TRUE(lock && lock->owned());
    std::optional<instance::InstanceLock> held(std::move(*lock));
    instance::ChannelOptions options;
    options.on_quit = [&held] { held.reset(); };
    auto channel = instance::Channel::start(*dir_, std::move(options));
    ASSERT_TRUE(channel) << channel.error().message;
    RestartController* restart = backend.restart();
    restart->probe();
    ASSERT_TRUE(WaitFor([&] { return restart->running(); }));
    restart->stop();
    EXPECT_TRUE(WaitFor([&] { return !restart->running() && !restart->stopping(); }, 5000));
    EXPECT_TRUE(restart->error().isEmpty()) << restart->error().toStdString();
    (*channel)->stop();
}

}
}
