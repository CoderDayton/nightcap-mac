// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <set>
#include <utility>

#include "nightcap/settings/fflags/preset.h"
#include "settings/common/text.h"

namespace nightcap::settings {
namespace {

FlagValue Canonical(const FlagValue& value) {
    const auto* text = std::get_if<std::string>(&value);
    if (text == nullptr) return value;
    const std::string lower = Lower(*text);
    if (lower == "true") return true;
    if (lower == "false") return false;
    const std::size_t digits = text->starts_with('-') ? 1 : 0;
    if (text->size() > digits && text->size() <= 18 &&
        std::all_of(text->begin() + static_cast<std::ptrdiff_t>(digits), text->end(),
                    [](unsigned char c) { return std::isdigit(c) != 0; })) {
        return std::stoll(*text);
    }
    return value;
}

bool SameNames(std::string_view a, std::string_view b) { return Lower(a) == Lower(b); }

std::optional<std::size_t> LevelOf(const CatalogFlag& catalog, const Preset& preset) {
    for (std::size_t level = 0; level < catalog.levels.size(); ++level) {
        bool all = true;
        for (std::size_t i = 0; i < catalog.names.size() && all; ++i) {
            const auto flag = std::ranges::find(preset.flags, catalog.names[i], &PresetFlag::name);
            const std::optional<FlagValue> wanted = ParseFlagValue(catalog.levels[level].values[i]);
            all = flag != preset.flags.end() && wanted && SameFlagValue(flag->value, *wanted);
        }
        if (all) return level;
    }
    return std::nullopt;
}

}

std::optional<FlagValue> ParseFlagValue(std::string_view json) {
    const nlohmann::json parsed = nlohmann::json::parse(json, nullptr, false);
    if (parsed.is_boolean()) return parsed.get<bool>();
    if (parsed.is_number_integer() && !parsed.is_number_unsigned()) return parsed.get<std::int64_t>();
    if (parsed.is_number_unsigned() && parsed.get<std::uint64_t>() <= static_cast<std::uint64_t>(INT64_MAX)) {
        return static_cast<std::int64_t>(parsed.get<std::uint64_t>());
    }
    if (parsed.is_string()) return parsed.get<std::string>();
    return std::nullopt;
}

std::string FlagValueJson(const FlagValue& value) {
    if (const auto* flag = std::get_if<bool>(&value)) return *flag ? "true" : "false";
    if (const auto* number = std::get_if<std::int64_t>(&value)) return std::to_string(*number);
    return nlohmann::json(std::get<std::string>(value)).dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
}

bool SameFlagValue(const FlagValue& a, const FlagValue& b) { return Canonical(a) == Canonical(b); }

bool FitsFlagType(std::string_view name, const FlagValue& value) {
    if (!name.starts_with("FInt") && !name.starts_with("DFInt") && !name.starts_with("SFInt")) return true;
    if (const auto* text = std::get_if<std::string>(&value)) {
        std::int32_t parsed = 0;
        return std::from_chars(text->data(), text->data() + text->size(), parsed).ec != std::errc::result_out_of_range;
    }
    const auto* number = std::get_if<std::int64_t>(&value);
    return number == nullptr || std::in_range<std::int32_t>(*number);
}

const Preset* PresetState::Find(std::string_view name) const {
    const auto found = std::ranges::find_if(presets, [&](const Preset& p) { return SameNames(p.name, name); });
    return found == presets.end() ? nullptr : &*found;
}

Preset* PresetState::Find(std::string_view name) {
    return const_cast<Preset*>(static_cast<const PresetState*>(this)->Find(name));
}

std::vector<FlagRow> PresetRows(const Preset& preset) {
    std::vector<FlagRow> rows;
    std::set<const CatalogFlag*> emitted;
    for (const PresetFlag& flag : preset.flags) {
        const CatalogFlag* catalog = FindCatalogFlag(flag.name);
        const bool joined = catalog != nullptr &&
                            std::ranges::find(preset.flags, catalog->name(), &PresetFlag::name) != preset.flags.end();
        if (!joined) {
            rows.push_back(
                {flag.name, nullptr, {flag.name}, flag.value, flag.on, std::nullopt, IsRemovedFlag(flag.name)});
            continue;
        }
        if (!emitted.insert(catalog).second) continue;
        FlagRow row{std::string(catalog->name()), catalog, {}, flag.value, flag.on, LevelOf(*catalog, preset), false};
        for (std::string_view name : catalog->names) {
            const auto member = std::ranges::find(preset.flags, name, &PresetFlag::name);
            if (member == preset.flags.end()) continue;
            row.names.emplace_back(name);
            if (name == catalog->name()) {
                row.value = member->value;
                row.on = member->on;
            }
        }
        rows.push_back(std::move(row));
    }
    return rows;
}

std::string FFlagsText(const Preset& preset) {
    std::string out = "{\n";
    bool first = true;
    for (const PresetFlag& flag : preset.flags) {
        if (!flag.on) continue;
        if (!first) out += ",\n";
        first = false;
        out += "  " + FlagValueJson(flag.name) + ": " + FlagValueJson(flag.value);
    }
    return out + (first ? "}\n" : "\n}\n");
}

std::string UniquePresetName(const PresetState& state, std::string_view base) {
    std::string name(base);
    for (int n = 2; state.Find(name) != nullptr; ++n) name = std::string(base) + " " + std::to_string(n);
    return name;
}

}
