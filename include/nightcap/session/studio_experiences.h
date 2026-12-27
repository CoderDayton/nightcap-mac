// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/session/server_status.h"

namespace nightcap::session {

struct StudioGroup {
    std::int64_t id = 0;
    std::string name;
};

struct Experience {
    std::int64_t universe = 0;
    std::int64_t root_place = 0;
    std::string name;
    // ISO 8601, as Roblox sends it.
    std::string updated;
    bool is_public = false;
    std::string picture_url;
};

inline constexpr std::string_view kStudioGroupsUrl = "https://develop.roblox.com/v1/user/groups/canmanage";
// The experiences of a group, or with group 0 of the signed-in user. Both addresses need the sign-in.
std::string StudioExperiencesUrl(std::int64_t group);

// nullopt for anything that isn't the list asked for.
std::optional<std::vector<StudioGroup>> ParseStudioGroups(std::string_view body);
// Most recently updated first.
std::optional<std::vector<Experience>> ParseStudioExperiences(std::string_view body);

// Fills in 16:9 picture addresses; asked signed out, 50 experiences a request.
void LookUpPictures(std::vector<Experience>& experiences, const FetchText& fetch, const std::atomic<bool>& cancel);

}
