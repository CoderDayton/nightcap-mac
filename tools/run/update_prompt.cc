// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "update_prompt.h"

#include <nlohmann/json.hpp>

namespace nightcap::run {
namespace {

// AppUpdateAdapter::checkForUpdate answers with this flag's status when it is
// set. Both kinds of string flag are set, since the client registers only one.
constexpr const char* kStatusFlags[] = {"FStringDebugAppUpdateStatus", "DFStringDebugAppUpdateStatus"};
constexpr const char* kNoUpdate = "NotAvailable";

}  // namespace

std::string AddUpdatePromptFlags(std::string_view json) {
    nlohmann::json flags = nlohmann::json::parse(json, nullptr, false);
    if (!flags.is_object()) return std::string(json);
    for (const char* name : kStatusFlags) {
        if (!flags.contains(name)) flags[name] = kNoUpdate;
    }
    return flags.dump();
}

std::vector<std::string_view> UpdatePromptFlagNames() { return {std::begin(kStatusFlags), std::end(kStatusFlags)}; }

}  // namespace nightcap::run
