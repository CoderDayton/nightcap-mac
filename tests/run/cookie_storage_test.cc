// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "cookie_storage.h"

#include <gtest/gtest.h>
#include <unistd.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <utility>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "../support/environment.h"
#include "nightcap/auth/cookie_jar.h"

namespace nightcap::run {
namespace {

using darwin::HttpCookie;

class CookieStorageTest : public ::testing::Test {
protected:
    void SetUp() override {
        static std::atomic<unsigned int> serial{0};
        root_ = std::filesystem::temp_directory_path() /
                ("nightcap-cookie-storage-" + std::to_string(getpid()) + "-" + std::to_string(serial.fetch_add(1)));
        jar_ = root_ / "auth/roblox.cookies.json";
        credential_ = root_ / "auth/roblox.cookie";
    }
    void TearDown() override {
        std::error_code error;
        std::filesystem::remove_all(root_, error);
    }
    static std::string read(const std::filesystem::path& path) {
        std::ifstream input(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    }

    std::filesystem::path root_, jar_, credential_;
};

constexpr double kLater = 4102444800;

TEST_F(CookieStorageTest, SignInStaysOutOfTheJarFile) {
    const std::vector<HttpCookie> cookies{
        {".ROBLOSECURITY", "_|secret", ".roblox.com", "/", true, kLater},
        {"RBXEventTrackerV2", "browserid=1", ".roblox.com", "/", false, kLater}};
    write_cookies(jar_, credential_, cookies);
    EXPECT_EQ(read(credential_), ".ROBLOSECURITY=_|secret\n");
    EXPECT_EQ(read(jar_).find("_|secret"), std::string::npos);
    EXPECT_NE(read(jar_).find("browserid=1"), std::string::npos);
    EXPECT_EQ(load_cookies(jar_, credential_), cookies);
}

TEST_F(CookieStorageTest, SignOutRemovesTheSavedSignIn) {
    std::optional<std::string> written;
    write_cookies(jar_, credential_, {{".ROBLOSECURITY", "_|secret", ".roblox.com", "/", true, kLater}}, &written);
    ASSERT_TRUE(std::filesystem::exists(credential_));
    write_cookies(jar_, credential_, {{"other", "1", "www.roblox.com", "/", false, kLater}}, &written);
    EXPECT_FALSE(std::filesystem::exists(credential_));
    EXPECT_EQ(load_cookies(jar_, credential_),
              (std::vector<HttpCookie>{{"other", "1", "www.roblox.com", "/", false, kLater}}));
}

TEST_F(CookieStorageTest, ExpiredCookiesAreNotSaved) {
    write_cookies(jar_, credential_, {{"stale", "1", ".roblox.com", "/", false, 1}});
    EXPECT_TRUE(load_cookies(jar_, credential_).empty());
}

TEST_F(CookieStorageTest, KeepsCookiesForOtherSites) {
    const std::vector<HttpCookie> cookies{{"id", "1", "example.com", "/a", true, kLater}};
    write_cookies(jar_, credential_, cookies);
    EXPECT_EQ(load_cookies(jar_, credential_), cookies);
}

TEST_F(CookieStorageTest, TheLauncherReadsStudiosSignIn) {
    // As Studio's key store saves them: named by the key's path, the user's number on the end.
    const auto studio = [](const std::string& key, std::string value) {
        return HttpCookie{
            "/RobloxStudioAuth/" + key, std::move(value), "www.roblox.com", "/RobloxStudioAuth", false, kLater};
    };
    const auto none = auth::read_studio_sign_in(jar_);
    ASSERT_TRUE(none.has_value());
    EXPECT_FALSE(none->has_value());
    write_cookies(jar_, credential_,
                  {studio(".ROBLOSECURITY7", "_|other"), studio(".ROBLOSECURITY42", "_|mine"), studio("userid", "42")});
    const auto found = auth::read_studio_sign_in(jar_);
    ASSERT_TRUE(found.has_value());
    EXPECT_EQ(*found, "_|mine");
}

std::vector<SignInChange>& seen_changes() {
    static std::vector<SignInChange> changes;
    return changes;
}

HttpCookie sign_in(std::string value) { return {".ROBLOSECURITY", std::move(value), ".roblox.com", "/", true, kLater}; }

TEST_F(CookieStorageTest, ChangesKeepWhatAnotherProcessSaved) {
    const std::vector<HttpCookie> start{sign_in("_|first")};
    write_cookies(jar_, credential_, start);
    const HttpCookie theirs{"theirs", "1", "www.roblox.com", "/", false, kLater};
    const HttpCookie ours{"ours", "1", "www.roblox.com", "/", false, kLater};
    write_cookie_changes(jar_, credential_, start, {sign_in("_|second"), theirs});
    write_cookie_changes(jar_, credential_, start, {sign_in("_|first"), ours});
    EXPECT_EQ(load_cookies(jar_, credential_), (std::vector<HttpCookie>{sign_in("_|second"), theirs, ours}));
}

TEST_F(CookieStorageTest, OnlyTheCurrentSignInCanBeSignedOut) {
    write_cookies(jar_, credential_, {sign_in("_|second")});
    write_cookie_changes(jar_, credential_, {sign_in("_|first")}, {});
    EXPECT_EQ(load_cookies(jar_, credential_), (std::vector<HttpCookie>{sign_in("_|second")}));
    write_cookie_changes(jar_, credential_, {sign_in("_|second")}, {});
    EXPECT_TRUE(load_cookies(jar_, credential_).empty());
    EXPECT_FALSE(std::filesystem::exists(credential_));
}

TEST_F(CookieStorageTest, ChangesSavedAtOnceAllArrive) {
    write_cookies(jar_, credential_, {sign_in("_|first")});
    std::vector<std::thread> savers;
    for (int saver = 0; saver < 4; ++saver) {
        savers.emplace_back([this, saver] {
            std::vector<HttpCookie> held{sign_in("_|first")};
            for (int i = 0; i < 10; ++i) {
                std::vector<HttpCookie> next = held;
                next.push_back(
                    {"c" + std::to_string(saver) + "-" + std::to_string(i), "1", "www.roblox.com", "/", false, kLater});
                write_cookie_changes(jar_, credential_, held, next);
                held = std::move(next);
            }
        });
    }
    for (std::thread& saver : savers) saver.join();
    EXPECT_EQ(load_cookies(jar_, credential_).size(), 41U);
}

// The store the Darwin layer calls, as the client's sign-ins and sign-outs reach it.
class InstalledCookieStorageTest : public CookieStorageTest {
protected:
    void SetUp() override {
        CookieStorageTest::SetUp();
        environment_ = test_support::MapEnvironment(
            {{"HOME", root_.string()},
             {"XDG_CONFIG_HOME", (root_ / "config").string()},
             {"XDG_DATA_HOME", (root_ / "data").string()},
             {"XDG_STATE_HOME", (root_ / "state").string()},
             {"XDG_CACHE_HOME", (root_ / "cache").string()}});
        paths_ = std::make_unique<runtime::Paths>(runtime::Paths::FromEnvironment(environment_));
        seen_changes().clear();
    }
    void TearDown() override {
        set_sign_in_observer(nullptr);
        flush_cookie_storage();
        CookieStorageTest::TearDown();
    }
    // Saved by an earlier run, as the client finds them at start.
    void saved_before(const std::vector<HttpCookie>& cookies) const {
        write_cookies(paths_->cookie_jar_file(), paths_->cookie_file(), cookies);
    }
    std::string saved_sign_in() const {
        for (const HttpCookie& cookie : load_cookies(paths_->cookie_jar_file(), paths_->cookie_file())) {
            if (cookie.name == auth::kSignInCookie) return cookie.value;
        }
        return {};
    }
    // A link is never followed, so the sign-in is there and can't be read, as in a locked keyring.
    void lock_sign_in() const {
        std::filesystem::rename(paths_->cookie_file(), root_ / "aside");
        std::filesystem::create_symlink(root_ / "aside", paths_->cookie_file());
    }
    void unlock_sign_in() const {
        ASSERT_TRUE(std::filesystem::is_symlink(paths_->cookie_file()));
        std::filesystem::rename(root_ / "aside", paths_->cookie_file());
    }
    darwin::CookieStore install(bool shared = false) {
        const darwin::CookieStore store =
            install_cookie_storage(environment_, paths_->cookie_jar_file(), paths_->cookie_file(), shared);
        set_sign_in_observer([](SignInChange change) { seen_changes().push_back(change); });
        return store;
    }

