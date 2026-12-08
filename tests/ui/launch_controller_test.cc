// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QSignalSpy>
#include <QTest>

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "bridge/launch_controller.h"

namespace nightcap::ui {
namespace {

namespace fs = std::filesystem;

class LaunchControllerTest : public ::testing::Test {
protected:
    void SetUp() override {
        root_ = fs::temp_directory_path() /
                ("nightcap-launch-" + std::to_string(::testing::UnitTest::GetInstance()->random_seed()) + "-" +
                 ::testing::UnitTest::GetInstance()->current_test_info()->name());
        fs::remove_all(root_);
        fs::create_directories(root_);
    }
    void TearDown() override { fs::remove_all(root_); }

    // A stand-in game that writes its arguments, one per line.
    fs::path FakeGame() {
        const fs::path program = root_ / "nightcap";
        std::ofstream(program) << "#!/bin/sh\nfor a in \"$@\"; do echo \"$a\"; done > '" << (root_ / "args").string()
                               << ".tmp' && mv '" << (root_ / "args").string() << ".tmp' '" << (root_ / "args").string()
                               << "'\n";
        fs::permissions(program, fs::perms::owner_all);
        return program;
    }
    std::string Args() {
        std::ifstream in(root_ / "args");
        std::stringstream text;
        text << in.rdbuf();
        return text.str();
    }

    fs::path root_;
};

TEST_F(LaunchControllerTest, PlayAsksForTheGameAndVrAddsTheVrFlag) {
    LaunchController launch(FakeGame());
    launch.set_settle(std::chrono::milliseconds(10));
    QSignalSpy launched(&launch, &LaunchController::launched);

    launch.play(true);
    EXPECT_TRUE(launch.starting());
    ASSERT_TRUE(QTest::qWaitFor([&] { return fs::exists(root_ / "args"); }, 5000));
    EXPECT_EQ(Args(), "--play\n--vr\n");
    ASSERT_TRUE(QTest::qWaitFor([&] { return !launch.starting(); }, 5000));

    fs::remove(root_ / "args");
    launch.play(false);
    ASSERT_TRUE(QTest::qWaitFor([&] { return fs::exists(root_ / "args"); }, 5000));
    EXPECT_EQ(Args(), "--play\n");
    EXPECT_EQ(launched.count(), 2);
    EXPECT_TRUE(launch.error().isEmpty());
}

TEST_F(LaunchControllerTest, PlayStaysOffUntilTheGameIsSeen) {
    LaunchController launch(FakeGame());
    launch.play(false);
    ASSERT_TRUE(launch.starting());
    launch.play(false);
    ASSERT_TRUE(QTest::qWaitFor([&] { return fs::exists(root_ / "args"); }, 5000));
    fs::remove(root_ / "args");
    QTest::qWait(300);
    EXPECT_FALSE(fs::exists(root_ / "args")) << "a second click started a second copy";
    EXPECT_TRUE(launch.starting());
    launch.Settle();
    EXPECT_FALSE(launch.starting());
}

TEST_F(LaunchControllerTest, PlayInVrStartsNothingWithoutARuntime) {
    LaunchController launch(FakeGame());
    launch.SetVrMissing(QStringLiteral("no OpenXR runtime is set up"));
    EXPECT_FALSE(launch.vrReady());
    launch.play(true);
    EXPECT_FALSE(launch.starting());
    launch.SetVrMissing({});
    EXPECT_TRUE(launch.vrReady());
}

TEST_F(LaunchControllerTest, AMissingProgramSaysSoAndStartsNothing) {
    LaunchController launch({});
    QSignalSpy launched(&launch, &LaunchController::launched);
    EXPECT_FALSE(launch.available());
    launch.play(false);
    EXPECT_FALSE(launch.starting());
    EXPECT_FALSE(launch.error().isEmpty());
    EXPECT_EQ(launched.count(), 0);
    launch.dismissError();
    EXPECT_TRUE(launch.error().isEmpty());
}

}
}
