// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "presets_file.h"

#include "settings/common/hash.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdio>
#include <map>

namespace nightcap::settings::fflags_internal {
namespace {

using Ordered = nlohmann::ordered_json;

std::optional<FlagValue> FromJson(const Ordered& value) {
    if (value.is_boolean()) return value.get<bool>();
    if (value.is_number_unsigned()) {
        const auto number = value.get<std::uint64_t>();
        if (number > static_cast<std::uint64_t>(INT64_MAX)) return std::to_string(number);
        return static_cast<std::int64_t>(number);
    }
    if (value.is_number_integer()) return value.get<std::int64_t>();
    if (value.is_string()) return value.get<std::string>();
    return std::nullopt;
}

Ordered ToJson(const FlagValue& value) {
    if (const auto* flag = std::get_if<bool>(&value)) return *flag;
    if (const auto* number = std::get_if<std::int64_t>(&value)) return *number;
    return std::get<std::string>(value);
}

std::optional<Preset> ReadPreset(const Ordered& entry) {
    if (!entry.is_object() || !entry.contains("name") || !entry["name"].is_string()) return std::nullopt;
    Preset preset{entry["name"].get<std::string>(), {}};
    if (preset.name.empty()) return std::nullopt;
    if (!entry.contains("flags") || !entry["flags"].is_array()) return preset;
    for (const Ordered& flag : entry["flags"]) {
        if (!flag.is_object() || !flag.contains("name") || !flag["name"].is_string() || !flag.contains("value"))
            continue;
        std::string name = flag["name"].get<std::string>();
        const std::optional<FlagValue> value = FromJson(flag["value"]);
        if (name.empty() || !value || std::ranges::find(preset.flags, name, &PresetFlag::name) != preset.flags.end()) {
            continue;
        }
        const bool on = !flag.contains("on") || !flag["on"].is_boolean() || flag["on"].get<bool>();
        preset.flags.push_back({std::move(name), *value, on});
    }
    return preset;
}

}

Result<PresetsFile> ParsePresetsFile(std::string_view text) {
    PresetsFile file;
    if (text.find_first_not_of(" \t\r\n") == std::string_view::npos) return file;
    const Ordered root = Ordered::parse(text, nullptr, false);
    if (root.is_discarded() || !root.is_object() || (root.contains("presets") && !root["presets"].is_array())) {
        return fail("The presets file is not one Nightcap wrote");
    }
    if (root.contains("active") && root["active"].is_string()) file.state.active = root["active"].get<std::string>();
    if (root.contains("fflags_hash") && root["fflags_hash"].is_string()) {
        file.fflags_hash = root["fflags_hash"].get<std::string>();
    }
    if (!root.contains("presets")) return file;
    for (const Ordered& entry : root["presets"]) {
        std::optional<Preset> preset = ReadPreset(entry);
        if (preset && file.state.Find(preset->name) == nullptr) file.state.presets.push_back(std::move(*preset));
    }
    return file;
}

std::string PresetsFileText(const PresetState& state, std::string_view fflags_hash) {
    Ordered root = Ordered::object();
    root["active"] = state.active;
    root["fflags_hash"] = std::string(fflags_hash);
    Ordered presets = Ordered::array();
    for (const Preset& preset : state.presets) {
        Ordered flags = Ordered::array();
        for (const PresetFlag& flag : preset.flags) {
            Ordered entry = Ordered::object();
            entry["name"] = flag.name;
            entry["value"] = ToJson(flag.value);
            entry["on"] = flag.on;
            flags.push_back(std::move(entry));
        }
        Ordered entry = Ordered::object();
        entry["name"] = preset.name;
        entry["flags"] = std::move(flags);
        presets.push_back(std::move(entry));
    }
    root["presets"] = std::move(presets);
    return root.dump(2, ' ', false, Ordered::error_handler_t::replace) + "\n";
}

std::string TextHash(std::string_view text) { return common::HashHex(common::Hash64(text)); }

bool IsUtf8Text(std::string_view text) {
    for (std::size_t i = 0; i < text.size();) {
        const auto byte = static_cast<unsigned char>(text[i]);
        if (byte == 0) return false;
        const std::size_t length = byte < 0x80           ? 1
                                   : (byte >> 5) == 0x6  ? 2
                                   : (byte >> 4) == 0xE  ? 3
                                   : (byte >> 3) == 0x1E ? 4
                                                         : 0;
        if (length == 0 || i + length > text.size()) return false;
        std::uint32_t code = length == 1 ? byte : (byte & (0x7FU >> length));
        for (std::size_t k = 1; k < length; ++k) {
            const auto next = static_cast<unsigned char>(text[i + k]);
            if ((next & 0xC0) != 0x80) return false;
            code = (code << 6) | (next & 0x3FU);
        }
        const std::uint32_t smallest = length == 2 ? 0x80 : length == 3 ? 0x800 : length == 4 ? 0x10000 : 0;
        if (code < smallest || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF)) return false;
        i += length;
    }
    return true;
}

std::expected<std::vector<PresetFlag>, config::FflagsFault> FlagsInText(std::string_view text) {
    if (const auto valid = config::ValidateFflags(text); !valid) return std::unexpected(valid.error());
    std::vector<PresetFlag> flags;
    if (text.find_first_not_of(" \t\r\n") == std::string_view::npos) return flags;
    const Ordered root = Ordered::parse(text, nullptr, false, true);
    for (const auto& [name, value] : root.items()) {
        if (const std::optional<FlagValue> typed = FromJson(value)) flags.push_back({name, *typed, true});
    }
    return flags;
}

bool HoldsFlags(const Preset& preset, const std::vector<PresetFlag>& flags) {
    std::map<std::string, FlagValue> held;
    for (const PresetFlag& flag : preset.flags) {
        if (flag.on) held.insert_or_assign(flag.name, flag.value);
    }
    std::map<std::string, FlagValue> file;
    for (const PresetFlag& flag : flags) file.insert_or_assign(flag.name, flag.value);
    return std::ranges::equal(held, file, [](const auto& a, const auto& b) {
        return a.first == b.first && SameFlagValue(a.second, b.second);
    });
}

void TakeIn(Preset& preset, const std::vector<PresetFlag>& flags) {
    for (PresetFlag& held : preset.flags) {
        const auto in_file = std::ranges::find(flags, held.name, &PresetFlag::name);
        held.on = in_file != flags.end();
        if (held.on) held.value = in_file->value;
    }
    for (const PresetFlag& flag : flags) {
        if (std::ranges::find(preset.flags, flag.name, &PresetFlag::name) == preset.flags.end()) {
            preset.flags.push_back(flag);
        }
    }
}

void Reconcile(PresetState& state, const std::vector<PresetFlag>& flags) {
    Preset* active = state.Find(state.active);
    for (std::size_t i = 0; active == nullptr && i < state.presets.size(); ++i) {
        if (HoldsFlags(state.presets[i], flags)) active = &state.presets[i];
    }
    if (active == nullptr) {
        state.presets.push_back({UniquePresetName(state, "My setup"), {}});
        active = &state.presets.back();
    }
    state.active = active->name;
    TakeIn(*active, flags);
}

}
