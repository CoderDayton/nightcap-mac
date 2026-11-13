// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/runtime/crash_report_policy.h"

#include "client_settings_overrides.h"

namespace nightcap::runtime {
namespace {

enum class Kind { kFlag, kInt, kString };

struct ClientSetting {
  std::string_view name;
  Kind kind;
};

constexpr ClientSetting kCrashReportSettings[] = {
    {"CrashUploadToBacktraceBaseUrl", Kind::kString},
    {"CrashUploadToBacktraceMacPlayerToken", Kind::kString},
    {"ErrorUploadToBacktraceBaseUrl", Kind::kString},
    {"ErrorUploadToBacktraceLuaAppToken", Kind::kString},
    {"InferredCrashReportBacktraceToken", Kind::kString},
    {"InferredCrashReportBacktraceTokenSync", Kind::kString},
    {"LogUploadToBacktraceToken", Kind::kString},
    {"CrashUploadToBacktracePercentage", Kind::kInt},
    {"CrashUploadToBacktraceRolloutMinimumPercentage", Kind::kInt},
    {"CrashUploadAttachmentKiloByteLimit", Kind::kInt},
    {"CrashpadUploadAttachmentKiloByteLimit", Kind::kInt},
    {"CrashMetricStorageHundredthPercentageSent", Kind::kInt},
    {"SessionReportCrashErrorEventIngestThrottleHundredthsPercent", Kind::kInt},
    {"SessionReportCrashErrorPointsThrottleHundredthsPercent", Kind::kInt},
    {"InferredCrashReportToBacktraceHundredthPercent", Kind::kInt},
    {"InferredCrashReportToBacktraceThrottleHundredthsPercentage", Kind::kInt},
    {"InferredCrashReportingHundredthsPercentage", Kind::kInt},
    {"CrashUploadToSentryMacPercentage", Kind::kInt},
    {"CrashUploadToSentryMacRolloutMinimumPercentage", Kind::kInt},
    {"SentryUploadViaCrashpadPercentage", Kind::kInt},
    {"InferredCrashReportToBacktrace", Kind::kFlag},
    {"InferredCrashReportToBacktraceRegister", Kind::kFlag},
    {"InferredCrashReportSynchronous", Kind::kFlag},
    {"LuaAppInferredCrashReportOnStateChange", Kind::kFlag},
    {"CrashUploadToSentryMacEnabled", Kind::kFlag},
    {"SentryUploadViaCrashpadEnabled", Kind::kFlag},
    {"CrashUploadToSentryTelemetryEnabled", Kind::kFlag},
};

}

bool MergeCrashReportClientSettingsOverrides(std::string_view base_json, std::string* merged_json,
                                             std::string* error) {
  nlohmann::json overrides;
  if (!ParseOverrides(base_json, merged_json, "crash-report", &overrides, error)) return false;
  ApplyCrashReportOverrides(overrides);
  *merged_json = overrides.dump();
  return true;
}

void ApplyCrashReportOverrides(nlohmann::json& overrides) {
  for (const ClientSetting& setting : kCrashReportSettings) {
    const std::string name(setting.name);
    switch (setting.kind) {
      case Kind::kFlag:
        overrides["FFlag" + name] = "False";
        overrides["DFFlag" + name] = "False";
        break;
      case Kind::kInt:
        overrides["FInt" + name] = "0";
        overrides["DFInt" + name] = "0";
        break;
      case Kind::kString:
        overrides["FString" + name] = "";
        overrides["DFString" + name] = "";
        break;
    }
  }
}

}
