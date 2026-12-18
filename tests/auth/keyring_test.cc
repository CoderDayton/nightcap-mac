// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/auth/keyring.h"

#include <gtest/gtest.h>
#include <unistd.h>

#include <chrono>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>

#include "fake_keyring.h"

namespace nightcap::auth {
namespace {

using namespace std::chrono_literals;
using testing::cookie_item;
using testing::FakeKeyring;

TEST(Keyring, SchemaNamesStayFixed) {
    EXPECT_EQ(kCookieSchema.name, "io.github.CoderDayton.nightcap.Cookie");
    EXPECT_EQ(kCookieSchema.attribute, "profile");
    EXPECT_EQ(kKeychainSchema.name, "io.github.CoderDayton.nightcap.Keychain");
    EXPECT_EQ(kKeychainSchema.attribute, "account");
    EXPECT_EQ(kKeyringTimeout, 15s);
    EXPECT_EQ(kUnlockTimeout, 2min);
}

TEST(Keyring, DesktopKeyringIsOneInstance) { EXPECT_EQ(desktop_keyring(), desktop_keyring()); }

TEST(Keyring, TimedKeyringPassesCallsThrough) {
    const auto fake = std::make_shared<FakeKeyring>();
    const auto keyring = make_timed_keyring(fake, 5s);
    const Result<std::optional<std::string>> none = keyring->lookup(kCookieSchema, "k");
    ASSERT_TRUE(none);
    EXPECT_FALSE(none->has_value());
    ASSERT_TRUE(keyring->store(kCookieSchema, "k", "label", "secret"));
    EXPECT_EQ(fake->items[cookie_item("k")], "secret");
    EXPECT_EQ(fake->last_label, "label");
    const Result<std::optional<std::string>> found = keyring->lookup(kCookieSchema, "k");
    ASSERT_TRUE(found);
    EXPECT_EQ(found->value_or(""), "secret");
    EXPECT_EQ(keyring->clear(kCookieSchema, "k").value_or(false), true);
    EXPECT_EQ(keyring->clear(kCookieSchema, "k").value_or(true), false);
}

TEST(Keyring, BackendErrorsPassThroughWithoutDisablingTheKeyring) {
    const auto fake = std::make_shared<FakeKeyring>();
    const auto keyring = make_timed_keyring(fake, 5s);
    fake->fail_lookup = true;
    const Result<std::optional<std::string>> failed = keyring->lookup(kCookieSchema, "k");
    ASSERT_FALSE(failed);
    EXPECT_EQ(failed.error().message, "fake lookup failed");
    fake->fail_lookup = false;
    EXPECT_TRUE(keyring->lookup(kCookieSchema, "k"));
}

TEST(Keyring, AKeyringThatDoesNotAnswerIsGivenUpOnUntilItReturns) {
    const auto fake = std::make_shared<FakeKeyring>();
    const auto keyring = make_timed_keyring(fake, 100ms);
    fake->hold();
    const auto started = std::chrono::steady_clock::now();
    const Result<std::optional<std::string>> stuck = keyring->lookup(kCookieSchema, "k");
    ASSERT_FALSE(stuck);
    EXPECT_EQ(stuck.error().message, "the keyring did not answer");
    EXPECT_LT(std::chrono::steady_clock::now() - started, 5s);

    const auto again = std::chrono::steady_clock::now();
    EXPECT_FALSE(keyring->store(kCookieSchema, "k", "label", "secret"));
    EXPECT_FALSE(keyring->clear(kCookieSchema, "k"));
    EXPECT_LT(std::chrono::steady_clock::now() - again, 50ms);

    fake->release();
    std::this_thread::sleep_for(50ms);
    EXPECT_EQ(fake->calls(), 1);
    EXPECT_TRUE(fake->items.empty());
    EXPECT_TRUE(keyring->lookup(kCookieSchema, "k"));
}

TEST(Keyring, AQueuedCallBehindAStuckOneIsNeverRun) {
    const auto fake = std::make_shared<FakeKeyring>();
    const auto keyring = make_timed_keyring(fake, 300ms);
    fake->hold();
    std::thread first([&] { (void)keyring->lookup(kCookieSchema, "k"); });
    std::this_thread::sleep_for(50ms);
    EXPECT_FALSE(keyring->store(kCookieSchema, "k", "label", "secret"));
    first.join();
    fake->release();
    std::this_thread::sleep_for(50ms);
    EXPECT_EQ(fake->stores, 0);
    EXPECT_TRUE(fake->items.empty());
}

// Typing the keyring password takes longer than the usual wait.
TEST(Keyring, TheUnlockPromptGetsTimeToBeAnswered) {
    const auto fake = std::make_shared<FakeKeyring>();
    const auto keyring = make_timed_keyring(fake, 50ms, 5s);
    fake->items[cookie_item("k")] = "secret";
    fake->locked_items.insert(cookie_item("k"));
    fake->unlock_on_prompt = true;
    fake->prompt_answer = 300ms;
    const Result<std::optional<std::string>> found = keyring->lookup(kCookieSchema, "k");
    ASSERT_TRUE(found) << found.error().message;
    EXPECT_EQ(found->value_or(""), "secret");
    EXPECT_EQ(fake->prompts, 1);
}

TEST(Keyring, AKeyringLeftLockedIsSaidSoAndNotAskedAgain) {
    const auto fake = std::make_shared<FakeKeyring>();
    const auto keyring = make_timed_keyring(fake, 5s, 5s);
    fake->items[cookie_item("k")] = "secret";
    fake->locked_items.insert(cookie_item("k"));
    const Result<std::optional<std::string>> refused = keyring->lookup(kCookieSchema, "k");
    ASSERT_FALSE(refused);
    EXPECT_EQ(refused.error().message, kKeyringLocked);
    const Result<std::optional<std::string>> again = keyring->lookup(kCookieSchema, "other");
    ASSERT_FALSE(again);
    EXPECT_EQ(again.error().message, kKeyringLocked);
    EXPECT_FALSE(keyring->store(kCookieSchema, "k", "label", "new"));
    EXPECT_FALSE(keyring->clear(kCookieSchema, "k"));
    EXPECT_EQ(fake->prompts, 1);
    EXPECT_EQ(fake->stores + fake->clears, 0);
    EXPECT_EQ(fake->items[cookie_item("k")], "secret");
}

TEST(Keyring, AKeychainReadKeepsTheShortWait) {
    const auto fake = std::make_shared<FakeKeyring>();
    const auto keyring = make_timed_keyring(fake, 50ms, 5s);
    fake->items[{kKeychainSchema.name + "/" + kKeychainSchema.attribute, "k"}] = "secret";
    fake->locked_items.insert({kKeychainSchema.name + "/" + kKeychainSchema.attribute, "k"});
    fake->unlock_on_prompt = true;
    fake->prompt_answer = 300ms;
    const auto start = std::chrono::steady_clock::now();
    const Result<std::optional<std::string>> found = keyring->lookup(kKeychainSchema, "k");
    EXPECT_LT(std::chrono::steady_clock::now() - start, 250ms);
    ASSERT_FALSE(found);
    EXPECT_EQ(found.error().message, kKeyringLocked);
    std::this_thread::sleep_for(400ms);
}

TEST(Keyring, AnUnlockedKeyringNeverPrompts) {
    const auto fake = std::make_shared<FakeKeyring>();
    const auto keyring = make_timed_keyring(fake, 5s, 5s);
    fake->items[cookie_item("k")] = "secret";
    EXPECT_EQ(keyring->lookup(kCookieSchema, "k").value_or(std::nullopt), "secret");
    EXPECT_EQ(keyring->lookup(kCookieSchema, "none").value_or("x"), std::nullopt);
    EXPECT_EQ(fake->prompts, 0);
}

TEST(Keyring, BuiltWithoutLibsecretEveryCallFails) {
    if (keyring_built()) GTEST_SKIP() << "built with libsecret";
    const Result<std::optional<std::string>> found = desktop_keyring()->lookup(kCookieSchema, "k");
    ASSERT_FALSE(found);
    EXPECT_EQ(found.error().message, "built without libsecret");
    EXPECT_FALSE(desktop_keyring()->store(kCookieSchema, "k", "l", "s"));
    EXPECT_FALSE(desktop_keyring()->clear(kCookieSchema, "k"));
}

TEST(Keyring, TheDesktopKeyringStoresAndClears) {
    if (std::getenv("NIGHTCAP_KEYRING_TEST") == nullptr)
        GTEST_SKIP() << "set NIGHTCAP_KEYRING_TEST=1 to use the desktop keyring";
    ASSERT_TRUE(keyring_built());
    const std::string key = "/nightcap-auth-test/" + std::to_string(::getpid());
    const auto keyring = desktop_keyring();
    ASSERT_TRUE(keyring->store(kCookieSchema, key, "Nightcap test item", "secret value"));
    const Result<std::optional<std::string>> found = keyring->lookup(kCookieSchema, key);
    ASSERT_TRUE(found) << found.error().message;
    EXPECT_EQ(found->value_or(""), "secret value");
    const Result<bool> locked = keyring->locked(kCookieSchema, key);
    ASSERT_TRUE(locked) << locked.error().message;
    EXPECT_FALSE(*locked);
    EXPECT_EQ(keyring->clear(kCookieSchema, key).value_or(false), true);
    const Result<std::optional<std::string>> gone = keyring->lookup(kCookieSchema, key);
    ASSERT_TRUE(gone);
    EXPECT_FALSE(gone->has_value());
}

}
}
