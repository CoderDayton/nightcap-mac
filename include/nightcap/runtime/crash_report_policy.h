// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_RUNTIME_CRASH_REPORT_POLICY_H_
#define NIGHTCAP_RUNTIME_CRASH_REPORT_POLICY_H_

#include <string>
#include <string_view>

namespace nightcap::runtime {

bool MergeCrashReportClientSettingsOverrides(std::string_view base_json, std::string* merged_json,
                                             std::string* error);

}

#endif
