// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/runtime/payload_update_preflight.h"

#include <fcntl.h>
#include <gtest/gtest.h>
#include <signal.h>
#include <sys/resource.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#ifndef NIGHTCAP_TEST_UPDATE_HELPER
#error "NIGHTCAP_TEST_UPDATE_HELPER is required"
#endif

#ifndef NIGHTCAP_TEST_PROGRESS_HELPER
#error "NIGHTCAP_TEST_PROGRESS_HELPER is required"
#endif

namespace nightcap::runtime {
namespace {

class MapEnvironment final : public Environment {
 public:
  explicit MapEnvironment(std::unordered_map<std::string, std::string> values)
      : values_(std::move(values)) {}

  std::optional<std::string> Get(std::string_view name) const override {
    const auto found = values_.find(std::string(name));
    return found == values_.end() ? std::nullopt
                                  : std::optional<std::string>(found->second);
  }

 private:
  std::unordered_map<std::string, std::string> values_;
};

class TemporaryDirectory final {
 public:
  TemporaryDirectory() {
    char pattern[] = "/tmp/nightcap_update_preflight_XXXXXX";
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

class ScopedVariable final {
 public:
  ScopedVariable(const char* name, const std::string& value) : name_(name) {
    const char* previous = std::getenv(name);
    if (previous != nullptr) previous_ = previous;
    EXPECT_EQ(setenv(name, value.c_str(), 1), 0);
  }

  ~ScopedVariable() {
    if (previous_.has_value()) {
      (void)setenv(name_.c_str(), previous_->c_str(), 1);
    } else {
      (void)unsetenv(name_.c_str());
    }
  }

 private:
  std::string name_;
  std::optional<std::string> previous_;
};

class ReservedDescriptors final {
 public:
  explicit ReservedDescriptors(int first_available) {
    while (true) {
      const int descriptor = open("/dev/null", O_RDONLY | O_CLOEXEC);
      if (descriptor < 0) break;
      if (descriptor >= first_available) {
        close(descriptor);
        break;
      }
      descriptors_.push_back(descriptor);
    }
  }

  ~ReservedDescriptors() {
    for (const int descriptor : descriptors_) close(descriptor);
  }

 private:
  std::vector<int> descriptors_;
};

std::vector<std::string> ReadLines(const std::filesystem::path& path) {
  std::ifstream input(path);
  std::vector<std::string> lines;
  for (std::string line; std::getline(input, line);) lines.push_back(line);
  return lines;
}

MapEnvironment NativeEnvironment(
    std::unordered_map<std::string, std::string> additions = {}) {
  additions["NIGHTCAP_UPDATE_HELPER"] = NIGHTCAP_TEST_UPDATE_HELPER;
  return MapEnvironment(std::move(additions));
}

TEST(BackgroundPayloadUpdateTest, DownloadsWithoutActivatingAndStopsItsChild) {
  TemporaryDirectory temporary;
  const auto capture = temporary.root() / "argument";
  ScopedVariable captured("NIGHTCAP_TEST_UPDATE_ARGUMENT_CAPTURE",
                          capture.string());
  ScopedVariable delay("NIGHTCAP_TEST_UPDATE_SLEEP_MS", "5000");
  const auto environment = NativeEnvironment();
  BackgroundPayloadUpdate update;
  update.Start(environment, Paths::FromEnvironment(environment),
               std::chrono::milliseconds(10));
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(3);
  while (ReadLines(capture).empty() &&
         std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  EXPECT_EQ(ReadLines(capture), std::vector<std::string>{"--download-only"});
  const auto before = std::chrono::steady_clock::now();
  update.Stop();
  EXPECT_LT(std::chrono::steady_clock::now() - before, std::chrono::seconds(1));
}

TEST(BackgroundPayloadUpdateTest, StopsAChildThatInheritedAnIgnoredSigterm) {
  TemporaryDirectory temporary;
  const auto capture = temporary.root() / "argument";
  ScopedVariable captured("NIGHTCAP_TEST_UPDATE_ARGUMENT_CAPTURE",
                          capture.string());
  ScopedVariable delay("NIGHTCAP_TEST_UPDATE_SLEEP_MS", "5000");
  const auto environment = NativeEnvironment();
  const auto previous = std::signal(SIGTERM, SIG_IGN);
  BackgroundPayloadUpdate update;
  update.Start(environment, Paths::FromEnvironment(environment),
               std::chrono::milliseconds(10));
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(3);
  while (ReadLines(capture).empty() &&
         std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  const auto before = std::chrono::steady_clock::now();
  update.Stop();
  std::signal(SIGTERM, previous);
  EXPECT_LT(std::chrono::steady_clock::now() - before, std::chrono::seconds(1));
}

// The updater uses it to end itself if Nightcap crashes.
TEST(BackgroundPayloadUpdateTest, TellsTheUpdaterWhichProcessStartedIt) {
  TemporaryDirectory temporary;
  const auto capture = temporary.root() / "parent";
  ScopedVariable captured("NIGHTCAP_TEST_UPDATE_PARENT_CAPTURE",
                          capture.string());
  const auto environment = NativeEnvironment();
  BackgroundPayloadUpdate update;
  update.Start(environment, Paths::FromEnvironment(environment),
               std::chrono::milliseconds(10));
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(3);
  while (ReadLines(capture).empty() &&
         std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  update.Stop();
  EXPECT_EQ(ReadLines(capture),
            std::vector<std::string>{std::to_string(getpid())});
}

TEST(BackgroundPayloadUpdateTest, RunsTheUpdaterAtLowCpuAndDiskPriority) {
  TemporaryDirectory temporary;
  const auto capture = temporary.root() / "priority";
  ScopedVariable captured("NIGHTCAP_TEST_UPDATE_NICE_CAPTURE",
                          capture.string());
  errno = 0;
  const int own_nice = getpriority(PRIO_PROCESS, 0);
  ASSERT_EQ(errno, 0);
  const auto environment = NativeEnvironment();
  BackgroundPayloadUpdate update;
  update.Start(environment, Paths::FromEnvironment(environment),
               std::chrono::milliseconds(10));
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(3);
  while (ReadLines(capture).empty() &&
         std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  update.Stop();
  EXPECT_EQ(ReadLines(capture),
            std::vector<std::string>{std::to_string(std::min(own_nice + 10, 19)) +
                                     " " + std::to_string((2 << 13) | 7)});
  errno = 0;
  EXPECT_EQ(getpriority(PRIO_PROCESS, 0), own_nice);
}

void WriteActivePayload(const std::filesystem::path& data_home,
                        const std::string& version_name) {
  const auto root = data_home / "nightcap";
  std::filesystem::create_directories(root);
  std::ofstream(root / "current.json")
      << R"({"schema_version":1,"version_name":")" << version_name << R"("})";
}

TEST(ActiveClientExecutableTest, FindsTheCurrentPayloadsExecutable) {
  TemporaryDirectory temporary;
  const auto environment =
      NativeEnvironment({{"NIGHTCAP_DATA_ROOT", temporary.root().string()}});
  const Paths paths = Paths::FromEnvironment(environment);
  EXPECT_TRUE(ActiveClientExecutable(paths).empty());

  const std::string id = "version-2fc79d515be6449d-" + std::string(32, 'f');
  const auto executable = temporary.root() / "payloads" / id /
                          "RobloxPlayer.app/Contents/MacOS/RobloxPlayer";
  std::ofstream(temporary.root() / "current.json")
      << R"({"schema_version":1,"payload_id":")" << id << R"("})";
  EXPECT_TRUE(ActiveClientExecutable(paths).empty());
  std::filesystem::create_directories(executable.parent_path());
  std::ofstream(executable) << "client";
  EXPECT_EQ(ActiveClientExecutable(paths), executable);

  // The id names a folder under payloads/ and nothing else.
  for (const char* bad : {"../outside", "a/b", "", "."}) {
    std::ofstream(temporary.root() / "current.json")
        << R"({"schema_version":1,"payload_id":")" << bad << R"("})";
    EXPECT_TRUE(ActiveClientExecutable(paths).empty()) << bad;
  }
  std::ofstream(temporary.root() / "current.json") << "not json";
  EXPECT_TRUE(ActiveClientExecutable(paths).empty());
}

TEST(BackgroundPayloadUpdateTest, ChecksRightAwayWhenRobloxAsksForAnUpdate) {
  for (const std::string answer : {"Required", "Recommended"}) {
    TemporaryDirectory temporary;
    WriteActivePayload(temporary.root(), "0.746.0.7461264");
    const auto capture = temporary.root() / "argument";
    ScopedVariable captured("NIGHTCAP_TEST_UPDATE_ARGUMENT_CAPTURE",
                            capture.string());
    const auto environment =
        NativeEnvironment({{"XDG_DATA_HOME", temporary.root().string()}});
    std::string asked;
    BackgroundPayloadUpdate update;
    update.Start(environment, Paths::FromEnvironment(environment),
                 std::chrono::minutes(30),
                 [&asked, answer](const std::string& version,
                                  const std::atomic<bool>*) {
                   asked = version;
                   return answer;
                 });
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (ReadLines(capture).empty() &&
           std::chrono::steady_clock::now() < deadline) {
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    update.Stop();
    EXPECT_EQ(asked, "0.746.0.7461264") << answer;
    EXPECT_EQ(ReadLines(capture), std::vector<std::string>{"--download-only"})
        << answer;
  }
}

TEST(BackgroundPayloadUpdateTest, KeepsTheTimerWhenRobloxHasNoUpdate) {
  for (const std::string answer : {"None", ""}) {
    TemporaryDirectory temporary;
    WriteActivePayload(temporary.root(), "0.746.0.7461264");
    const auto capture = temporary.root() / "argument";
    ScopedVariable captured("NIGHTCAP_TEST_UPDATE_ARGUMENT_CAPTURE",
                            capture.string());
    const auto environment =
        NativeEnvironment({{"XDG_DATA_HOME", temporary.root().string()}});
    std::atomic<bool> asked{false};
    BackgroundPayloadUpdate update;
    update.Start(environment, Paths::FromEnvironment(environment),
                 std::chrono::minutes(30),
                 [&asked, answer](const std::string&, const std::atomic<bool>*) {
                   asked = true;
                   return answer;
                 });
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    const auto before = std::chrono::steady_clock::now();
    update.Stop();
    EXPECT_LT(std::chrono::steady_clock::now() - before, std::chrono::seconds(1));
    EXPECT_TRUE(asked) << answer;
    EXPECT_FALSE(std::filesystem::exists(capture)) << answer;
  }
}

TEST(BackgroundPayloadUpdateTest, StopInterruptsASlowUpgradeQuestion) {
  TemporaryDirectory temporary;
  WriteActivePayload(temporary.root(), "0.746.0.7461264");
  const auto capture = temporary.root() / "argument";
  ScopedVariable captured("NIGHTCAP_TEST_UPDATE_ARGUMENT_CAPTURE",
                          capture.string());
  const auto environment =
      NativeEnvironment({{"XDG_DATA_HOME", temporary.root().string()}});
  std::atomic<bool> asking{false};
  BackgroundPayloadUpdate update;
  update.Start(environment, Paths::FromEnvironment(environment),
               std::chrono::minutes(30),
               [&asking](const std::string&, const std::atomic<bool>* cancel) {
                 asking = true;
                 while (!cancel->load()) {
                   std::this_thread::sleep_for(std::chrono::milliseconds(5));
                 }
                 return std::string("Required");
               });
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(3);
  while (!asking && std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  const auto before = std::chrono::steady_clock::now();
  update.Stop();
  EXPECT_LT(std::chrono::steady_clock::now() - before, std::chrono::seconds(1));
  EXPECT_FALSE(std::filesystem::exists(capture));
}

TEST(BackgroundPayloadUpdateTest, CancelsTheScheduledCheckImmediately) {
  const auto environment = NativeEnvironment();
  BackgroundPayloadUpdate update;
  const auto before = std::chrono::steady_clock::now();
  update.Start(environment, Paths::FromEnvironment(environment));
  update.Stop();
  EXPECT_LT(std::chrono::steady_clock::now() - before, std::chrono::seconds(1));
}

TEST(BackgroundPayloadUpdateTest, SkipsWhenTurnedOffAndInTestLaunches) {
  TemporaryDirectory temporary;
  const auto capture = temporary.root() / "argument";
  ScopedVariable captured("NIGHTCAP_TEST_UPDATE_ARGUMENT_CAPTURE",
                          capture.string());
  for (const char* name :
       {"NIGHTCAP_SKIP_UPDATE_CHECK", "NIGHTCAP_ISOLATED_CANARY"}) {
    const auto environment = NativeEnvironment({{name, "1"}});
    BackgroundPayloadUpdate update;
    update.Start(environment, Paths::FromEnvironment(environment),
                 std::chrono::milliseconds(1));
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    update.Stop();
  }
  EXPECT_FALSE(std::filesystem::exists(capture));
}

TEST(PayloadUpdatePreflightTest, RunsNativeUpdater) {
  TemporaryDirectory temporary;
  const MapEnvironment environment = NativeEnvironment();
  const Paths paths = Paths::FromEnvironment(environment);
  const auto result = RunPayloadUpdatePreflight(environment, paths);
  ASSERT_TRUE(result) << result.error;
  EXPECT_TRUE(result.attempted);
}

TEST(PayloadUpdatePreflightTest, RunsForceLatestThroughNativeUpdater) {
  TemporaryDirectory temporary;
  const std::filesystem::path capture = temporary.root() / "argument";
  ScopedVariable capture_variable("NIGHTCAP_TEST_UPDATE_ARGUMENT_CAPTURE",
                                  capture.string());
  const MapEnvironment environment = NativeEnvironment();
  const Paths paths = Paths::FromEnvironment(environment);

  const auto result = RunPayloadUpdatePreflight(environment, paths, true);

  ASSERT_TRUE(result) << result.error;
  EXPECT_TRUE(result.attempted);
  EXPECT_EQ(ReadLines(capture),
            std::vector<std::string>({"--force-run-latest"}));
}

TEST(PayloadUpdatePreflightTest, RunsPackagedUpdaterFromProjectBin) {
  TemporaryDirectory temporary;
  const std::filesystem::path project_root = temporary.root() / "portable";
  const std::filesystem::path helper = project_root / "bin/nightcap-updater";
  ASSERT_TRUE(std::filesystem::create_directories(helper.parent_path()));
  ASSERT_TRUE(std::filesystem::copy_file(NIGHTCAP_TEST_UPDATE_HELPER, helper));
  std::filesystem::permissions(
      helper,
      std::filesystem::perms::owner_exec | std::filesystem::perms::group_exec |
          std::filesystem::perms::others_exec,
      std::filesystem::perm_options::add);
  const MapEnvironment environment(
      {{"NIGHTCAP_PROJECT_ROOT", project_root.string()}});
  const Paths paths = Paths::FromEnvironment(environment);

  const auto result = RunPayloadUpdatePreflight(environment, paths);

  ASSERT_TRUE(result) << result.error;
  EXPECT_TRUE(result.attempted);
}

TEST(PayloadUpdatePreflightTest, StreamsUpdaterStagesToNativeDialog) {
  TemporaryDirectory temporary;
  const std::filesystem::path capture = temporary.root() / "progress";
  ScopedVariable capture_variable("NIGHTCAP_TEST_PROGRESS_CAPTURE",
                                  capture.string());
  const MapEnvironment environment = NativeEnvironment({
      {"NIGHTCAP_UPDATE_PROGRESS_HELPER", NIGHTCAP_TEST_PROGRESS_HELPER},
      {"DISPLAY", ":test"},
  });
  const Paths paths = Paths::FromEnvironment(environment);
  const auto result = RunPayloadUpdatePreflight(environment, paths);
  ASSERT_TRUE(result) << result.error;
  EXPECT_EQ(ReadLines(capture),
            std::vector<std::string>({"PDownloading Roblox...", "S"}));
}

class PayloadUpdateDescriptorTest : public testing::TestWithParam<int> {};

TEST_P(PayloadUpdateDescriptorTest, KeepsErrorsSeparateFromProgress) {
  TemporaryDirectory temporary;
  const auto capture = temporary.root() / "progress";
  ScopedVariable capture_variable("NIGHTCAP_TEST_PROGRESS_CAPTURE",
                                  capture.string());
  ScopedVariable exit_variable("NIGHTCAP_TEST_UPDATE_EXIT", "1");
  ScopedVariable stderr_variable("NIGHTCAP_TEST_UPDATE_STDERR",
                                  "[native-updater] cannot verify Roblox");
  const auto environment = NativeEnvironment({
      {"NIGHTCAP_UPDATE_PROGRESS_HELPER", NIGHTCAP_TEST_PROGRESS_HELPER},
      {"DISPLAY", ":test"},
  });
  const auto paths = Paths::FromEnvironment(environment);
  ReservedDescriptors reserved(GetParam());
  for (int descriptor = GetParam(); descriptor < GetParam() + 3; ++descriptor) {
    ASSERT_EQ(fcntl(descriptor, F_GETFD), -1)
        << "unexpected open descriptor " << descriptor;
  }

  const auto result = RunPayloadUpdatePreflight(environment, paths);

  EXPECT_FALSE(result);
  EXPECT_EQ(result.details, "cannot verify Roblox");
  EXPECT_EQ(ReadLines(capture),
            std::vector<std::string>({"PDownloading Roblox...", "S"}));
}

INSTANTIATE_TEST_SUITE_P(ProgressChannel, PayloadUpdateDescriptorTest,
                         testing::Values(7, 8, 9, 10, 11));

TEST(PayloadUpdatePreflightTest, KeepsProgressWorkingWhenStderrWasClosed) {
  TemporaryDirectory temporary;
  const auto capture = temporary.root() / "progress";
  ScopedVariable capture_variable("NIGHTCAP_TEST_PROGRESS_CAPTURE",
                                  capture.string());
  ScopedVariable exit_variable("NIGHTCAP_TEST_UPDATE_EXIT", "1");
  ScopedVariable stderr_variable("NIGHTCAP_TEST_UPDATE_STDERR",
                                  "[native-updater] cannot verify Roblox");
  const auto environment = NativeEnvironment({
      {"NIGHTCAP_UPDATE_PROGRESS_HELPER", NIGHTCAP_TEST_PROGRESS_HELPER},
      {"DISPLAY", ":test"},
  });
  const auto paths = Paths::FromEnvironment(environment);
  const int saved_stderr = fcntl(STDERR_FILENO, F_DUPFD_CLOEXEC, 3);
  ASSERT_GE(saved_stderr, 0);
  close(STDERR_FILENO);

  const auto result = RunPayloadUpdatePreflight(environment, paths);

  const int restored = dup2(saved_stderr, STDERR_FILENO);
  close(saved_stderr);
  ASSERT_EQ(restored, STDERR_FILENO);
  EXPECT_FALSE(result);
  EXPECT_EQ(result.details, "cannot verify Roblox");
  EXPECT_EQ(ReadLines(capture),
            std::vector<std::string>({"PDownloading Roblox...", "S"}));
}

TEST(PayloadUpdatePreflightTest, PassesExactResolvedXdgPathsToUpdater) {
  TemporaryDirectory temporary;
  const std::filesystem::path home = temporary.root() / "home";
  const std::filesystem::path capture = temporary.root() / "paths";
  ScopedVariable capture_variable("NIGHTCAP_TEST_UPDATE_CAPTURE",
                                  capture.string());
  const MapEnvironment environment =
      NativeEnvironment({{"HOME", home.string()}});
  const Paths paths = Paths::FromEnvironment(environment);
  const auto result = RunPayloadUpdatePreflight(environment, paths);
  ASSERT_TRUE(result) << result.error;
  EXPECT_EQ(ReadLines(capture),
            std::vector<std::string>({
                (home / ".config/nightcap").string(),
                (home / ".local/share/nightcap").string(),
                (home / ".cache/nightcap").string(),
                (home / ".local/state/nightcap").string(),
            }));
}

TEST(PayloadUpdatePreflightTest, SkipsTheUpdaterWhenTurnedOff) {
  ScopedVariable exit_variable("NIGHTCAP_TEST_UPDATE_EXIT", "7");
  const MapEnvironment environment =
      NativeEnvironment({{"NIGHTCAP_SKIP_UPDATE_CHECK", "1"}});
  const Paths paths = Paths::FromEnvironment(environment);
  const auto result = RunPayloadUpdatePreflight(environment, paths);
  ASSERT_TRUE(result) << result.error;
  EXPECT_FALSE(result.attempted);
}

TEST(PayloadUpdatePreflightTest, RunnableManagedPayloadChecksForLatest) {
  TemporaryDirectory temporary;
  const std::filesystem::path data_root = temporary.root() / "data";
  constexpr std::string_view kUuid = "ff9b7c5cd0cf326294d4584ff97c39ee";
  const std::string payload_id =
      "version-2fc79d515be6449d-" + std::string(kUuid);
  const std::filesystem::path executable =
      data_root / "payloads" / payload_id /
      "RobloxPlayer.app/Contents/MacOS/RobloxPlayer";
  ASSERT_TRUE(std::filesystem::create_directories(executable.parent_path()));
  std::ofstream(executable) << "fixture";
  std::ofstream(data_root / "current.json")
      << "{\"schema_version\":1,\"payload_id\":\"" << payload_id
      << "\",\"payload_path\":\"payloads/" << payload_id
      << "\",\"version_name\":\"0.746.0.7461264\","
         "\"client_version\":\"version-2fc79d515be6449d\","
         "\"macho_uuid\":\""
      << kUuid << "\"}\n";
  const MapEnvironment environment =
      NativeEnvironment({{"NIGHTCAP_DATA_ROOT", data_root.string()}});
  const Paths paths = Paths::FromEnvironment(environment);
  const auto result = RunPayloadUpdatePreflight(environment, paths);
  ASSERT_TRUE(result) << result.error;
  EXPECT_TRUE(result.attempted);
}


TEST(PayloadUpdatePreflightTest, RejectsRelativeUpdaterOverride) {
  const MapEnvironment environment(
      {{"NIGHTCAP_UPDATE_HELPER", "build/nightcap-updater"}});
  const Paths paths = Paths::FromEnvironment(environment);
  const auto result = RunPayloadUpdatePreflight(environment, paths);
  ASSERT_TRUE(result) << result.error;
  EXPECT_FALSE(result.attempted);
}

TEST(PayloadUpdatePreflightTest, PropagatesUpdaterFailure) {
  ScopedVariable exit_variable("NIGHTCAP_TEST_UPDATE_EXIT", "7");
  const MapEnvironment environment = NativeEnvironment();
  const Paths paths = Paths::FromEnvironment(environment);
  const auto result = RunPayloadUpdatePreflight(environment, paths);
  EXPECT_FALSE(result);
  EXPECT_TRUE(result.attempted);
  EXPECT_EQ(result.error, "Roblox update preflight failed");
  EXPECT_EQ(result.details,
            "the updater exited with status 7 without reporting a reason");
}

TEST(PayloadUpdatePreflightTest, ReportsSignalWhenUpdaterCrashesSilently) {
  ScopedVariable signal_variable("NIGHTCAP_TEST_UPDATE_SIGNAL",
                                  std::to_string(SIGTERM));
  const auto environment = NativeEnvironment();
  const auto result = RunPayloadUpdatePreflight(
      environment, Paths::FromEnvironment(environment));

  EXPECT_FALSE(result);
  EXPECT_TRUE(result.attempted);
  EXPECT_NE(result.details.find("killed by signal " +
                                std::to_string(SIGTERM)), std::string::npos);
}

TEST(PayloadUpdatePreflightTest, ReportsSilentForcedLatestFailure) {
  ScopedVariable exit_variable("NIGHTCAP_TEST_UPDATE_EXIT", "127");
  const auto environment = NativeEnvironment();
  const auto result = RunPayloadUpdatePreflight(
      environment, Paths::FromEnvironment(environment), true);

  EXPECT_FALSE(result);
  EXPECT_EQ(result.error, "forced latest Roblox run failed");
  EXPECT_EQ(result.details,
            "the updater exited with status 127 without reporting a reason");
}

TEST(PayloadUpdatePreflightTest, ReportsSignalAlongsideLastUpdaterMessage) {
  ScopedVariable signal_variable("NIGHTCAP_TEST_UPDATE_SIGNAL",
                                  std::to_string(SIGTERM));
  ScopedVariable stderr_variable("NIGHTCAP_TEST_UPDATE_STDERR",
                                  "[native-updater] checking Roblox");
  const auto environment = NativeEnvironment();
  const auto result = RunPayloadUpdatePreflight(
      environment, Paths::FromEnvironment(environment));

  EXPECT_FALSE(result);
  EXPECT_EQ(result.details, "checking Roblox; then the updater was killed by "
                            "signal " + std::to_string(SIGTERM) + " (" +
                            strsignal(SIGTERM) + ")");
}

TEST(PayloadUpdatePreflightTest, ReportsUpdaterFailureDetails) {
  ScopedVariable exit_variable("NIGHTCAP_TEST_UPDATE_EXIT", "1");
  ScopedVariable stderr_variable(
      "NIGHTCAP_TEST_UPDATE_STDERR",
      "[native-updater] Roblox failed its test launch (setup.rbxcdn.com "
      "request returned status 503)");
  const MapEnvironment environment = NativeEnvironment();
  const Paths paths = Paths::FromEnvironment(environment);
  const auto result = RunPayloadUpdatePreflight(environment, paths);
  EXPECT_FALSE(result);
  EXPECT_EQ(result.error, "Roblox update preflight failed");
  EXPECT_EQ(result.details,
            "Roblox failed its test launch (setup.rbxcdn.com request returned "
            "status 503)");
}

// The launcher leaves descriptors 8 to 10 free, as this test lays them out.
// Neither the progress channel nor the relay may close the other's end.
TEST(PayloadUpdatePreflightTest, ReportsUpdaterFailureDetailsWhileProgressIsShown) {
  TemporaryDirectory temporary;
  ScopedVariable capture_variable("NIGHTCAP_TEST_PROGRESS_CAPTURE",
                                  (temporary.root() / "progress").string());
  ScopedVariable exit_variable("NIGHTCAP_TEST_UPDATE_EXIT", "1");
  ScopedVariable stderr_variable(
      "NIGHTCAP_TEST_UPDATE_STDERR",
      "[native-updater] Failed to connect to setup.rbxcdn.com");
  const MapEnvironment environment = NativeEnvironment({
      {"NIGHTCAP_UPDATE_PROGRESS_HELPER", NIGHTCAP_TEST_PROGRESS_HELPER},
      {"DISPLAY", ":test"},
  });
  const Paths paths = Paths::FromEnvironment(environment);

  std::vector<int> fillers;
  int next = -1;
  while ((next = open("/dev/null", O_RDONLY | O_CLOEXEC)) >= 0 && next < 8) {
    fillers.push_back(next);
  }
  if (next >= 0) close(next);
  const bool laid_out = next == 8 && fcntl(9, F_GETFD) < 0 &&
                        fcntl(10, F_GETFD) < 0;
  std::optional<PayloadUpdatePreflightResult> result;
  if (laid_out) result = RunPayloadUpdatePreflight(environment, paths);
  for (const int filler : fillers) close(filler);
  if (!laid_out) GTEST_SKIP() << "descriptors 8 to 10 are not free";

  EXPECT_FALSE(*result);
  EXPECT_EQ(result->details, "Failed to connect to setup.rbxcdn.com");
}

TEST(PayloadUpdatePreflightTest, DescribesAFailureWithItsFaqHintFirst) {
  EXPECT_EQ(
      DescribeUpdateFailure(
          "no Roblox payload could be installed; Roblox 0.747.0.7471481 "
          "(version-8001f8762ae44efe) could not be prepared: Failed to "
          "connect to setup.rbxcdn.com:443 after 5001 ms: Could not connect "
          "to server; your internet provider or network may be blocking the "
          "Roblox download, see \"The update cannot reach the download "
          "server\" in the FAQ"),
      "Your internet provider or network may be blocking the Roblox "
      "download, see \"The update cannot reach the download server\" in the "
      "FAQ.\n\nDetails: Failed to connect to setup.rbxcdn.com:443 after 5001 "
      "ms: Could not connect to server");
}

TEST(PayloadUpdatePreflightTest, DescribesAFailureWithoutAHintAsIs) {
  EXPECT_EQ(DescribeUpdateFailure("the test launch timed out"),
            "The test launch timed out");
  EXPECT_EQ(DescribeUpdateFailure(""), "");
}

TEST(PayloadUpdatePreflightTest, ReportsSignalWhenUpdaterIsKilled) {
  ScopedVariable signal_variable("NIGHTCAP_TEST_UPDATE_SIGNAL", "9");
  const MapEnvironment environment = NativeEnvironment();
  const Paths paths = Paths::FromEnvironment(environment);
  const auto result = RunPayloadUpdatePreflight(environment, paths);
  EXPECT_FALSE(result);
  EXPECT_EQ(result.error, "Roblox update preflight failed");
  EXPECT_EQ(result.details,
            "the updater was killed by signal 9 (Killed) before it reported "
            "a reason");
}

TEST(PayloadUpdatePreflightTest, ReportsExitStatusWhenUpdaterGivesNoReason) {
  ScopedVariable exit_variable("NIGHTCAP_TEST_UPDATE_EXIT", "7");
  const MapEnvironment environment = NativeEnvironment();
  const Paths paths = Paths::FromEnvironment(environment);
  const auto result = RunPayloadUpdatePreflight(environment, paths);
  EXPECT_FALSE(result);
  EXPECT_EQ(result.details,
            "the updater exited with status 7 without reporting a reason");
}

TEST(PayloadUpdatePreflightTest, KeepsLastUpdaterFailureOverWarnings) {
  ScopedVariable exit_variable("NIGHTCAP_TEST_UPDATE_EXIT", "1");
  ScopedVariable stderr_variable(
      "NIGHTCAP_TEST_UPDATE_STDERR",
      "[native-updater] warning: configuration key is unknown\n"
      "unrelated diagnostic line\n"
      "[native-updater] supported fallback also failed");
  const MapEnvironment environment = NativeEnvironment();
  const Paths paths = Paths::FromEnvironment(environment);
  const auto result = RunPayloadUpdatePreflight(environment, paths);
  EXPECT_FALSE(result);
  EXPECT_EQ(result.details, "supported fallback also failed");
}

TEST(PayloadUpdatePreflightTest, LeavesDetailsEmptyWhenUpdaterSucceeds) {
  ScopedVariable stderr_variable(
      "NIGHTCAP_TEST_UPDATE_STDERR",
      "[native-updater] installed exact-supported Roblox 2.727.1199 (2628)");
  const MapEnvironment environment = NativeEnvironment();
  const Paths paths = Paths::FromEnvironment(environment);
  const auto result = RunPayloadUpdatePreflight(environment, paths);
  ASSERT_TRUE(result) << result.error;
  EXPECT_TRUE(result.details.empty());
}

}  // namespace
}  // namespace nightcap::runtime
