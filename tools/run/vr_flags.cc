// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "vr_flags.h"

#include <nlohmann/json.hpp>

#include <utility>

namespace nightcap::run {
namespace {

constexpr std::pair<const char*, const char*> kSessionFlags[] = {
    // The Avatar page puts the character 6 studs ahead at head height, not at
    // the player's feet.
    {"FFlagFixVRAvatarPlacement", "True"},
    // Startup renders continuously: at 1 Hz, head tracking froze in the menus.
    {"FFlagSlowDownRendering", "False"},
    {"FFlagDebugDisableDRS", "True"},
    {"FFlagVRHaptics", "True"},
    // The VR pointer can't use the side panel behind the hamburger.
    {"FFlagEnableFlyoutSidePanel15", "False"},
    {"FFlagEnableFlyoutOnNavRail", "False"},
};

constexpr const char* kToolbarFlags[] = {
    "FFlagLuaAppIECVREnabled8", "FFlagEnableUIManagerPackgify8", "FFlagSpatialUIEnableDrag"};

constexpr const char* kAppPolicy = "FStringAppConfigurationOverrideAppPolicy";
// With the side panel off, the More page replaces it, but the Mac policy lists
// almost nothing there. These are the entries in the client's default policy.
constexpr const char* kMorePage = R"({
  "Navigation": ["Catalog", "Blackbird", "RM", "Profile", "Friends", "Groups", "Inventory", "Messages",
                 "TheHunt", "CreateGames", "Blog", "Learn", "Settings", "About", "SafetySupport",
                 "LoginCode", "ReportLogs"],
  "Action": ["LogOut"]
})";

}

std::string AddVrFlags(std::string_view json, bool spatial_toolbar) {
    nlohmann::json flags = nlohmann::json::parse(json, nullptr, false);
    if (!flags.is_object()) return std::string(json);
    for (const auto& [name, value] : kSessionFlags) {
        if (!flags.contains(name)) flags[name] = value;
    }
    nlohmann::json policy = nlohmann::json::object();
    if (const auto set = flags.find(kAppPolicy); set != flags.end() && set->is_string()) {
        nlohmann::json parsed = nlohmann::json::parse(set->get<std::string>(), nullptr, false);
        if (parsed.is_object()) policy = std::move(parsed);
    }
    policy["ThrottleFramerate"] = false;
    policy["FlyoutSidePanelEnabled"] = false;
    for (const char* key : {"MorePageContent", "MorePageContent2"}) {
        if (!policy.contains(key)) policy[key] = nlohmann::json::parse(kMorePage);
    }
    flags[kAppPolicy] = policy.dump();
    if (spatial_toolbar) {
        for (const char* name : kToolbarFlags) {
            if (!flags.contains(name)) flags[name] = "True";
        }
    }
    return flags.dump();
}

std::vector<std::string_view> VrFlagNames() {
    std::vector<std::string_view> names = {kAppPolicy};
    for (const auto& [name, value] : kSessionFlags) names.emplace_back(name);
    for (const char* name : kToolbarFlags) names.emplace_back(name);
    return names;
}

}
