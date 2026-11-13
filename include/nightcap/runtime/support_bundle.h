// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_RUNTIME_SUPPORT_BUNDLE_H_
#define NIGHTCAP_RUNTIME_SUPPORT_BUNDLE_H_

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/runtime/environment.h"
#include "nightcap/runtime/paths.h"

namespace nightcap::runtime {

struct SupportBundleCollectionResult {
  bool attempted = false;
  std::string error;

  explicit operator bool() const { return error.empty(); }
};

SupportBundleCollectionResult CollectFailureSupportBundle(const Environment& environment, const Paths& paths,
                                                          std::string_view context, std::string_view reason,
                                                          int exit_code, const std::filesystem::path& source_log = {});

inline constexpr std::string_view kSupportWatchVariable = "NIGHTCAP_SUPPORT_WATCH";
inline constexpr std::string_view kSupportLogVariable = "NIGHTCAP_SUPPORT_LOG";
inline constexpr int kSupportWatchFd = 3;

bool StartSupportBundleWatcher(const std::string& program, const std::vector<std::string>& environment,
                               const std::filesystem::path& source_log, std::string* error);
void ReportSupportExit(int status);
void ReportSupportSignal(int signal);

int RunSupportBundleWatcher(const Environment& environment, int fd, const std::filesystem::path& source_log);

}

#endif
