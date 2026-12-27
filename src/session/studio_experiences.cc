// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/studio_experiences.h"

#include <nlohmann/json.hpp>

#include <algorithm>

namespace nightcap::session {
namespace {

using json = nlohmann::json;

constexpr std::size_t kPictureBatch = 50;

// The `data` list of a Roblox answer.
std::optional<json> Data(std::string_view body) {
    json answer = json::parse(body, nullptr, false);
    if (!answer.is_object() || !answer.contains("data") || !answer["data"].is_array()) return std::nullopt;
    return std::optional<json>(std::in_place, std::move(answer["data"]));
}

std::int64_t Number(const json& entry, const char* name) {
    if (!entry.is_object()) return 0;
    const auto found = entry.find(name);
    return found != entry.end() && found->is_number_integer() ? found->get<std::int64_t>() : 0;
}

std::string Text(const json& entry, const char* name) {
    if (!entry.is_object()) return {};
    const auto found = entry.find(name);
    return found != entry.end() && found->is_string() ? found->get<std::string>() : std::string();
}

}

std::string StudioExperiencesUrl(std::int64_t group) {
    const std::string owner = group == 0 ? "user" : "groups/" + std::to_string(group);
    return "https://develop.roblox.com/v1/" + owner + "/universes?limit=100&sortOrder=Desc";
}

std::optional<std::vector<StudioGroup>> ParseStudioGroups(std::string_view body) {
    const std::optional<json> data = Data(body);
    if (!data) return std::nullopt;
    std::vector<StudioGroup> groups;
    for (const json& entry : *data) {
        const std::int64_t id = Number(entry, "id");
        if (id > 0) groups.push_back({id, Text(entry, "name")});
    }
    return groups;
}

std::optional<std::vector<Experience>> ParseStudioExperiences(std::string_view body) {
    const std::optional<json> data = Data(body);
    if (!data) return std::nullopt;
    std::vector<Experience> experiences;
    for (const json& entry : *data) {
        const std::int64_t universe = Number(entry, "id");
        if (universe <= 0) continue;
        experiences.push_back(
            {universe,
             Number(entry, "rootPlaceId"),
             Text(entry, "name"),
             Text(entry, "updated"),
             Text(entry, "privacyType") == "Public",
             {}});
    }
    std::ranges::stable_sort(experiences, std::ranges::greater{}, &Experience::updated);
    return experiences;
}

void LookUpPictures(std::vector<Experience>& experiences, const FetchText& fetch, const std::atomic<bool>& cancel) {
    for (std::size_t start = 0; start < experiences.size() && !cancel; start += kPictureBatch) {
        const std::size_t end = std::min(start + kPictureBatch, experiences.size());
        std::string ids;
        for (std::size_t i = start; i < end; ++i)
            ids += (ids.empty() ? "" : ",") + std::to_string(experiences[i].universe);
        // `defaults` gives a picture to an experience that never uploaded one.
        const Result<std::string> body =
            fetch("https://thumbnails.roblox.com/v1/games/multiget/thumbnails?universeIds=" + ids +
                      "&countPerUniverse=1&defaults=true&size=480x270&format=Png",
                  cancel);
        if (!body) continue;
        for (const json& entry : Data(*body).value_or(json::array())) {
            if (!entry.is_object()) continue;
            const auto list = entry.find("thumbnails");
            if (list == entry.end() || !list->is_array() || list->empty()) continue;
            const json& first = list->front();
            if (Text(first, "state") != "Completed") continue;
            const auto found = std::ranges::find(experiences, Number(entry, "universeId"), &Experience::universe);
            if (found != experiences.end()) found->picture_url = Text(first, "imageUrl");
        }
    }
}

}
