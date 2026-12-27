// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/session/studio_experiences.h"

#include <nlohmann/json.hpp>

#include <algorithm>

#include "nightcap/runtime/text_file.h"

namespace nightcap::session {
namespace {

using json = nlohmann::json;

constexpr std::size_t kBatch = 50;

// The kept file: {"<owner>": {"<address>": "<answer>"}}. Empty when missing or damaged.
json Kept(const std::filesystem::path& file) {
    const runtime::TextRead read = runtime::ReadTextFile(file, true);
    json kept = json::parse(read.text, nullptr, false);
    return kept.is_object() ? kept : json::object();
}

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

// Asks `address` about these universes, a batch at a time, and hands each answer's entries to `apply`.
template <class Apply>
void AskInBatches(const std::vector<std::int64_t>& universes, const std::string& address, const std::string& rest,
                  const FetchText& fetch, const std::atomic<bool>& cancel, const Apply& apply) {
    for (std::size_t start = 0; start < universes.size() && !cancel; start += kBatch) {
        std::string ids;
        for (std::size_t i = start; i < std::min(start + kBatch, universes.size()); ++i)
            ids += (ids.empty() ? "" : ",") + std::to_string(universes[i]);
        const Result<std::string> body = fetch(address + ids + rest, cancel);
        if (!body) continue;
        for (const json& entry : Data(*body).value_or(json::array())) {
            if (entry.is_object()) apply(entry);
        }
    }
}

}

ListingAnswers ReadListingAnswers(const std::filesystem::path& file, std::int64_t owner) {
    ListingAnswers answers;
    const json kept = Kept(file);
    const auto found = kept.find(std::to_string(owner));
    if (found == kept.end() || !found->is_object()) return answers;
    for (const auto& [address, body] : found->items()) {
        if (body.is_string()) answers.emplace(address, body.get<std::string>());
    }
    return answers;
}

Result<void> KeepListingAnswers(const std::filesystem::path& file, std::int64_t owner, const ListingAnswers& answers) {
    if (const Result<void> folder =
            runtime::EnsurePrivateDirectory(file.parent_path(), runtime::ExistingDirectory::kKeepMode);
        !folder)
        return folder;
    json kept = Kept(file);
    kept[std::to_string(owner)] = answers;
    // A name Roblox sends in broken UTF-8 is replaced, not thrown over.
    return runtime::AtomicWritePrivate(file, kept.dump(-1, ' ', false, json::error_handler_t::replace));
}

std::string StudioUniversesUrl(const std::vector<std::int64_t>& universes) {
    std::string url = "https://develop.roblox.com/v1/universes/multiget";
    char separator = '?';
    for (const std::int64_t universe : universes) {
        url += separator + std::string("ids=") + std::to_string(universe);
        separator = '&';
    }
    return url;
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
        Experience& experience = experiences.emplace_back();
        experience.universe = universe;
        experience.root_place = Number(entry, "rootPlaceId");
        experience.name = Text(entry, "name");
        experience.updated = Text(entry, "updated");
        experience.is_public = Text(entry, "privacyType") == "Public";
        experience.description = Text(entry, "description");
        experience.created = Text(entry, "created");
    }
    std::ranges::stable_sort(experiences, std::ranges::greater{}, &Experience::updated);
    return experiences;
}

void LookUpPictures(std::vector<Experience>& experiences, const FetchText& fetch, const std::atomic<bool>& cancel) {
    std::vector<std::int64_t> universes;
    for (const Experience& experience : experiences) universes.push_back(experience.universe);
    // Without `defaults`, Roblox's stock picture is left out and the launcher draws its own.
    AskInBatches(universes, "https://thumbnails.roblox.com/v1/games/multiget/thumbnails?universeIds=",
                 "&countPerUniverse=1&defaults=false&size=480x270&format=Png", fetch, cancel, [&](const json& entry) {
                     const auto list = entry.find("thumbnails");
                     if (list == entry.end() || !list->is_array() || list->empty()) return;
                     const json& first = list->front();
                     if (Text(first, "state") != "Completed") return;
                     const auto found =
                         std::ranges::find(experiences, Number(entry, "universeId"), &Experience::universe);
                     if (found != experiences.end()) found->picture_url = Text(first, "imageUrl");
                 });
}

void LookUpStats(std::vector<Experience>& experiences, const FetchText& fetch, const std::atomic<bool>& cancel) {
    std::vector<std::int64_t> universes;
    for (const Experience& experience : experiences) {
        if (experience.is_public) universes.push_back(experience.universe);
    }
    const auto named = [&](const json& entry) {
        return std::ranges::find(experiences, Number(entry, "id"), &Experience::universe);
    };
    AskInBatches(universes, "https://games.roblox.com/v1/games?universeIds=", "", fetch, cancel,
                 [&](const json& entry) {
                     const auto found = named(entry);
                     if (found == experiences.end() || !found->is_public) return;
                     ExperienceStats& stats = found->stats.emplace();
                     stats.playing = Number(entry, "playing");
                     stats.visits = Number(entry, "visits");
                     stats.favorites = Number(entry, "favoritedCount");
                     stats.server_size = Number(entry, "maxPlayers");
                     stats.genre = Text(entry, "genre_l1");
                     if (stats.genre.empty()) stats.genre = Text(entry, "genre");
                 });
    AskInBatches(universes, "https://games.roblox.com/v1/games/votes?universeIds=", "", fetch, cancel,
                 [&](const json& entry) {
                     const auto found = named(entry);
                     if (found == experiences.end() || !found->stats) return;
                     found->stats->up_votes = Number(entry, "upVotes");
                     found->stats->down_votes = Number(entry, "downVotes");
                 });
}

}
