// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/auth/credential.h"

#include <fcntl.h>
#include <gtest/gtest.h>
#include <sys/file.h>
#include <unistd.h>

#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "fake_keyring.h"
#include "nightcap/auth/private_file.h"
#include "fixtures.h"

namespace nightcap::auth {
namespace {

namespace fs = std::filesystem;
using testing::cookie_item;
using testing::FakeKeyring;
using testing::put;
using testing::slurp;
using testing::TempDir;

constexpr fs::perms kPrivate = fs::perms::owner_read | fs::perms::owner_write;
constexpr const char* kFallback =
    "The keyring is unavailable, so the Roblox session is saved in Nightcap's private file instead.";

std::vector<std::string>& shown() {
    static std::vector<std::string> messages;
    return messages;
}

class Credential : public ::testing::Test {
protected:
    void SetUp() override {
        ASSERT_FALSE(dir_.path().empty());
        file_ = dir_.path() / "auth" / "roblox.cookie";
        key_ = file_.string();
        shown().clear();
        testing::reset_warning_state();
        set_warning_handler([](std::string_view message) { shown().emplace_back(message); });
    }
    void TearDown() override { set_warning_handler(nullptr); }

    CredentialStore store(bool use_keyring) { return CredentialStore({file_, use_keyring, fake_}); }
    std::optional<std::string> loaded(CredentialStore& credential) {
        Result<std::optional<std::string>> value = credential.load();
        EXPECT_TRUE(value) << value.error().message;
        return value ? *value : std::nullopt;
    }

