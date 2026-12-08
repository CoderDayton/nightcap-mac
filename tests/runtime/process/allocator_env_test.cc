// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <array>

#include "child_check.h"
#include "nightcap/runtime/process/launch_policy.h"

namespace nightcap::runtime {
namespace {

constexpr std::array kCleared = {"MIMALLOC_ARENA_RESERVE", "mimalloc_verbose", "Mimalloc_Purge_Delay"};
constexpr std::array kKept = {"NIGHTCAP_KEEP_ME", "MIMALLOCX"};

bool IsSet(const char* name) { return std::getenv(name) != nullptr; }

int ClearsOnlyMimallocVariables() {
    ::unsetenv(kKeepMimallocVariable.data());
    for (const char* name : kCleared) {
        if (::setenv(name, "1", 1) != 0) return 10;
    }
    for (const char* name : kKept) {
        if (::setenv(name, "1", 1) != 0) return 10;
    }
    const LaunchPolicyReport report = ApplyLaunchPolicy();
    if (std::ranges::any_of(kCleared, IsSet)) return 11;
    if (!std::ranges::all_of(kKept, IsSet)) return 12;
    return AnyLineHas(report.notes, "MIMALLOC_ARENA_RESERVE") ? 0 : 13;
}

int KeepsThemWhenAsked() {
    if (::setenv(kKeepMimallocVariable.data(), "1", 1) != 0 || ::setenv("MIMALLOC_VERBOSE", "1", 1) != 0) return 10;
    std::string error;
    const std::vector<std::string> cleared = ClearMimallocEnvironment(&error);
    return cleared.empty() && error.empty() && IsSet("MIMALLOC_VERBOSE") ? 0 : 11;
}

TEST(LaunchPolicyTest, ClearsMimallocVariablesInAnyCaseAndNothingElse) {
    NIGHTCAP_EXPECT_IN_CHILD(ClearsOnlyMimallocVariables);
}

TEST(LaunchPolicyTest, KeepsMimallocVariablesWhenAsked) { NIGHTCAP_EXPECT_IN_CHILD(KeepsThemWhenAsked); }

}
}
