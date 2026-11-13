// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/runtime/roblox_cookie_store.h"

#include <gtest/gtest.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "nightcap/runtime/environment.h"

namespace nightcap::runtime {
namespace {

class TempDirectory final {
 public:
  TempDirectory() {
    static std::atomic<unsigned int> serial{0};
    path_ = std::filesystem::temp_directory_path() /
            ("nightcap-cookie-store-" + std::to_string(getpid()) + "-" + std::to_string(serial.fetch_add(1)));
    std::filesystem::create_directories(path_);
  }
  ~TempDirectory() {
    std::error_code error;
    std::filesystem::remove_all(path_, error);
  }
  const std::filesystem::path& path() const { return path_; }

 private:
  std::filesystem::path path_;
};

bool WriteFile(const std::filesystem::path& path, const std::string& contents) {
  std::error_code error;
  std::filesystem::create_directories(path.parent_path(), error);
  if (error || chmod(path.parent_path().c_str(), S_IRWXU) != 0) return false;
  std::ofstream stream(path, std::ios::binary | std::ios::trunc);
  stream << contents;
  stream.close();
  return stream.good() && chmod(path.c_str(), S_IRUSR | S_IWUSR) == 0;
}

std::string ReadFile(const std::filesystem::path& path) {
  std::ifstream input(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

class MapEnvironment final : public Environment {
 public:
  void Set(std::string name, std::string value) { values_[std::move(name)] = std::move(value); }
  std::optional<std::string> Get(std::string_view name) const override {
    const auto it = values_.find(name);
    return it == values_.end() ? std::nullopt : std::optional<std::string>(it->second);
  }

 private:
  std::map<std::string, std::string, std::less<>> values_;
};

class ScopedProcessEnvironment {
 public:
  void Set(const char* name, const std::string& value) {
    if (!previous_.contains(name)) {
      const char* old = std::getenv(name);
      previous_[name] = old == nullptr ? std::nullopt : std::optional<std::string>(old);
    }
    ASSERT_EQ(setenv(name, value.c_str(), 1), 0);
  }
  ~ScopedProcessEnvironment() {
    for (const auto& [name, value] : previous_) {
      if (value) setenv(name.c_str(), value->c_str(), 1);
      else unsetenv(name.c_str());
    }
  }

 private:
  std::map<std::string, std::optional<std::string>> previous_;
};

class MemorySecretStore final : public RobloxSecretStore {
 public:
  StoredCookie Load(const std::filesystem::path& profile) override {
    if (!available) return RobloxSecretStore::Load(profile);
    const auto item = cookies.find(profile);
    return item == cookies.end() ? StoredCookie{StoredCookieStatus::kMissing, {}, {}, true}
                                 : StoredCookie{StoredCookieStatus::kFound, item->second, {}, true};
  }
  bool Store(const std::filesystem::path& profile, const std::string& cookie) override {
    if (before_store) before_store();
    if (!available) return false;
    cookies[profile] = cookie;
    return true;
  }
  bool Clear(const std::filesystem::path& profile) override {
    if (!available) return false;
    cookies.erase(profile);
    return true;
  }
  void Warn(std::string_view message) override { warnings.emplace_back(message); }

  bool available = true;
  std::map<std::filesystem::path, std::string> cookies;
  std::vector<std::string> warnings;
  std::function<void()> before_store;
};

std::shared_ptr<RobloxSecretStore> OpenKeyringStore() {
  MapEnvironment environment;
  environment.Set("NIGHTCAP_USE_LIBSECRET", "1");
  return OpenRobloxSecretStore(environment);
}

TEST(RobloxCookieStoreTest, DefaultStorageIsAPrivateFile) {
  TempDirectory directory;
  const auto path = directory.path() / "auth/roblox.cookie";
  const auto secrets = OpenRobloxSecretStore(MapEnvironment());
  EXPECT_FALSE(secrets->enabled());
  ASSERT_TRUE(PersistRobloxCookie(path, "_|file-default", secrets));
  EXPECT_EQ(ReadFile(path), ".ROBLOSECURITY=_|file-default\n");
  struct stat metadata{};
  ASSERT_EQ(stat(path.c_str(), &metadata), 0);
  EXPECT_EQ(metadata.st_mode & 0777, 0600U);
  const auto loaded = LoadManagedRobloxCookie(path, *secrets);
  EXPECT_EQ(loaded.status, StoredCookieStatus::kFound);
  EXPECT_FALSE(loaded.from_secret_store);
  EXPECT_EQ(loaded.value, ".ROBLOSECURITY=_|file-default\n");
}

TEST(RobloxCookieStoreTest, RejectsCookiesThatCouldBreakTheHeader) {
  TempDirectory directory;
  const auto path = directory.path() / "auth/roblox.cookie";
  auto secrets = std::make_shared<MemorySecretStore>();
  for (const char* bad : {"", ".ROBLOSECURITY=", "a b", "a;b", "a\nb"}) {
    EXPECT_FALSE(PersistRobloxCookie(path, bad, secrets)) << bad;
  }
  EXPECT_FALSE(std::filesystem::exists(path));
  EXPECT_TRUE(secrets->cookies.empty());
}

TEST(RobloxCookieStoreTest, KeyringRequiresTheOptIn) {
  EXPECT_FALSE(OpenRobloxSecretStore(MapEnvironment())->enabled());
  EXPECT_TRUE(OpenKeyringStore()->enabled());
}

TEST(RobloxCookieStoreTest, MovesTheFileCookieIntoTheKeyring) {
  TempDirectory directory;
  const auto path = directory.path() / "auth/roblox.cookie";
  const std::string cookie = ".ROBLOSECURITY=_|migration";
  ASSERT_TRUE(WriteFile(path, cookie + "\n"));
  auto secrets = std::make_shared<MemorySecretStore>();
  ASSERT_TRUE(PersistRobloxCookie(path, cookie, secrets));
  EXPECT_EQ(secrets->cookies[path], cookie);
  EXPECT_FALSE(std::filesystem::exists(path));
  EXPECT_TRUE(secrets->warnings.empty());
  const auto loaded = LoadManagedRobloxCookie(path, *secrets);
  EXPECT_TRUE(loaded.from_secret_store);
  EXPECT_EQ(loaded.value, cookie);
}

TEST(RobloxCookieStoreTest, FallbackMigratesNewestCookieWhenKeyringReturns) {
  TempDirectory directory;
  const auto path = directory.path() / "auth/roblox.cookie";
  auto secrets = std::make_shared<MemorySecretStore>();
  secrets->cookies[path] = ".ROBLOSECURITY=_|old";
  secrets->available = false;
  ASSERT_TRUE(PersistRobloxCookie(path, "_|new", secrets));
  ASSERT_EQ(secrets->warnings.size(), 1U);
  EXPECT_NE(secrets->warnings[0].find("unencrypted"), std::string::npos);
  struct stat metadata{};
  ASSERT_EQ(stat(path.c_str(), &metadata), 0);
  EXPECT_EQ(metadata.st_mode & 0777, 0600U);
  secrets->available = true;
  auto loaded = LoadManagedRobloxCookie(path, *secrets);
  EXPECT_FALSE(loaded.from_secret_store);
  EXPECT_EQ(loaded.value, ".ROBLOSECURITY=_|new\n");
  ASSERT_TRUE(PersistRobloxCookie(path, "_|new", secrets));
  EXPECT_FALSE(std::filesystem::exists(path));
  EXPECT_EQ(secrets->cookies[path], ".ROBLOSECURITY=_|new");
}

TEST(RobloxCookieStoreTest, FailedMigrationKeepsTheOnlySavedCookie) {
  TempDirectory directory;
  const auto path = directory.path() / "auth/roblox.cookie";
  const std::string cookie = ".ROBLOSECURITY=_|keep";
  ASSERT_TRUE(WriteFile(path, cookie + "\n"));
  auto secrets = std::make_shared<MemorySecretStore>();
  secrets->available = false;
  ASSERT_TRUE(PersistRobloxCookie(path, cookie, secrets));
  EXPECT_EQ(ReadFile(path), cookie + "\n");
  EXPECT_TRUE(secrets->cookies.empty());
  EXPECT_FALSE(secrets->warnings.empty());
}

TEST(RobloxCookieStoreTest, MigrationDoesNotRemoveConcurrentlyReplacedFile) {
  TempDirectory directory;
  const auto path = directory.path() / "auth/roblox.cookie";
  ASSERT_TRUE(WriteFile(path, ".ROBLOSECURITY=_|old\n"));
  auto secrets = std::make_shared<MemorySecretStore>();
  secrets->before_store = [&] { EXPECT_TRUE(WriteFile(path, ".ROBLOSECURITY=_|replacement\n")); };
  EXPECT_FALSE(PersistRobloxCookie(path, "_|old", secrets));
  EXPECT_EQ(ReadFile(path), ".ROBLOSECURITY=_|replacement\n");
  EXPECT_FALSE(secrets->warnings.empty());
}

TEST(RobloxCookieStoreTest, EmptyManagedFileDoesNotHideKeyringCookie) {
  TempDirectory directory;
  const auto path = directory.path() / "auth/roblox.cookie";
  ASSERT_TRUE(WriteFile(path, ""));
  EXPECT_EQ(ReadRobloxCookieFile(path).status, StoredCookieStatus::kMissing);
  MemorySecretStore secrets;
  secrets.cookies[path] = ".ROBLOSECURITY=_|keyring";
  const auto loaded = LoadManagedRobloxCookie(path, secrets);
  EXPECT_EQ(loaded.status, StoredCookieStatus::kFound);
  EXPECT_TRUE(loaded.from_secret_store);
  EXPECT_EQ(loaded.value, ".ROBLOSECURITY=_|keyring");
}

TEST(RobloxCookieStoreTest, RejectsCookieFileWithSharedPermissions) {
  TempDirectory directory;
  const auto path = directory.path() / "auth/roblox.cookie";
  ASSERT_TRUE(WriteFile(path, ".ROBLOSECURITY=_|shared\n"));
  ASSERT_EQ(chmod(path.c_str(), 0644), 0);
  EXPECT_EQ(ReadRobloxCookieFile(path).status, StoredCookieStatus::kUnavailable);
}

TEST(RobloxCookieStoreTest, UnsafePersistenceWarnsAndPreservesFiles) {
  TempDirectory directory;
  const auto protected_file = directory.path() / "protected";
  const auto path = directory.path() / "roblox.cookie";
  ASSERT_TRUE(WriteFile(protected_file, "keep"));
  std::filesystem::create_symlink(protected_file, path);
  auto secrets = std::make_shared<MemorySecretStore>();
  EXPECT_FALSE(PersistRobloxCookie(path, "_|test", secrets));
  EXPECT_EQ(ReadFile(protected_file), "keep");
  EXPECT_TRUE(secrets->cookies.empty());
  EXPECT_FALSE(secrets->warnings.empty());
}

TEST(RobloxCookieStoreTest, MissingHelperIsUnavailable) {
  TempDirectory directory;
  ScopedProcessEnvironment environment;
  environment.Set("NIGHTCAP_COOKIE_HELPER", (directory.path() / "absent").string());
  auto secrets = OpenKeyringStore();
  EXPECT_EQ(secrets->Load(directory.path() / "profile").status, StoredCookieStatus::kUnavailable);
  EXPECT_FALSE(secrets->Store(directory.path() / "profile", "_|test"));
}

TEST(RobloxCookieStoreTest, UnresponsiveHelperIsTerminated) {
  TempDirectory directory;
  const auto helper = directory.path() / "helper";
  ASSERT_TRUE(WriteFile(helper, "#!/bin/sh\nexec sleep 60\n"));
  ASSERT_EQ(chmod(helper.c_str(), 0700), 0);
  ScopedProcessEnvironment environment;
  environment.Set("NIGHTCAP_COOKIE_HELPER", helper.string());
  auto secrets = OpenKeyringStore();
  const auto start = std::chrono::steady_clock::now();
  EXPECT_EQ(secrets->Load(directory.path() / "profile").status, StoredCookieStatus::kUnavailable);
  EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(18));
}

TEST(RobloxCookieStoreTest, LibsecretEncryptedFileRoundTrip) {
#ifndef NIGHTCAP_TEST_COOKIE_HELPER
  GTEST_SKIP() << "the cookie helper was built without libsecret";
#else
  TempDirectory directory;
  ScopedProcessEnvironment environment;
  environment.Set("NIGHTCAP_COOKIE_HELPER", NIGHTCAP_TEST_COOKIE_HELPER);
  environment.Set("SECRET_BACKEND", "file");
  environment.Set("SECRET_FILE_TEST_PATH", (directory.path() / "keyring").string());
  environment.Set("SECRET_FILE_TEST_PASSWORD", "nightcap-isolated-test-password");
  const auto path = directory.path() / "profile/roblox.cookie";
  auto secrets = OpenKeyringStore();
  EXPECT_EQ(secrets->Load(path).status, StoredCookieStatus::kMissing);
  ASSERT_TRUE(secrets->Store(path, ".ROBLOSECURITY=_|isolated-test-cookie"));
  EXPECT_EQ(secrets->Load(path).value, ".ROBLOSECURITY=_|isolated-test-cookie");
  EXPECT_EQ(secrets->Load(directory.path() / "another-profile").status, StoredCookieStatus::kMissing);
  EXPECT_EQ(ReadFile(directory.path() / "keyring").find("isolated-test-cookie"), std::string::npos);
  ASSERT_TRUE(secrets->Clear(path));
  EXPECT_EQ(secrets->Load(path).status, StoredCookieStatus::kMissing);
#endif
}

}
}
