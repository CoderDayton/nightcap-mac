// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/update/unsafe_latest_runner.h"

#include <gtest/gtest.h>
#include <sys/stat.h>

#include <filesystem>
#include <string>

#include "nightcap/update/payload_integrity.h"
#include "update_test_support.h"

namespace nightcap::update {
namespace {

using namespace test_support;

class UnsafeLatestRunnerTest : public ::testing::Test {
 protected:
  void SetUp() override {
    Write(runtime,
          "#!/bin/sh\n"
          "env | sort > \"$ENV_OUTPUT\"\n"
          "printf '%s\\n' \"$@\" > \"$ARGUMENT_OUTPUT\"\n"
          "exit \"${EXIT_WITH:-0}\"\n");
    ASSERT_EQ(chmod(runtime.c_str(), 0700), 0);
    Write(payload / kPayloadExecutable, "candidate");
    options.runtime_binary = runtime;
    options.payload_directory = payload;
    options.system_root = temporary.root() / "darwin-root";
    options.inherited_environment = {
        "PATH=/usr/bin:/bin",
        "ENV_OUTPUT=" + output.string(),
        "ARGUMENT_OUTPUT=" + arguments.string(),
        "UNCHANGED=value",
        "NIGHTCAP_ISOLATED_CANARY=1",
        "NIGHTCAP_AUTO_EXIT_AFTER_PRESENT_MS=5000",
    };
  }

  TemporaryDirectory temporary;
  const std::filesystem::path output = temporary.root() / "environment.txt";
  const std::filesystem::path arguments = temporary.root() / "arguments.txt";
  const std::filesystem::path runtime = temporary.root() / "runtime.sh";
  const std::filesystem::path payload = temporary.root() / "payload";
  UnsafeLatestRunOptions options;
};

// A test launch's private lock and automatic exit must not reach a real session.
TEST_F(UnsafeLatestRunnerTest, LaunchesThePayloadAsARealSession) {
  const UnsafeLatestRunResult result = RunUnsafeLatestCandidate(options);
  ASSERT_TRUE(result) << result.error;
  const std::string environment = ReadFile(output);
  EXPECT_NE(environment.find("UNCHANGED=value\n"), std::string::npos);
  EXPECT_EQ(environment.find("NIGHTCAP_ISOLATED_CANARY"), std::string::npos);
  EXPECT_EQ(environment.find("NIGHTCAP_AUTO_EXIT_AFTER_PRESENT_MS"),
            std::string::npos);
  EXPECT_EQ(ReadFile(arguments),
            "--continue\n--system-root\n" + options.system_root.string() +
                "\n" + (payload / kPayloadExecutable).string() + "\n");
}

TEST_F(UnsafeLatestRunnerTest, ReportsTheSessionsExitStatus) {
  options.inherited_environment.push_back("EXIT_WITH=3");
  const UnsafeLatestRunResult result = RunUnsafeLatestCandidate(options);
  EXPECT_FALSE(result);
  EXPECT_EQ(result.exit_code, 3);
}

TEST_F(UnsafeLatestRunnerTest, RefusesAMissingRuntimeOrPayload) {
  auto no_runtime = options;
  no_runtime.runtime_binary = temporary.root() / "absent";
  EXPECT_FALSE(RunUnsafeLatestCandidate(no_runtime).error.empty());
  auto no_payload = options;
  no_payload.payload_directory = temporary.root() / "absent";
  EXPECT_FALSE(RunUnsafeLatestCandidate(no_payload).error.empty());
  EXPECT_FALSE(std::filesystem::exists(output));
}

}  // namespace
}  // namespace nightcap::update
