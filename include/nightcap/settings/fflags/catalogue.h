// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace nightcap::settings {

enum class FlagGroup { kPerformance, kLookAndFeel };

struct FlagGroupInfo {
    FlagGroup id;
    std::string_view name;
    std::string_view icon;
};

struct FlagEffect {
    std::string_view text;
    bool cost = false;
};

struct FlagLevel {
    std::string_view label;
    std::string_view description;
    std::span<const std::string_view> values;
};

struct FlagNumber {
    std::int64_t minimum = 0;
    std::int64_t maximum = 0;
    std::int64_t step = 1;
    std::int64_t fallback = 0;
};

struct CatalogFlag {
    std::span<const std::string_view> names;
    FlagGroup group = FlagGroup::kPerformance;
    std::string_view summary;
    std::string_view details;
    std::span<const FlagEffect> effects;
    std::span<const FlagLevel> levels;
    std::size_t default_level = 0;
    std::optional<FlagNumber> number;

    std::string_view name() const { return names.front(); }
};

std::span<const FlagGroupInfo> FlagGroups();
std::span<const CatalogFlag> FlagCatalogue();
const CatalogFlag* FindCatalogFlag(std::string_view any_name);
bool IsRemovedFlag(std::string_view name);

}
