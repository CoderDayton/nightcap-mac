// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/runtime/support_bundle.h"

#include <gtest/gtest.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace nightcap::runtime {
namespace {

class MapEnvironment final : public Environment {
 public:
  explicit MapEnvironment(std::unordered_map<std::string, std::string> values) : values_(std::move(values)) {}
  std::optional<std::string> Get(std::string_view name) const override {
    const auto found = values_.find(std::string(name));
    return found == values_.end() ? std::nullopt : std::optional<std::string>(found->second);
  }

 private:
  std::unordered_map<std::string, std::string> values_;
};

class TemporaryDirectory final {
 public:
  TemporaryDirectory() {
    char pattern[] = "/tmp/nightcap_support_bundle_XXXXXX";
    const char* created = mkdtemp(pattern);
    if (created != nullptr) root_ = created;
  }
  ~TemporaryDirectory() {
    std::error_code error;
    std::filesystem::remove_all(root_, error);
  }
  const std::filesystem::path& root() const { return root_; }

 private:
  std::filesystem::path root_;
};

std::string ReadFile(const std::filesystem::path& path) {
  std::ifstream input(path);
  std::ostringstream contents;
  contents << input.rdbuf();
  return contents.str();
}

std::vector<std::filesystem::path> Bundles(const std::filesystem::path& output) {
  std::vector<std::filesystem::path> bundles;
  for (const auto& entry : std::filesystem::directory_iterator(output)) {
    if (entry.is_directory()) bundles.push_back(entry.path());
  }
  return bundles;
}

TEST(SupportBundleTest, WritesAPrivateSanitizedBundle) {
  TemporaryDirectory temporary;
  const std::filesystem::path home = temporary.root() / "home" / "private-user";
  const std::filesystem::path data = temporary.root() / "data";
  const std::filesystem::path output = temporary.root() / "support-output";
  const std::filesystem::path log = temporary.root() / "session.log";
  ASSERT_TRUE(std::filesystem::create_directories(data));
  std::ofstream(data / "current.json")
      << R"({"payload_id":"version-2fc79d515be6449d-ff9b","version_name":"0.746.0.7461264",)"
      << R"("macho_uuid":"ff9b7c5cd0cf326294d4584ff97c39ee"})";
  std::ofstream(log) << "  [vulkan] device ready\n"
                     << "Authorization: secret-token\n"
                     << "[nightcap] audio output: Private Headset\n"
                     << "  [window] first Roblox frame presented\n"
                     << "nightcap-run: signal 11, fault address 0x0\n"
                     << "  rip 0x1234  " << home.string() << "/lib.dylib+0x10\n"
                     << "  [window] opened https://example.invalid/private\n"
                     << "  [input] roblox-player:1+gameinfo:ticket\n";
  const MapEnvironment environment({
      {"HOME", home.string()},
      {"NIGHTCAP_DATA_ROOT", data.string()},
      {"NIGHTCAP_STATE_ROOT", (temporary.root() / "state").string()},
      {"NIGHTCAP_SUPPORT_OUTPUT_ROOT", output.string()},
  });
  const Paths paths = Paths::FromEnvironment(environment);
  const SupportBundleCollectionResult result =
      CollectFailureSupportBundle(environment, paths, "launch", "launch-failed", 17, log);
  ASSERT_TRUE(result) << result.error;
  ASSERT_TRUE(result.attempted);
  const std::vector<std::filesystem::path> bundles = Bundles(output);
  ASSERT_EQ(bundles.size(), 1U);
  const std::filesystem::path& bundle = bundles.front();
  EXPECT_TRUE(bundle.filename().string().starts_with("nightcap-support-"));
  struct stat metadata = {};
  ASSERT_EQ(stat(bundle.c_str(), &metadata), 0);
  EXPECT_EQ(metadata.st_mode & 0777, 0700);
  const std::string runtime = ReadFile(bundle / "runtime.txt");
  EXPECT_NE(runtime.find("exit_code=17"), std::string::npos);
  EXPECT_NE(ReadFile(bundle / "payload.txt").find("macho_uuid=ff9b7c5cd0cf326294d4584ff97c39ee"), std::string::npos);
  const std::string recent = ReadFile(bundle / "recent.log");
  EXPECT_NE(recent.find("[vulkan] device ready"), std::string::npos);
  EXPECT_NE(recent.find("first Roblox frame presented"), std::string::npos);
  EXPECT_NE(recent.find("nightcap-run: signal 11"), std::string::npos);
  EXPECT_NE(recent.find("~/lib.dylib"), std::string::npos) << recent;
  for (const std::string_view hidden : {"secret-token", "Private Headset", "example.invalid", "ticket", "private-user"}) {
    EXPECT_EQ(recent.find(hidden), std::string::npos) << hidden;
  }
  for (const std::string_view filename : {"runtime.txt", "payload.txt", "recent.log"}) {
    ASSERT_EQ(stat((bundle / filename).c_str(), &metadata), 0);
    EXPECT_EQ(metadata.st_mode & 0777, 0600);
  }
}

TEST(SupportBundleTest, KeepsTheNewestFive) {
  TemporaryDirectory temporary;
  const std::filesystem::path output = temporary.root() / "support";
  for (int index = 0; index < 7; ++index) {
    const std::filesystem::path old = output / ("nightcap-support-" + std::to_string(index) + "-1");
    ASSERT_TRUE(std::filesystem::create_directories(old));
    std::filesystem::last_write_time(old, std::filesystem::file_time_type::clock::now() - std::chrono::hours(10 - index));
  }
  const MapEnvironment environment({{"HOME", temporary.root().string()}, {"NIGHTCAP_SUPPORT_OUTPUT_ROOT", output.string()}});
  ASSERT_TRUE(CollectFailureSupportBundle(environment, Paths::FromEnvironment(environment), "launch", "launch-failed", 1));
  EXPECT_EQ(Bundles(output).size(), 5U);
  EXPECT_FALSE(std::filesystem::exists(output / "nightcap-support-0-1"));
}

TEST(SupportBundleTest, DisableFlagSkipsCollection) {
  TemporaryDirectory temporary;
  const MapEnvironment environment({{"HOME", temporary.root().string()}, {"NIGHTCAP_DISABLE_SUPPORT_BUNDLE", "1"}});
  const auto result =
      CollectFailureSupportBundle(environment, Paths::FromEnvironment(environment), "launch", "launch-failed", 1);
  EXPECT_TRUE(result) << result.error;
  EXPECT_FALSE(result.attempted);
}

TEST(SupportBundleTest, RejectsUnstructuredReason) {
  TemporaryDirectory temporary;
  const MapEnvironment environment({{"HOME", temporary.root().string()}});
  const auto result = CollectFailureSupportBundle(environment, Paths::FromEnvironment(environment), "launch",
                                                  "cookie=must-not-be-forwarded", 1);
  EXPECT_FALSE(result);
  EXPECT_FALSE(result.attempted);
}

int Watch(const MapEnvironment& environment, const std::string& records) {
  int sockets[2];
  EXPECT_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets), 0);
  EXPECT_EQ(write(sockets[0], records.data(), records.size()), static_cast<ssize_t>(records.size()));
  close(sockets[0]);
  return RunSupportBundleWatcher(environment, sockets[1], {});
}

