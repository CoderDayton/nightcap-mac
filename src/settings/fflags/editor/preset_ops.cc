// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cstdint>

#include "nightcap/settings/fflags/editor.h"
#include "presets_file.h"

namespace nightcap::settings {
namespace {

std::string Trimmed(std::string_view name) {
    const std::size_t first = name.find_first_not_of(" \t");
    if (first == std::string_view::npos) return {};
    return std::string(name.substr(first, name.find_last_not_of(" \t") - first + 1));
}

std::expected<std::string, PresetError> NewName(const PresetState& state, std::string_view wanted,
                                                const Preset* self = nullptr) {
    std::string name = Trimmed(wanted);
    if (name.empty()) return std::unexpected(PresetError::kEmptyName);
    const Preset* taken = state.Find(name);
    if (taken != nullptr && taken != self) return std::unexpected(PresetError::kNameTaken);
    return name;
}

bool ValidText(const FlagValue& value) {
    const auto* text = std::get_if<std::string>(&value);
    return text == nullptr || fflags_internal::IsUtf8Text(*text);
}

FlagValue CatalogDefault(const CatalogFlag& catalog, std::size_t index) {
    if (catalog.number) return catalog.number->fallback;
    return ParseFlagValue(catalog.levels[catalog.default_level].values[index]).value_or(true);
}

void Put(Preset& preset, std::string_view name, const FlagValue& value, bool on) {
    const auto found = std::ranges::find(preset.flags, name, &PresetFlag::name);
    if (found == preset.flags.end()) {
        preset.flags.push_back({std::string(name), value, on});
    } else {
        found->value = value;
        found->on = on;
    }
}

std::optional<FlagRow> RowOf(const Preset& preset, std::string_view row) {
    for (FlagRow& candidate : PresetRows(preset)) {
        if (candidate.name == row) return std::move(candidate);
    }
    return std::nullopt;
}

}

void FFlagsEditor::Touched(std::string_view preset) {
    const Preset* active = staged_.Find(staged_.active);
    if (active != nullptr && active == staged_.Find(preset)) staged_text_.reset();
}

PresetResult FFlagsEditor::Create(std::string_view name) {
    auto chosen = NewName(staged_, name);
    if (!chosen) return std::unexpected(chosen.error());
    staged_.presets.push_back({std::move(*chosen), {}});
    return {};
}

PresetResult FFlagsEditor::Rename(std::string_view from, std::string_view to) {
    Preset* preset = staged_.Find(from);
    if (preset == nullptr) return std::unexpected(PresetError::kNoSuchPreset);
    auto chosen = NewName(staged_, to, preset);
    if (!chosen) return std::unexpected(chosen.error());
    if (staged_.Find(staged_.active) == preset) staged_.active = *chosen;
    preset->name = std::move(*chosen);
    return {};
}

PresetResult FFlagsEditor::Duplicate(std::string_view from, std::string_view to) {
    const Preset* preset = staged_.Find(from);
    if (preset == nullptr) return std::unexpected(PresetError::kNoSuchPreset);
    auto chosen = NewName(staged_, to);
    if (!chosen) return std::unexpected(chosen.error());
    Preset copy{std::move(*chosen), preset->flags};
    staged_.presets.push_back(std::move(copy));
    return {};
}

PresetResult FFlagsEditor::Delete(std::string_view name) {
    const Preset* preset = staged_.Find(name);
    if (preset == nullptr) return std::unexpected(PresetError::kNoSuchPreset);
    if (preset == staged_.Find(staged_.active)) return std::unexpected(PresetError::kActivePreset);
    std::erase_if(staged_.presets, [&](const Preset& p) { return &p == preset; });
    return {};
}

PresetResult FFlagsEditor::Switch(std::string_view name) {
    const Preset* preset = staged_.Find(name);
    if (preset == nullptr) return std::unexpected(PresetError::kNoSuchPreset);
    staged_.active = preset->name;
    staged_text_.reset();
    return {};
}

PresetResult FFlagsEditor::AddCatalogFlag(std::string_view preset_name, std::string_view flag) {
    Preset* preset = staged_.Find(preset_name);
    if (preset == nullptr) return std::unexpected(PresetError::kNoSuchPreset);
    const CatalogFlag* catalog = FindCatalogFlag(flag);
    if (catalog == nullptr) return std::unexpected(PresetError::kNoSuchFlag);
    for (std::size_t i = 0; i < catalog->names.size(); ++i) {
        Put(*preset, catalog->names[i], CatalogDefault(*catalog, i), true);
    }
    Touched(preset_name);
    return {};
}

PresetResult FFlagsEditor::SetFlag(std::string_view preset_name, std::string_view name, const FlagValue& value) {
    Preset* preset = staged_.Find(preset_name);
    if (preset == nullptr) return std::unexpected(PresetError::kNoSuchPreset);
    if (Trimmed(name).empty()) return std::unexpected(PresetError::kEmptyName);
    if (!ValidText(value)) return std::unexpected(PresetError::kBadValue);
    if (!FitsFlagType(Trimmed(name), value)) return std::unexpected(PresetError::kOutOfRange);
    Put(*preset, Trimmed(name), value, true);
    Touched(preset_name);
    return {};
}

PresetResult FFlagsEditor::SetOn(std::string_view preset_name, std::string_view row_name, bool on) {
    Preset* preset = staged_.Find(preset_name);
    if (preset == nullptr) return std::unexpected(PresetError::kNoSuchPreset);
    const std::optional<FlagRow> row = RowOf(*preset, row_name);
    if (!row) return std::unexpected(PresetError::kNoSuchFlag);
    for (PresetFlag& flag : preset->flags) {
        if (std::ranges::find(row->names, flag.name) != row->names.end()) flag.on = on;
    }
    if (on && row->catalog != nullptr) {
        for (std::size_t i = 0; i < row->catalog->names.size(); ++i) {
            const std::string_view name = row->catalog->names[i];
            if (std::ranges::find(row->names, name) == row->names.end()) {
                preset->flags.push_back({std::string(name), CatalogDefault(*row->catalog, i), true});
            }
        }
    }
    Touched(preset_name);
    return {};
}

PresetResult FFlagsEditor::SetLevel(std::string_view preset_name, std::string_view row_name, std::size_t level) {
    Preset* preset = staged_.Find(preset_name);
    if (preset == nullptr) return std::unexpected(PresetError::kNoSuchPreset);
    const std::optional<FlagRow> row = RowOf(*preset, row_name);
    if (!row) return std::unexpected(PresetError::kNoSuchFlag);
    if (row->catalog == nullptr || level >= row->catalog->levels.size()) return std::unexpected(PresetError::kBadValue);
    for (std::size_t i = 0; i < row->catalog->names.size(); ++i) {
        const auto value = ParseFlagValue(row->catalog->levels[level].values[i]);
        if (value) Put(*preset, row->catalog->names[i], *value, row->on);
    }
    Touched(preset_name);
    return {};
}

PresetResult FFlagsEditor::SetNumber(std::string_view preset_name, std::string_view row_name, std::int64_t number) {
    Preset* preset = staged_.Find(preset_name);
    if (preset == nullptr) return std::unexpected(PresetError::kNoSuchPreset);
    const std::optional<FlagRow> row = RowOf(*preset, row_name);
    if (!row) return std::unexpected(PresetError::kNoSuchFlag);
    const std::int64_t held = std::clamp<std::int64_t>(number, INT32_MIN, INT32_MAX);
    for (PresetFlag& flag : preset->flags) {
        if (std::ranges::find(row->names, flag.name) != row->names.end()) flag.value = held;
    }
    // Flags set together all take the number, even ones the preset did not hold yet.
    if (row->catalog != nullptr) {
        for (std::string_view name : row->catalog->names) {
            if (std::ranges::find(row->names, name) == row->names.end()) {
                preset->flags.push_back({std::string(name), held, row->on});
            }
        }
    }
    Touched(preset_name);
    return {};
}

PresetResult FFlagsEditor::RemoveRow(std::string_view preset_name, std::string_view row_name) {
    Preset* preset = staged_.Find(preset_name);
    if (preset == nullptr) return std::unexpected(PresetError::kNoSuchPreset);
    const std::optional<FlagRow> row = RowOf(*preset, row_name);
    if (!row) return std::unexpected(PresetError::kNoSuchFlag);
    std::erase_if(preset->flags,
                  [&](const PresetFlag& flag) { return std::ranges::find(row->names, flag.name) != row->names.end(); });
    Touched(preset_name);
    return {};
}

}
