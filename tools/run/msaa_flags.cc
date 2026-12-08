// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "msaa_flags.h"

#include <nlohmann/json.hpp>

namespace nightcap::run {
namespace {

constexpr const char* kSamplesFlag = "FIntDebugForceMSAASamples";

}

std::string AddMsaaFlags(std::string_view json) {
    nlohmann::json flags = nlohmann::json::parse(json, nullptr, false);
    if (!flags.is_object()) return std::string(json);
    if (!flags.contains(kSamplesFlag)) flags[kSamplesFlag] = "1";
    return flags.dump();
}

std::vector<std::string_view> MsaaFlagNames() { return {kSamplesFlag}; }

}
