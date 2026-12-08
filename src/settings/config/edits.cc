// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>

#include "nightcap/config/config_file.h"
#include "nightcap/config/cross_keys.h"
#include "nightcap/config/key_table.h"
#include "nightcap/config/load.h"
#include "nightcap/settings/config_editor.h"

namespace nightcap::settings {
namespace {

class NoEnvironment final : public runtime::Environment {
public:
    std::optional<std::string> Get(std::string_view) const override { return std::nullopt; }
};

bool IsEmpty(const Value& value) {
    if (std::holds_alternative<std::monostate>(value)) return true;
    const auto* text = std::get_if<std::string>(&value);
    return text != nullptr && text->empty();
}

std::string CrossKeyReason(std::string_view candidate, std::string refusal) {
    const config::LoadResult loaded = config::LoadText(NoEnvironment(), candidate);
    const config::CrossKeyRule* rule = config::BrokenCrossKeyRule(loaded.settings);
    if (!loaded && rule != nullptr && loaded.error == rule->message) return std::string(rule->reason);
    return refusal;
}

}

Result<std::vector<config::Edit>> ConfigEditor::BuildEdits(const Setting& setting, const Value& value) const {
    std::vector<config::Edit> edits;
    const bool empty = IsEmpty(value);
    if (!setting.parts.empty() || (!setting.unset_with.empty() && empty)) {
        if (empty) {
            for (std::string_view key : setting.unset_with) edits.push_back({std::string(key), std::nullopt});
            return edits;
        }
        const std::string text = FormatValue(setting, value).value_or("");
        const std::size_t colon = text.rfind(':');
        if (colon == std::string::npos || colon == 0 || colon + 1 == text.size()) {
            return fail("Write the proxy as host:port, like 127.0.0.1:8080");
        }
        edits.push_back({std::string(setting.parts[0]), text.substr(0, colon)});
        edits.push_back({std::string(setting.parts[1]), text.substr(colon + 1)});
    } else {
        std::optional<std::string> formatted = FormatValue(setting, value);
        if (!formatted && setting.unset_writes_empty) formatted = std::string();
        const bool fill_companion =
            formatted && !formatted->empty() && !setting.companion.empty() && !RawValue(setting.companion).has_value();
        edits.push_back({std::string(setting.key), std::move(formatted)});
        if (fill_companion) edits.push_back({std::string(setting.companion), std::string()});
    }
    if (!setting.legacy_key.empty() && RawValue(setting.legacy_key)) {
        edits.push_back({std::string(setting.legacy_key), std::nullopt});
    }
    for (const config::Edit& edit : edits) {
        if (!edit.value) continue;
        if (std::optional<std::string> refusal = config::ConfigValueRefusal(edit.key, *edit.value)) {
            return fail(std::move(*refusal));
        }
    }
    return edits;
}

std::optional<std::string> ConfigEditor::Refusal(std::string_view candidate) const {
    std::string refusal = config::CheckConfigBytes(text_, candidate);
    if (!refusal.empty()) return CrossKeyReason(candidate, std::move(refusal));
    for (const ConfigValidator& validator : options_.validators) {
        if (std::optional<std::string> refused = validator(candidate)) return refused;
    }
    return std::nullopt;
}

std::optional<std::string> ConfigEditor::Conflict(std::string_view key) const {
    if (const auto cached = conflicts_.find(key); cached != conflicts_.end()) return cached->second;
    std::optional<std::string> conflict = FindConflict(key);
    conflicts_.emplace(std::string(key), conflict);
    return conflict;
}

std::optional<std::string> ConfigEditor::FindConflict(std::string_view key) const {
    const Setting* setting = FindSetting(key);
    if (setting == nullptr || setting->control != Control::kToggle) return std::nullopt;
    const auto rules = config::CrossKeyRules();
    if (std::ranges::none_of(rules, [&](const config::CrossKeyRule& rule) { return rule.involves(key); })) {
        return std::nullopt;
    }
    const Value now = Get(key);
    if (std::holds_alternative<bool>(now) && std::get<bool>(now)) return std::nullopt;
    const config::TextEdit candidate =
        config::ApplyConfigEdits(text_, std::vector<config::Edit>{{std::string(key), "true"}});
    if (!candidate) return std::nullopt;
    const config::LoadResult loaded = config::LoadText(NoEnvironment(), candidate.text);
    const config::CrossKeyRule* rule = config::BrokenCrossKeyRule(loaded.settings);
    if (rule == nullptr || !rule->involves(key)) return std::nullopt;
    return std::string(rule->reason);
}

std::optional<std::string> ConfigEditor::Check(std::string_view key, const Value& value) const {
    const Setting* setting = FindSetting(key);
    if (setting == nullptr || !setting->stores_value()) return std::string(key) + " is not a setting";
    Result<std::vector<config::Edit>> edits = BuildEdits(*setting, value);
    if (!edits) return edits.error().message;
    const config::TextEdit candidate = config::ApplyConfigEdits(text_, *edits);
    if (!candidate) return candidate.error;
    if (candidate.text == text_) return std::nullopt;
    return Refusal(candidate.text);
}

}
