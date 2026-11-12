// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/update/readiness_canary.h"

#include <gtest/gtest.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdlib>
#include <string>

#include "nightcap/update/update_config.h"
#include "update_test_support.h"

namespace nightcap::update {
namespace {

using namespace test_support;

const char kReadyLines[] =
    "[nightcap] patch 'inert crash reporter' applied\n"
    "[nightcap] patch 'no client self-update' applied\n"
    "  [window] first Roblox frame presented\n"
    "  [window] SwapBuffers #240 window=0x1234\n";
const char kExitLine[] =
    "  [window] automatic exit requested 5000 ms after first present\n";

class ReadinessCanaryTest : public ::testing::Test {
 protected:
  // A shell script stands in for nightcap-run; its output is the launch log.
  void SetRuntime(const std::string& log, const std::string& ending) {
    options.runtime_binary = temporary.root() / "runtime";
    options.cache_root = temporary.root() / "cache";
    options.state_root = temporary.root() / "state";
    options.payload_directory = temporary.root() / "payload";
    options.system_root = temporary.root() / "darwin-root";
    options.timeout_seconds = 5;
    Write(options.runtime_binary,
          "#!/bin/sh\ncat <<'EOF'\n" + log + "EOF\n" + ending + "\n");
    ASSERT_EQ(chmod(options.runtime_binary.c_str(), 0700), 0);
  }

