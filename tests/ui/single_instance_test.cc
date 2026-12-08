// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QTest>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <thread>

#include "app/single_instance.h"
#include "support/environment.h"
#include "support/scratch.h"

namespace nightcap::ui {
namespace {

namespace fs = std::filesystem;
using test_support::MapEnvironment;
using test_support::ScratchDir;
using Role = SingleInstance::Role;

fs::path SocketIn(const ScratchDir& runtime) { return runtime.path() / "nightcap" / "settings-test.sock"; }

TEST(SingleInstanceTest, TheSecondLaunchAsksTheFirstToRaise) {
    const ScratchDir runtime;
    SingleInstance first(SocketIn(runtime));
    ASSERT_EQ(first.Claim(), Role::kFirst);
    first.Watch();
    QStringList tokens;
    QObject::connect(&first, &SingleInstance::raiseRequested, [&](const QString& token) { tokens.append(token); });

    std::atomic<int> role{-1};
    std::thread second([&] {
        SingleInstance other(SocketIn(runtime));
        role = static_cast<int>(other.Claim("token-1"));
    });
    EXPECT_TRUE(QTest::qWaitFor([&] { return role.load() >= 0 && !tokens.isEmpty(); }, 10000));
    second.join();
    EXPECT_EQ(role.load(), static_cast<int>(Role::kSecond));
    EXPECT_EQ(tokens, QStringList{QStringLiteral("token-1")});
}

TEST(SingleInstanceTest, TheSecondLaunchPassesThePageItAskedFor) {
    const ScratchDir runtime;
    SingleInstance first(SocketIn(runtime));
    ASSERT_EQ(first.Claim(), Role::kFirst);
    first.Watch();
    QStringList pages;
    QString token = QStringLiteral("unset");
    QObject::connect(&first, &SingleInstance::raiseRequested, [&](const QString& given, const QString& page) {
        token = given;
        pages.append(page);
    });
    for (const char* page : {"settings", "home", "bogus"}) {
        std::atomic<bool> done{false};
        std::thread second([&] {
            SingleInstance other(SocketIn(runtime));
            (void)other.Claim("token-2", page);
            done = true;
        });
        const auto start = std::chrono::steady_clock::now();
        EXPECT_TRUE(QTest::qWaitFor([&] { return done.load(); }, 10000));
        second.join();
        EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::milliseconds(200))
            << "no wait for a second line";
    }
    EXPECT_EQ(token, QStringLiteral("token-2"));
    EXPECT_EQ(pages, (QStringList{QStringLiteral("settings"), QStringLiteral("home"), QString()}))
        << "an unknown page raises without switching";
}

TEST(SingleInstanceTest, TheSecondLaunchHandsOverAWaitingJoin) {
    const ScratchDir runtime;
    SingleInstance first(SocketIn(runtime));
    ASSERT_EQ(first.Claim(), Role::kFirst);
    first.Watch();
    std::vector<QStringList> joins;
    int raises = 0;
    QObject::connect(&first, &SingleInstance::raiseRequested, [&] { ++raises; });
    QObject::connect(&first, &SingleInstance::joinRequested, [&](const QStringList& join) { joins.push_back(join); });
    const std::string link = "roblox-player:1+launchmode:play+gameinfo:" + std::string(3000, 'x');
    for (const std::string& join : {link + "\n--vr", std::string()}) {
        std::atomic<bool> done{false};
        std::thread second([&] {
            SingleInstance other(SocketIn(runtime));
            (void)other.Claim("token-3", "home", join);
            done = true;
        });
        EXPECT_TRUE(QTest::qWaitFor([&] { return done.load() && raises > 0; }, 10000));
        second.join();
        raises = 0;
    }
    ASSERT_EQ(joins.size(), 1u) << "a launch without a join hands none over";
    EXPECT_EQ(joins[0], (QStringList{QString::fromStdString(link), QStringLiteral("--vr")}));
}

TEST(SingleInstanceTest, ALaunchWithoutATokenStillRaises) {
    const ScratchDir runtime;
    SingleInstance first(SocketIn(runtime));
    ASSERT_EQ(first.Claim(), Role::kFirst);
    first.Watch();
    int raised = 0;
    QString token = QStringLiteral("unset");
    QObject::connect(&first, &SingleInstance::raiseRequested, [&](const QString& given) {
        ++raised;
        token = given;
    });
    std::atomic<bool> done{false};
    std::thread second([&] {
        SingleInstance other(SocketIn(runtime));
        (void)other.Claim();
        done = true;
    });
    EXPECT_TRUE(QTest::qWaitFor([&] { return done.load() && raised == 1; }, 10000));
    second.join();
    EXPECT_TRUE(token.isEmpty());
}

TEST(SingleInstanceTest, TheNextLaunchIsFirstOnceTheWindowIsGone) {
    const ScratchDir runtime;
    {
        SingleInstance first(SocketIn(runtime));
        ASSERT_EQ(first.Claim(), Role::kFirst);
        EXPECT_TRUE(fs::exists(SocketIn(runtime)));
    }
    EXPECT_FALSE(fs::exists(SocketIn(runtime)));
    SingleInstance next(SocketIn(runtime));
    EXPECT_EQ(next.Claim(), Role::kFirst);
    EXPECT_EQ(next.Claim(), Role::kFirst);
}

TEST(SingleInstanceTest, DoesWithoutASocketWhenTheFolderIsNotPrivate) {
    const ScratchDir runtime;
    fs::create_directory(runtime.path() / "nightcap");
    fs::permissions(runtime.path() / "nightcap", fs::perms::owner_all | fs::perms::group_all | fs::perms::others_read);
    SingleInstance shared(SocketIn(runtime));
    EXPECT_EQ(shared.Claim(), Role::kUnavailable);
    SingleInstance none{fs::path()};
    EXPECT_EQ(none.Claim(), Role::kUnavailable);
    SingleInstance longer(runtime.path() / std::string(120, 'x') / "settings.sock");
    EXPECT_EQ(longer.Claim(), Role::kUnavailable);
}

TEST(SingleInstanceTest, TheSocketIsPerConfigFolderInThePrivateRuntimeDir) {
    const ScratchDir runtime;
    const MapEnvironment plain({{"XDG_RUNTIME_DIR", runtime.path().string()}});
    const fs::path one = SingleInstance::SocketFor(plain, "/home/a/.config/nightcap");
    const fs::path two = SingleInstance::SocketFor(plain, "/home/b/.config/nightcap");
    EXPECT_EQ(one.parent_path(), runtime.path() / "nightcap");
    EXPECT_EQ(one, SingleInstance::SocketFor(plain, "/home/a/.config/nightcap/"));
    EXPECT_NE(one, two);

    const MapEnvironment sandbox({{"XDG_RUNTIME_DIR", runtime.path().string()}, {"FLATPAK_ID", "io.example.App"}});
    EXPECT_EQ(SingleInstance::SocketFor(sandbox, "/c").parent_path(),
              runtime.path() / "app" / "io.example.App" / "nightcap");

    EXPECT_TRUE(SingleInstance::SocketFor(MapEnvironment(), "/c").empty());
    EXPECT_TRUE(SingleInstance::SocketFor(MapEnvironment({{"XDG_RUNTIME_DIR", "relative"}}), "/c").empty());
    fs::permissions(runtime.path(), fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec);
    EXPECT_TRUE(SingleInstance::SocketFor(plain, "/c").empty());
}

}
}
