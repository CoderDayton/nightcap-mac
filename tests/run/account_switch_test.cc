// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "player/account_switch.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>

namespace nightcap::run {
namespace {

using std::chrono::milliseconds;

TEST(SignInTracker, OnlyRecordsTheFirstCookie) {
    SignInTracker tracker;
    EXPECT_EQ(tracker.update("first"), SignInChange::kNone);
    EXPECT_EQ(tracker.update("first"), SignInChange::kNone);
}

TEST(SignInTracker, SeesASignOut) {
    SignInTracker tracker;
    tracker.update("first");
    EXPECT_EQ(tracker.update(""), SignInChange::kSignedOut);
    EXPECT_EQ(tracker.update(""), SignInChange::kNone);
}

// Started signed out, the first sign-in is the process's first view rebuild.
TEST(SignInTracker, TellsTheFirstSignInOfASignedOutStart) {
    SignInTracker tracker;
    tracker.update("");
    EXPECT_EQ(tracker.update("first"), SignInChange::kFirstSignIn);
    EXPECT_EQ(tracker.update("second"), SignInChange::kSignedIn);
}

TEST(SignInTracker, ASignInAfterASignOutIsNotTheFirst) {
    SignInTracker tracker;
    tracker.update("first");
    tracker.update("");
    EXPECT_EQ(tracker.update("second"), SignInChange::kSignedIn);
}

// A switch and a refreshed cookie look the same here; the saved account tells them apart.
TEST(SignInTracker, SeesAnyNewValue) {
    SignInTracker tracker;
    tracker.update("first");
    EXPECT_EQ(tracker.update("second"), SignInChange::kSignedIn);
    EXPECT_EQ(tracker.update("second"), SignInChange::kNone);
}

class AppStorage : public testing::Test {
protected:
    void SetUp() override {
        dir_ = std::filesystem::temp_directory_path() / ("account_switch_test_" + std::to_string(::getpid()) + "_" +
                                                         testing::UnitTest::GetInstance()->current_test_info()->name());
        std::filesystem::create_directories(dir_);
    }
    void TearDown() override { std::filesystem::remove_all(dir_); }

    void save(const nlohmann::json& storage) const {
        const std::filesystem::path temporary = file().string() + ".tmp";
        std::ofstream(temporary) << storage.dump();
        std::filesystem::rename(temporary, file());
    }
    std::filesystem::path file() const { return dir_ / "appStorage.json"; }

private:
    std::filesystem::path dir_;
};

TEST_F(AppStorage, ReadsTheSignedInAccount) {
    save({{"UserId", "123"}, {"AccountBlob", "blob-a"}, {"Username", "someone"}});
    const std::optional<SavedAccount> account = read_saved_account(file());
    ASSERT_TRUE(account.has_value());
    EXPECT_EQ(account->user_id, "123");
    EXPECT_NE(account->blob, 0U);
}

TEST_F(AppStorage, TellsBlobsApart) {
    save({{"UserId", "123"}, {"AccountBlob", "blob-a"}});
    const auto first = read_saved_account(file());
    save({{"UserId", "123"}, {"AccountBlob", "blob-b"}});
    EXPECT_NE(read_saved_account(file()), first);
}

TEST_F(AppStorage, ReadsNothingFromAMissingOrBrokenFile) {
    EXPECT_FALSE(read_saved_account(file()).has_value());
    std::ofstream(file()) << "{ not json";
    EXPECT_FALSE(read_saved_account(file()).has_value());
}

TEST_F(AppStorage, WaitsForTheClientToSaveTheNewAccount) {
    save({{"UserId", "123"}, {"AccountBlob", "blob-a"}});
    const SavedAccount before = *read_saved_account(file());
    std::thread writer([&] {
        std::this_thread::sleep_for(milliseconds(100));
        save({{"UserId", "456"}, {"AccountBlob", "blob-b"}});
    });
    EXPECT_TRUE(wait_for_new_account(file(), before, milliseconds(3000), milliseconds(10)));
    writer.join();
}

TEST_F(AppStorage, ARefreshedCookieForTheSameAccountTimesOut) {
    save({{"UserId", "123"}, {"AccountBlob", "blob-a"}});
    const SavedAccount before = *read_saved_account(file());
    EXPECT_FALSE(wait_for_new_account(file(), before, milliseconds(100), milliseconds(10)));
}

TEST_F(AppStorage, ASignedOutRecordIsNoNewAccount) {
    save({{"UserId", "123"}, {"AccountBlob", "blob-a"}});
    const SavedAccount before = *read_saved_account(file());
    save({{"UserId", ""}, {"AccountBlob", ""}});
    EXPECT_FALSE(wait_for_new_account(file(), before, milliseconds(100), milliseconds(10)));
}

class Watching : public AppStorage {
protected:
    static constexpr AccountWatchTiming kQuick{
        .wait = milliseconds(300), .check = milliseconds(10), .sign_out_grace = milliseconds(50)};