  TemporaryDirectory temporary;
  CanaryOptions options;
};

TEST_F(ReadinessCanaryTest, PassesACleanLaunch) {
  SetRuntime(std::string(kReadyLines) + kExitLine, "exit 0");
  const auto result = RunReadinessCanary(options);
  ASSERT_TRUE(result) << result.error;
  EXPECT_FALSE(result.teardown_crash);
  EXPECT_EQ(ReadFile(result.log_path), std::string(kReadyLines) + kExitLine);
  // The throwaway roots are gone; only the log stays.
  EXPECT_TRUE(std::filesystem::is_empty(options.cache_root));
}

TEST_F(ReadinessCanaryTest, StartsTheStagedClientWithThrowawayRoots) {
  SetRuntime("", "printf '%s\\n' \"$@\" \"$NIGHTCAP_ISOLATED_CANARY\" "
                 "\"$NIGHTCAP_AUTO_EXIT_AFTER_PRESENT_MS\" \"$XDG_CONFIG_HOME\"");
  ASSERT_EQ(setenv("XDG_CONFIG_HOME", "/nonexistent/real-config", 1), 0);
  const auto result = RunReadinessCanary(options);
  const std::string log = ReadFile(result.log_path);
  const std::string arguments =
      "--continue\n--system-root\n" + options.system_root.string() + "\n" +
      (options.payload_directory / "RobloxPlayer.app/Contents/MacOS/RobloxPlayer")
          .string() +
      "\n1\n5000\n" + options.cache_root.string() + "/";
  EXPECT_EQ(log.find(arguments), 0U) << log;
  EXPECT_EQ(log.find("/nonexistent/real-config"), std::string::npos);
}

TEST_F(ReadinessCanaryTest, ReportsTerminatingSignal) {
  SetRuntime("", "kill -TERM $$");
  const auto result = RunReadinessCanary(options);
  EXPECT_FALSE(result);
  EXPECT_EQ(result.exit_code, 128 + SIGTERM);
  EXPECT_EQ(result.error, "the test launch exited with status " +
                              std::to_string(128 + SIGTERM));
}

TEST_F(ReadinessCanaryTest, AcceptsTeardownCrashAfterReadiness) {
  for (const char* ending : {"kill -SEGV $$", "exit 139"}) {
    SetRuntime(std::string(kReadyLines) + kExitLine +
                   "nightcap-run: signal 11, fault address 0x10, rip 0x1\n",
               ending);
    const auto result = RunReadinessCanary(options);
    ASSERT_TRUE(result) << result.error;
    EXPECT_TRUE(result.teardown_crash);
    EXPECT_EQ(result.exit_code, 128 + SIGSEGV);
  }
}

TEST_F(ReadinessCanaryTest, RejectsNonCrashExitAfterReadiness) {
  SetRuntime(std::string(kReadyLines) + kExitLine, "exit 1");
  const auto result = RunReadinessCanary(options);
  EXPECT_FALSE(result);
  EXPECT_FALSE(result.teardown_crash);
  EXPECT_EQ(result.exit_code, 1);
}

TEST_F(ReadinessCanaryTest, RejectsCrashBeforeReadinessCompletes) {
  SetRuntime(kReadyLines, "kill -SEGV $$");
  const auto result = RunReadinessCanary(options);
  EXPECT_FALSE(result);
  EXPECT_FALSE(result.teardown_crash);
  EXPECT_EQ(result.exit_code, 128 + SIGSEGV);
  // The reason the crash was not accepted as a teardown crash is kept.
  EXPECT_EQ(result.error, "the test launch exited with status " +
                              std::to_string(128 + SIGSEGV) +
                              "; readiness marker is missing: "
                              "[window] automatic exit requested");
}

TEST_F(ReadinessCanaryTest, RejectsALaunchThatSkippedAPatch) {
  std::string log = std::string(kReadyLines) + kExitLine;
  const std::string applied = "'no client self-update' applied";
  log.replace(log.find(applied), applied.size(),
              "'no client self-update' skipped: client code differs");
  SetRuntime(log, "exit 0");
  const auto result = RunReadinessCanary(options);
  EXPECT_FALSE(result);
  EXPECT_EQ(result.error, "readiness marker is missing: [nightcap] patch "
                          "'no client self-update' applied");
}

TEST(ReadinessLogTest, NeedsRealFramesAndNoCrash) {
  const std::string ready = std::string(kReadyLines) + kExitLine;
  const std::string crash = "nightcap-run: signal 11, fault address 0x10\n";
  std::string error;
  EXPECT_TRUE(ValidateReadinessLog(ready, &error)) << error;
  EXPECT_FALSE(ValidateReadinessLog(ready + crash, &error));
  EXPECT_TRUE(ValidateTeardownCrashLog(ready + crash, &error)) << error;
  EXPECT_FALSE(
      ValidateTeardownCrashLog(std::string(kReadyLines) + crash + kExitLine,
                               &error));

  for (const char* needed :
       {"  [window] first Roblox frame presented\n",
        "  [window] SwapBuffers #240 window=0x1234\n",
        "[nightcap] patch 'inert crash reporter' applied\n", kExitLine}) {
    std::string missing = ready;
    missing.erase(missing.find(needed), std::string(needed).size());
    EXPECT_FALSE(ValidateReadinessLog(missing, &error)) << needed;
    EXPECT_FALSE(ValidateTeardownCrashLog(missing, &error)) << needed;
  }
  std::string no_swap = ready;
  no_swap.replace(no_swap.find("#240"), 4, "#0");
  EXPECT_FALSE(ValidateReadinessLog(no_swap, &error));
}

TEST(UpdateConfigTest, ReadsOnlyTypedUpdaterSection) {
  TemporaryDirectory temporary;
  const auto config = temporary.root() / "config.yaml";
  Write(config,
        "version: 1\n"
        "device: pc-windows-11\n"
        "updates:\n"
        "  automatic: false\n"
        "  launch_after_update: true\n");
  const UpdateConfigResult result = LoadUpdateConfig(config);
  ASSERT_TRUE(result) << result.error;
  EXPECT_TRUE(result.file_loaded);
  EXPECT_FALSE(result.config.automatic);
  EXPECT_TRUE(result.config.launch_after_update);
  EXPECT_TRUE(result.warnings.empty());
}

TEST(UpdateConfigTest, LoadsA0xSourceAndRejectsAnUnknownOne) {
  TemporaryDirectory temporary;
  const auto config = temporary.root() / "config.yaml";
  for (const char* source : {"apk-pure", "auto", "roblox"}) {
    Write(config, std::string("version: 1\nupdates:\n  source: ") + source +
                      "\n");
    const UpdateConfigResult result = LoadUpdateConfig(config);
    ASSERT_TRUE(result) << source << ": " << result.error;
    EXPECT_EQ(result.config.source, "roblox");
  }
  Write(config, "version: 1\nupdates:\n  source: unknown-mirror\n");
  const UpdateConfigResult result = LoadUpdateConfig(config);
  EXPECT_FALSE(result);
  EXPECT_NE(result.error.find("updates.source"), std::string::npos);
}

TEST(UpdateConfigTest, IgnoresDeprecatedTestingLatestOnlyWithWarning) {
  TemporaryDirectory temporary;
  const auto config = temporary.root() / "config.yaml";
  Write(config, "version: 1\nupdates:\n  testing_latest_only: true\n");
  const UpdateConfigResult result = LoadUpdateConfig(config);
  ASSERT_TRUE(result) << result.error;
  ASSERT_EQ(result.warnings.size(), 1U);
  EXPECT_NE(result.warnings.front().find("no longer supported"),
            std::string::npos);
}

TEST(UpdateConfigTest, MissingFileUsesSafeDefaults) {
  TemporaryDirectory temporary;
  const UpdateConfigResult result =
      LoadUpdateConfig(temporary.root() / "missing.yaml");
  ASSERT_TRUE(result) << result.error;
  EXPECT_FALSE(result.file_loaded);
  EXPECT_TRUE(result.config.automatic);
  EXPECT_FALSE(result.config.launch_after_update);
}

}  // namespace
}  // namespace nightcap::update