    test_support::MapEnvironment environment_;
    std::unique_ptr<runtime::Paths> paths_;
};

TEST_F(InstalledCookieStorageTest, TellsOfASwitchAndASignOut) {
    saved_before({sign_in("_|first")});
    const darwin::CookieStore store = install();
    ASSERT_EQ(store.load(), (std::vector<HttpCookie>{sign_in("_|first")}));
    store.save({sign_in("_|first")});
    store.save({sign_in("_|second")});
    store.save({});
    EXPECT_EQ(seen_changes(), (std::vector<SignInChange>{SignInChange::kSignedIn, SignInChange::kSignedOut}));
}

TEST_F(InstalledCookieStorageTest, TellsOfTheFirstSignInOfASignedOutStart) {
    const darwin::CookieStore store = install();
    ASSERT_TRUE(store.load().empty());
    store.save({{"RBXEventTrackerV2", "browserid=1", ".roblox.com", "/", false, kLater}});
    store.save({sign_in("_|first")});
    store.save({sign_in("_|second")});
    EXPECT_EQ(seen_changes(), (std::vector<SignInChange>{SignInChange::kFirstSignIn, SignInChange::kSignedIn}));
}

// Studio's files are shared, the Player's aren't.
class LockedSignInTest : public InstalledCookieStorageTest, public ::testing::WithParamInterface<bool> {};

TEST_P(LockedSignInTest, IsKeptForNextTime) {
    saved_before({sign_in("_|first")});
    lock_sign_in();
    const darwin::CookieStore store = install(GetParam());
    ASSERT_TRUE(store.load().empty());
    store.save({{"RBXEventTrackerV2", "browserid=1", ".roblox.com", "/", false, kLater}});
    flush_cookie_storage();
    ASSERT_NO_FATAL_FAILURE(unlock_sign_in());
    EXPECT_EQ(saved_sign_in(), "_|first");
}

TEST_P(LockedSignInTest, IsReplacedByANewOne) {
    saved_before({sign_in("_|first")});
    lock_sign_in();
    const darwin::CookieStore store = install(GetParam());
    ASSERT_TRUE(store.load().empty());
    unlock_sign_in();
    store.save({sign_in("_|second")});
    flush_cookie_storage();
    EXPECT_EQ(saved_sign_in(), "_|second");
    store.save({});
    flush_cookie_storage();
    EXPECT_EQ(saved_sign_in(), "") << "signing out doesn't bring the old one back";
    EXPECT_FALSE(std::filesystem::exists(paths_->cookie_file()));
}

TEST_P(LockedSignInTest, IsRemovedBySigningOutOfIt) {
    saved_before({sign_in("_|first")});
    const darwin::CookieStore store = install(GetParam());
    ASSERT_EQ(store.load().size(), 1U);
    lock_sign_in();
    store.save({});
    flush_cookie_storage();
    EXPECT_FALSE(std::filesystem::is_symlink(paths_->cookie_file()));
    EXPECT_EQ(saved_sign_in(), "");
}

INSTANTIATE_TEST_SUITE_P(Apps, LockedSignInTest, ::testing::Bool(),
                         [](const auto& app) { return std::string(app.param ? "Studio" : "Player"); });

// The sign-in still reaches the disk, so a restart starts as the new account.
TEST_F(InstalledCookieStorageTest, SavesTheNewSignInBeforeARestartReadsIt) {
    saved_before({sign_in("_|first")});
    const darwin::CookieStore store = install();
    (void)store.load();
    store.save({sign_in("_|second")});
    flush_cookie_storage();
    EXPECT_EQ(load_cookies(paths_->cookie_jar_file(), paths_->cookie_file()),
              (std::vector<HttpCookie>{sign_in("_|second")}));
}

}
}