    std::unique_ptr<AccountWatch> watch(AccountWatchTiming timing = kQuick) {
        return std::make_unique<AccountWatch>(file(), [this] { ++restarts_; }, timing);
    }
    // The restart, if any, runs on the watch's own thread.
    bool restarted_within(milliseconds limit) const {
        const auto deadline = std::chrono::steady_clock::now() + limit;
        while (restarts_ == 0 && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(milliseconds(5));
        return restarts_ > 0;
    }

    std::atomic<int> restarts_{0};
};

TEST_F(Watching, RestartsSignedOutOnceTheGracePasses) {
    save({{"UserId", "123"}, {"AccountBlob", "blob-a"}});
    auto account = watch();
    account->on_change(SignInChange::kSignedOut);
    EXPECT_EQ(restarts_, 0) << "restarted before the grace passed";
    EXPECT_TRUE(restarted_within(milliseconds(2000)));
}

// A switch may clear the old sign-in before it sets the new one.
TEST_F(Watching, TakesASignInWithinTheGraceAsASwitch) {
    save({{"UserId", "123"}, {"AccountBlob", "blob-a"}});
    auto account = watch(
        AccountWatchTiming{.wait = milliseconds(3000), .check = milliseconds(10), .sign_out_grace = milliseconds(50)});
    account->on_change(SignInChange::kSignedOut);
    account->on_change(SignInChange::kSignedIn);
    std::this_thread::sleep_for(milliseconds(200));
    EXPECT_EQ(restarts_, 0) << "restarted signed out, or before the client saved the account";
    save({{"UserId", "456"}, {"AccountBlob", "blob-b"}});
    EXPECT_TRUE(restarted_within(milliseconds(2000)));
    account.reset();
    EXPECT_EQ(restarts_, 1);
}

// The sign-out already rebuilt the view once, so the next rebuild must not happen in this process.
TEST_F(Watching, RestartsAfterASwitchTheClientNeverSaves) {
    save({{"UserId", "123"}, {"AccountBlob", "blob-a"}});
    auto account = watch();
    account->on_change(SignInChange::kSignedOut);
    account->on_change(SignInChange::kSignedIn);
    EXPECT_TRUE(restarted_within(milliseconds(2000)));
}

TEST_F(Watching, RestartsOnceTheClientSavesTheOtherAccount) {
    save({{"UserId", "123"}, {"AccountBlob", "blob-a"}});
    auto account = watch(
        AccountWatchTiming{.wait = milliseconds(3000), .check = milliseconds(10), .sign_out_grace = milliseconds(50)});
    account->on_change(SignInChange::kSignedIn);
    std::this_thread::sleep_for(milliseconds(50));
    EXPECT_EQ(restarts_, 0) << "restarted before the client saved the account";
    save({{"UserId", "456"}, {"AccountBlob", "blob-b"}});
    EXPECT_TRUE(restarted_within(milliseconds(2000)));
}

TEST_F(Watching, KeepsRunningWhenTheSameAccountGetsANewCookie) {
    save({{"UserId", "123"}, {"AccountBlob", "blob-a"}});
    auto account = watch();
    account->on_change(SignInChange::kSignedIn);
    account.reset();
    EXPECT_EQ(restarts_, 0);
}

// A refresh must not leave the watch deaf: the account it then switches to still restarts.
TEST_F(Watching, StillSeesASwitchAfterARefresh) {
    save({{"UserId", "123"}, {"AccountBlob", "blob-a"}});
    auto account = watch(
        AccountWatchTiming{.wait = milliseconds(50), .check = milliseconds(10), .sign_out_grace = milliseconds(50)});
    account->on_change(SignInChange::kSignedIn);
    std::this_thread::sleep_for(milliseconds(150));
    save({{"UserId", "456"}, {"AccountBlob", "blob-b"}});
    account->on_change(SignInChange::kSignedIn);
    EXPECT_TRUE(restarted_within(milliseconds(2000)));
}

TEST_F(Watching, LeavesTheFirstSignInAlone) {
    auto account = watch();
    account->on_change(SignInChange::kFirstSignIn);
    save({{"UserId", "123"}, {"AccountBlob", "blob-a"}});
    account.reset();
    EXPECT_EQ(restarts_, 0);
}

TEST_F(Watching, RestartsOnlyOnce) {
    save({{"UserId", "123"}, {"AccountBlob", "blob-a"}});
    auto account = watch();
    account->on_change(SignInChange::kSignedOut);
    account->on_change(SignInChange::kSignedOut);
    save({{"UserId", "456"}, {"AccountBlob", "blob-b"}});
    account->on_change(SignInChange::kSignedIn);
    account.reset();
    EXPECT_EQ(restarts_, 1);
}

}  // namespace
}  // namespace nightcap::run
