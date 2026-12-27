// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/session/server_status.h"

namespace nightcap::session {

struct StudioGroup {
    std::int64_t id = 0;
    std::string name;
};

// What Roblox shows anyone about a public experience.
struct ExperienceStats {
    std::int64_t playing = 0;
    std::int64_t visits = 0;
    std::int64_t favorites = 0;
    std::int64_t server_size = 0;
    std::int64_t up_votes = 0;
    std::int64_t down_votes = 0;
    std::string genre;
};

struct Experience {
    std::int64_t universe = 0;
    std::int64_t root_place = 0;
    std::string name;
    // ISO 8601, as Roblox sends it.
    std::string updated;
    bool is_public = false;
    std::string picture_url;
    std::string description;
    std::string created;
    std::optional<ExperienceStats> stats;
    // The owning group, or 0 for the user; set by whoever asked for the list.
    std::int64_t group = 0;
};

inline constexpr std::string_view kStudioGroupsUrl = "https://develop.roblox.com/v1/user/groups/canmanage";
// The experiences of a group, or with group 0 of the signed-in user. Both addresses need the sign-in.
std::string StudioExperiencesUrl(std::int64_t group);
// These universes, in the same shape as a list of experiences; needs the sign-in too.
std::string StudioUniversesUrl(const std::vector<std::int64_t>& universes);

// nullopt for anything that isn't the list asked for.
std::optional<std::vector<StudioGroup>> ParseStudioGroups(std::string_view body);
// Most recently updated first.
std::optional<std::vector<Experience>> ParseStudioExperiences(std::string_view body);

// Fills in 16:9 picture addresses, only for pictures the owner uploaded; asked signed out, 50 experiences a request.
void LookUpPictures(std::vector<Experience>& experiences, const FetchText& fetch, const std::atomic<bool>& cancel);
// Fills in the public experiences' numbers, asked the same way.
void LookUpStats(std::vector<Experience>& experiences, const FetchText& fetch, const std::atomic<bool>& cancel);

// What Roblox answered for the lists, by address: kept, so there is something to show before it is asked again.
using ListingAnswers = std::map<std::string, std::string, std::less<>>;
// Empty when nothing is kept.
ListingAnswers ReadListingAnswers(const std::filesystem::path& file);
Result<void> KeepListingAnswers(const std::filesystem::path& file, const ListingAnswers& answers);

}