TEST(SupportBundleTest, WatcherCollectsOnlyAfterACrashOrAFailedExit) {
  TemporaryDirectory temporary;
  const std::filesystem::path output = temporary.root() / "support";
  const MapEnvironment environment({{"HOME", temporary.root().string()}, {"NIGHTCAP_SUPPORT_OUTPUT_ROOT", output.string()}});
  EXPECT_EQ(Watch(environment, ""), 0);
  EXPECT_EQ(Watch(environment, std::string("E\0", 2)), 0);
  EXPECT_EQ(Watch(environment, std::string("S\x0b" "E\0", 4)), 0);
  EXPECT_FALSE(std::filesystem::exists(output));
  EXPECT_EQ(Watch(environment, std::string("E\0" "S\x0b", 4)), 0);
  ASSERT_EQ(Bundles(output).size(), 1U);
  const std::string crash = ReadFile(Bundles(output).front() / "runtime.txt");
  EXPECT_NE(crash.find("reason=crash"), std::string::npos);
  EXPECT_NE(crash.find("exit_code=139"), std::string::npos);
  std::filesystem::remove_all(output);
  EXPECT_EQ(Watch(environment, "E\x03"), 0);
  ASSERT_EQ(Bundles(output).size(), 1U);
  EXPECT_NE(ReadFile(Bundles(output).front() / "runtime.txt").find("exit_code=3"), std::string::npos);
}

}
}
