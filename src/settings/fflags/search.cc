// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cctype>

#include "nightcap/settings/fflags/search.h"
#include "settings/common/text.h"

namespace nightcap::settings {
namespace {

bool Contains(std::string_view text, std::string_view lower_query, bool* prefix = nullptr) {
    const auto match = std::ranges::search(text, lower_query, [](char a, char b) {
        return std::tolower(static_cast<unsigned char>(a)) == static_cast<unsigned char>(b);
    });
    if (match.empty() && !lower_query.empty()) return false;
    if (prefix != nullptr) *prefix = match.begin() == text.begin();
    return true;
}

int NameScore(std::string_view name, std::string_view query) {
    bool prefix = false;
    if (!Contains(name, query, &prefix)) return 0;
    if (name.size() == query.size()) return 100;
    return prefix ? 80 : 60;
}

int CatalogScore(const CatalogFlag& flag, std::string_view query) {
    int score = 0;
    for (std::string_view name : flag.names) score = std::max(score, NameScore(name, query));
    if (score > 0) return score;
    if (Contains(flag.summary, query) || Contains(flag.details, query)) return 30;
    for (const FlagEffect& effect : flag.effects) {
        if (Contains(effect.text, query)) return 20;
    }
    return 0;
}

bool InPreset(const Preset* preset, std::string_view name) {
    return preset != nullptr && std::ranges::find(preset->flags, name, &PresetFlag::name) != preset->flags.end();
}

}

std::vector<SearchHit> SearchFlags(std::string_view query, std::optional<FlagGroup> group, const Preset* preset) {
    const std::string lower = Lower(query);
    std::vector<SearchHit> hits;
    for (const CatalogFlag& flag : FlagCatalogue()) {
        if (group && flag.group != *group) continue;
        const int score = lower.empty() ? 1 : CatalogScore(flag, lower);
        if (score > 0) hits.push_back({std::string(flag.name()), &flag, InPreset(preset, flag.name()), score});
    }
    if (preset != nullptr && !group && !lower.empty()) {
        for (const PresetFlag& flag : preset->flags) {
            if (FindCatalogFlag(flag.name) != nullptr) continue;
            if (const int score = NameScore(flag.name, lower); score > 0)
                hits.push_back({flag.name, nullptr, true, score});
        }
    }
    std::ranges::stable_sort(hits, std::ranges::greater(), &SearchHit::score);
    return hits;
}

}
