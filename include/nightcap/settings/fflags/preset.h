// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "nightcap/settings/fflags/catalogue.h"

namespace nightcap::settings {

using FlagValue = std::variant<bool, std::int64_t, std::string>;

std::optional<FlagValue> ParseFlagValue(std::string_view json);
std::string FlagValueJson(const FlagValue& value);
bool SameFlagValue(const FlagValue& a, const FlagValue& b);
// Roblox's integer flags (FInt, DFInt, SFInt) are 32-bit.
bool FitsFlagType(std::string_view name, const FlagValue& value);

struct PresetFlag {
    std::string name;
    FlagValue value;
    bool on = true;

    friend bool operator==(const PresetFlag&, const PresetFlag&) = default;
};

struct Preset {
    std::string name;
    std::vector<PresetFlag> flags;

    friend bool operator==(const Preset&, const Preset&) = default;
};

struct PresetState {
    std::string active;
    std::vector<Preset> presets;

    const Preset* Find(std::string_view name) const;
    Preset* Find(std::string_view name);

    friend bool operator==(const PresetState&, const PresetState&) = default;
};

struct FlagRow {
    std::string name;
    const CatalogFlag* catalog = nullptr;
    std::vector<std::string> names;
    FlagValue value;
    bool on = true;
    std::optional<std::size_t> level;
    bool removed = false;
};

enum class PresetError { kEmptyName, kNameTaken, kNoSuchPreset, kActivePreset, kNoSuchFlag, kBadValue, kOutOfRange };

using PresetResult = std::expected<void, PresetError>;

std::vector<FlagRow> PresetRows(const Preset& preset);
std::string FFlagsText(const Preset& preset);
std::string UniquePresetName(const PresetState& state, std::string_view base);

}