    TempDir dir_;
    fs::path file_;
    std::string key_;
    std::shared_ptr<FakeKeyring> fake_ = std::make_shared<FakeKeyring>();
};

TEST_F(Credential, NothingSavedLoadsAsNothing) {
    CredentialStore credential = store(true);
    EXPECT_EQ(loaded(credential), std::nullopt);
    CredentialStore file_only = store(false);
    EXPECT_EQ(loaded(file_only), std::nullopt);
    EXPECT_FALSE(fs::exists(file_));
    EXPECT_EQ(fake_->prompts, 0);
}

TEST_F(Credential, TheFileWinsOverTheKeyring) {
    put(file_, ".ROBLOSECURITY=from-file\n", kPrivate);
    fake_->items[cookie_item(key_)] = ".ROBLOSECURITY=from-keyring";
    CredentialStore credential = store(true);
    EXPECT_EQ(loaded(credential), "from-file");
    EXPECT_EQ(fake_->lookups, 0);
}

TEST_F(Credential, TheKeyringIsReadWhenTheFileIsMissing) {
    fake_->items[cookie_item(key_)] = ".ROBLOSECURITY=from-keyring";
    CredentialStore with = store(true);
    EXPECT_EQ(loaded(with), "from-keyring");
    EXPECT_EQ(fake_->items.size(), 1u);
    EXPECT_FALSE(fs::exists(file_));
}

// Turning the keyring off, or its default changing, keeps the sign-in.
TEST_F(Credential, WithTheKeyringOffItsSignInMovesIntoTheFile) {
    fake_->items[cookie_item(key_)] = ".ROBLOSECURITY=from-keyring";
    CredentialStore credential = store(false);
    EXPECT_EQ(loaded(credential), "from-keyring");
    EXPECT_EQ(slurp(file_), ".ROBLOSECURITY=from-keyring\n");
    EXPECT_TRUE(fake_->items.empty());
    const int calls = fake_->calls();
    CredentialStore next_start = store(false);
    EXPECT_EQ(loaded(next_start), "from-keyring");
    EXPECT_EQ(fake_->calls(), calls);
    EXPECT_TRUE(shown().empty());
}

TEST_F(Credential, WithTheKeyringOffALockedSignInIsLeftWithoutAPrompt) {
    fake_->items[cookie_item(key_)] = ".ROBLOSECURITY=from-keyring";
    fake_->locked_items.insert(cookie_item(key_));
    CredentialStore credential = store(false);
    EXPECT_EQ(loaded(credential), std::nullopt);
    EXPECT_EQ(fake_->prompts, 0);
    EXPECT_EQ(fake_->lookups, 0);
    EXPECT_EQ(fake_->items.size(), 1u);
    EXPECT_FALSE(fs::exists(file_));
    EXPECT_TRUE(shown().empty());
}

TEST_F(Credential, WithTheKeyringOffAKeyringErrorLoadsAsNothing) {
    fake_->items[cookie_item(key_)] = ".ROBLOSECURITY=from-keyring";
    fake_->fail_lookup = true;
    CredentialStore credential = store(false);
    EXPECT_EQ(loaded(credential), std::nullopt);
    EXPECT_TRUE(shown().empty());
}

TEST_F(Credential, TheKeyIsTheNormalAbsolutePath) {
    CredentialStore credential({dir_.path() / "auth" / "x" / ".." / "roblox.cookie", true, fake_});
    ASSERT_TRUE(credential.save("v"));
    EXPECT_EQ(fake_->items.count(cookie_item(key_)), 1u);
    EXPECT_EQ(fake_->last_label, "Nightcap Roblox session");
}

TEST_F(Credential, PrefixAndTerminatorsAreStripped) {
    CredentialStore credential = store(false);
    const std::vector<std::pair<std::string, std::optional<std::string>>> cases{
        {".ROBLOSECURITY=abc\n", "abc"},
        {"abc", "abc"},
        {".ROBLOSECURITY=abc; path=/\n", "abc"},
        {".ROBLOSECURITY=abc\r\n", "abc"},
        {"abc\nsecond", "abc"},
        {".ROBLOSECURITY=\n", std::nullopt},
        {";abc", std::nullopt},
        {"\n", std::nullopt},
    };
    for (const auto& [text, expected] : cases) {
        put(file_, text, kPrivate);
        EXPECT_EQ(loaded(credential), expected) << text;
    }
    fs::remove(file_);
    fake_->items[cookie_item(key_)] = ".ROBLOSECURITY=kr;x";
    CredentialStore keyring = store(true);
    EXPECT_EQ(loaded(keyring), "kr");
}

TEST_F(Credential, AnUnsafeFileIsALoadError) {
    put(file_, ".ROBLOSECURITY=abc\n", kPrivate | fs::perms::group_read);
    CredentialStore credential = store(true);
    EXPECT_FALSE(credential.load());
}

TEST_F(Credential, AKeyringErrorIsALoadError) {
    fake_->fail_lookup = true;
    CredentialStore credential = store(true);
    EXPECT_FALSE(credential.load());
}

TEST_F(Credential, ALockedKeyringIsExplained) {
    fake_->items[cookie_item(key_)] = ".ROBLOSECURITY=from-keyring";
    fake_->locked_items.insert(cookie_item(key_));
    CredentialStore credential({file_, true, make_timed_keyring(fake_, std::chrono::seconds(5))});
    EXPECT_FALSE(credential.load());
    ASSERT_EQ(shown().size(), 1u);
    EXPECT_NE(shown()[0].find("keyring is locked"), std::string::npos) << shown()[0];
}

TEST_F(Credential, SaveWritesTheFileWhenTheKeyringIsOff) {
    CredentialStore credential = store(false);
    ASSERT_TRUE(credential.save("_|token"));
    EXPECT_EQ(slurp(file_), ".ROBLOSECURITY=_|token\n");
    ASSERT_TRUE(credential.save(".ROBLOSECURITY=_|other"));
    EXPECT_EQ(slurp(file_), ".ROBLOSECURITY=_|other\n");
    EXPECT_EQ(fake_->calls(), 0);
    EXPECT_TRUE(shown().empty());
}

TEST_F(Credential, SaveRejectsBadValues) {
    CredentialStore credential = store(false);
    for (const std::string& bad :
         {std::string(), std::string(".ROBLOSECURITY="), std::string("a;b"), std::string("a b"), std::string("a\nb"),
          std::string("a\x7f"), std::string("caf\xc3\xa9"), std::string(kPrivateFileLimit + 1, 'a')}) {
        EXPECT_FALSE(credential.save(bad)) << bad.size();
    }
    EXPECT_FALSE(fs::exists(file_));
}

TEST_F(Credential, SaveGoesToTheKeyring) {
    CredentialStore credential = store(true);
    ASSERT_TRUE(credential.save("_|token"));
    EXPECT_EQ(fake_->items[cookie_item(key_)], ".ROBLOSECURITY=_|token");
    EXPECT_FALSE(fs::exists(file_));
    EXPECT_EQ(loaded(credential), "_|token");
    EXPECT_TRUE(shown().empty());
}

TEST_F(Credential, SavingMovesAnOldFileIntoTheKeyring) {
    put(file_, ".ROBLOSECURITY=old\n", kPrivate);
    CredentialStore credential = store(true);
    ASSERT_TRUE(credential.save("new"));
    EXPECT_EQ(fake_->items[cookie_item(key_)], ".ROBLOSECURITY=new");
    EXPECT_FALSE(fs::exists(file_));
}

TEST_F(Credential, AFileChangedDuringTheMoveIsKept) {
    put(file_, ".ROBLOSECURITY=old\n", kPrivate);
    fake_->on_store = [this] { ASSERT_TRUE(write_private_file(file_, ".ROBLOSECURITY=changed\n")); };
    CredentialStore credential = store(true);
    EXPECT_FALSE(credential.save("new"));
    EXPECT_EQ(slurp(file_), ".ROBLOSECURITY=changed\n");
    ASSERT_EQ(shown().size(), 1u);
    EXPECT_EQ(shown()[0], "The Roblox session is in the keyring, but the old sign-in file could not be removed.");
}

TEST_F(Credential, AnUnsafeFileStopsTheSave) {
    put(file_, ".ROBLOSECURITY=old\n", kPrivate | fs::perms::others_read);
    CredentialStore credential = store(true);
    EXPECT_FALSE(credential.save("new"));
    EXPECT_EQ(fake_->stores, 0);
    ASSERT_EQ(shown().size(), 1u);
    EXPECT_EQ(shown()[0], "The Roblox session could not be saved: the saved sign-in file is unsafe or unreadable.");
}

TEST_F(Credential, AFailingKeyringFallsBackToTheFileAndStaysOff) {
    fake_->fail_store = true;
    CredentialStore credential = store(true);
    ASSERT_TRUE(credential.save("first"));
    EXPECT_EQ(slurp(file_), ".ROBLOSECURITY=first\n");
    ASSERT_EQ(shown().size(), 1u);
    EXPECT_EQ(shown()[0], kFallback);

    fake_->fail_store = false;
    ASSERT_TRUE(credential.save("second"));
    EXPECT_EQ(fake_->stores, 1);
    EXPECT_EQ(slurp(file_), ".ROBLOSECURITY=second\n");
    EXPECT_TRUE(fake_->items.empty());
    EXPECT_EQ(shown().size(), 1u);
}

TEST_F(Credential, AFailedWriteWarns) {
    fs::create_directories(file_.parent_path());
    const int lock = ::open((file_.parent_path() / ".roblox.cookie.lock").c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    ASSERT_GE(lock, 0);
    ASSERT_EQ(::flock(lock, LOCK_EX | LOCK_NB), 0);
    CredentialStore credential = store(false);
    EXPECT_FALSE(credential.save("v"));
    ::close(lock);
    ASSERT_EQ(shown().size(), 1u);
    EXPECT_EQ(shown()[0], "The Roblox session could not be saved. You may need to sign in again.");
}

TEST_F(Credential, OnlyTheFirstWarningReachesTheHandler) {
    fake_->fail_store = true;
    CredentialStore credential = store(true);
    ASSERT_TRUE(credential.save("a"));
    ASSERT_TRUE(credential.save("b"));
    EXPECT_EQ(shown().size(), 1u);
}

TEST_F(Credential, ClearRemovesBothCopies) {
    put(file_, ".ROBLOSECURITY=old\n", kPrivate);
    fake_->items[cookie_item(key_)] = ".ROBLOSECURITY=kept";
    CredentialStore credential = store(true);
    ASSERT_TRUE(credential.clear());
    EXPECT_FALSE(fs::exists(file_));
    EXPECT_TRUE(fake_->items.empty());
    EXPECT_TRUE(credential.clear());
    EXPECT_EQ(loaded(credential), std::nullopt);
}

TEST_F(Credential, ClearFailsWhenTheKeyringKeepsTheItem) {
    fake_->items[cookie_item(key_)] = ".ROBLOSECURITY=kept";
    fake_->ignore_clear = true;
    CredentialStore credential = store(true);
    EXPECT_FALSE(credential.clear());
    fake_->ignore_clear = false;
    fake_->fail_clear = true;
    CredentialStore failing = store(true);
    EXPECT_FALSE(failing.clear());
}

TEST_F(Credential, TheDesktopKeyringSignInMovesIntoTheFile) {
    if (std::getenv("NIGHTCAP_KEYRING_TEST") == nullptr)
        GTEST_SKIP() << "set NIGHTCAP_KEYRING_TEST=1 to use the desktop keyring";
    CredentialStore on({file_, true, desktop_keyring()});
    ASSERT_TRUE(on.save("_|moved-by-test"));
    ASSERT_FALSE(fs::exists(file_));
    CredentialStore off({file_, false, nullptr});
    EXPECT_EQ(loaded(off), "_|moved-by-test");
    EXPECT_EQ(slurp(file_), ".ROBLOSECURITY=_|moved-by-test\n");
    EXPECT_EQ(desktop_keyring()->lookup(kCookieSchema, key_).value_or("left"), std::nullopt);
    ASSERT_TRUE(off.clear());
}

TEST_F(Credential, ClearWithTheKeyringOffRemovesTheFile) {
    put(file_, ".ROBLOSECURITY=old\n", kPrivate);
    CredentialStore credential = store(false);
    ASSERT_TRUE(credential.clear());
    EXPECT_FALSE(fs::exists(file_));
    EXPECT_EQ(fake_->stores + fake_->prompts, 0);
}

// Otherwise the next start would move it back and sign the user in again.
TEST_F(Credential, SigningOutWithTheKeyringOffRemovesAnUnlockedKeyringCopy) {
    put(file_, ".ROBLOSECURITY=old\n", kPrivate);
    fake_->items[cookie_item(key_)] = ".ROBLOSECURITY=stale";
    CredentialStore credential = store(false);
    ASSERT_TRUE(credential.clear());
    EXPECT_FALSE(fs::exists(file_));
    EXPECT_TRUE(fake_->items.empty());
    EXPECT_EQ(loaded(credential), std::nullopt);

    fake_->items[cookie_item(key_)] = ".ROBLOSECURITY=stale";
    fake_->locked_items.insert(cookie_item(key_));
    ASSERT_TRUE(credential.clear());
    EXPECT_EQ(fake_->prompts, 0);
    EXPECT_EQ(fake_->items.size(), 1u);
}

}
}
