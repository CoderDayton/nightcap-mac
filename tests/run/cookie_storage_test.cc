// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "cookie_storage.h"

#include <gtest/gtest.h>
#include <unistd.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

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

}
}
