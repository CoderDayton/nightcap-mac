// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/runtime/crash_report_policy.h"

#include <gtest/gtest.h>

#define JSON_NOEXCEPTION 1
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>

#include "nightcap/runtime/performance_policy.h"

namespace nightcap::runtime {
namespace {

struct ExpectedSetting {
  std::string_view name;
  std::string_view value;
};

constexpr ExpectedSetting kCriticalSettings[] = {
    {"DFStringCrashUploadToBacktraceBaseUrl", ""},
    {"FStringCrashUploadToBacktraceMacPlayerToken", ""},
    {"DFStringCrashUploadToBacktraceMacPlayerToken", ""},
    {"DFStringErrorUploadToBacktraceBaseUrl", ""},
    {"DFStringLogUploadToBacktraceToken", ""},
    {"DFIntCrashUploadToBacktracePercentage", "0"},
    {"DFIntCrashUploadToSentryMacPercentage", "0"},
    {"DFIntSentryUploadViaCrashpadPercentage", "0"},
    {"DFIntInferredCrashReportingHundredthsPercentage", "0"},
    {"DFFlagCrashUploadToSentryMacEnabled", "False"},
    {"FFlagSentryUploadViaCrashpadEnabled", "False"},
    {"DFFlagInferredCrashReportToBacktrace", "False"},
    {"FFlagLuaAppInferredCrashReportOnStateChange", "False"},
};

void ExpectCriticalSettings(const nlohmann::json& settings) {
  for (const ExpectedSetting& expected : kCriticalSettings) {
    SCOPED_TRACE(expected.name);
    ASSERT_TRUE(settings.contains(expected.name));
    EXPECT_EQ(settings.at(expected.name), expected.value);
  }
}

TEST(CrashReportPolicyTest, ForcesEveryUploadPathOffAndPreservesOtherValues) {
  const std::string unsafe = R"({
    "DFStringCrashUploadToBacktraceMacPlayerToken":"token",
    "DFIntCrashUploadToBacktracePercentage":"100",
    "DFFlagCrashUploadToSentryMacEnabled":"True",
    "FStringSomethingElse":"keep-me"
  })";
  std::string merged;
  std::string error;
  ASSERT_TRUE(MergeCrashReportClientSettingsOverrides(unsafe, &merged, &error)) << error;
  const nlohmann::json parsed = nlohmann::json::parse(merged, nullptr, false, true);
  ASSERT_TRUE(parsed.is_object());
  ExpectCriticalSettings(parsed);
  EXPECT_EQ(parsed.at("FStringSomethingElse"), "keep-me");
}

TEST(CrashReportPolicyTest, IsMandatoryInComposedRuntimePolicy) {
  std::string merged;
  std::string error;
  ASSERT_TRUE(MergeRuntimeClientSettingsOverrides(
      R"({"DFIntCrashUploadToBacktracePercentage":"100","DFFlagVoiceChatSkipPermissionCheckForTests":"True"})",
      &merged, &error))
      << error;
  const nlohmann::json parsed = nlohmann::json::parse(merged, nullptr, false, true);
  ASSERT_TRUE(parsed.is_object());
  ExpectCriticalSettings(parsed);
  EXPECT_EQ(parsed.at("DFFlagVoiceChatSkipPermissionCheckForTests"), "False");
  EXPECT_FALSE(parsed.contains("FIntRenderForceVideoMemorySize"));
}

TEST(RuntimeClientSettingsTest, TurnsOffTheClientsOwnUpdater) {
  std::string merged;
  std::string error;
  ASSERT_TRUE(MergeRuntimeClientSettingsOverrides(
      R"({"FFlagDebugDisableAppUpdateChecks2":"False","DFFlagEnableMacBackgroundAppUpdate":"True"})", &merged,
      &error))
      << error;
  const nlohmann::json parsed = nlohmann::json::parse(merged, nullptr, false, true);
  ASSERT_TRUE(parsed.is_object());
  EXPECT_EQ(parsed.at("FFlagDebugDisableAppUpdateChecks2"), "True");
  EXPECT_EQ(parsed.at("DFFlagDebugDisableAppUpdateChecks2"), "True");
  EXPECT_EQ(parsed.at("FFlagEnableMacBackgroundAppUpdate"), "False");
  EXPECT_EQ(parsed.at("DFFlagEnableMacBackgroundAppUpdate"), "False");
}

TEST(CrashReportPolicyTest, IsIdempotent) {
  std::string first;
  std::string second;
  std::string error;
  ASSERT_TRUE(MergeCrashReportClientSettingsOverrides(R"({"Unrelated":"value"})", &first, &error));
  ASSERT_TRUE(MergeCrashReportClientSettingsOverrides(first, &second, &error));
  EXPECT_EQ(first, second);
}

TEST(CrashReportPolicyTest, RejectsMalformedInputAndMissingOutput) {
  std::string output = "unchanged";
  std::string error;
  EXPECT_FALSE(MergeCrashReportClientSettingsOverrides("[]", &output, &error));
  EXPECT_EQ(output, "unchanged");
  EXPECT_NE(error.find("JSON object"), std::string::npos);
  error.clear();
  EXPECT_FALSE(MergeCrashReportClientSettingsOverrides("not-json", &output, &error));
  EXPECT_NE(error.find("JSON object"), std::string::npos);
  error.clear();
  EXPECT_FALSE(MergeCrashReportClientSettingsOverrides("{}", nullptr, &error));
  EXPECT_NE(error.find("output"), std::string::npos);
  EXPECT_FALSE(MergeRuntimeClientSettingsOverrides("[]", &output, &error));
}

}
}
