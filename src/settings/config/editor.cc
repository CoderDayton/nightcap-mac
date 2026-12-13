// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <set>
#include <utility>

#include "nightcap/config/bootstrap.h"
#include "nightcap/config/config_file.h"
#include "nightcap/config/cross_keys.h"
#include "nightcap/settings/config_editor.h"

namespace nightcap::settings {
namespace {

const std::vector<std::string>& TrackedKeys() {
    static const std::vector<std::string> keys = [] {
        std::set<std::string> all;
        const auto add = [&](std::string_view key) { all.insert(std::string(key)); };
        for (const Setting& setting : Catalogue()) {
            if (!setting.stores_value()) continue;
            if (setting.parts.empty()) add(setting.key);
            for (std::string_view key : setting.parts) add(key);
            for (std::string_view key : setting.unset_with) add(key);
            for (const Check& check : setting.active_when_any) add(check.key);
            for (const Check& check : setting.active_when_all) add(check.key);
            for (const Check& check : setting.required_when_any) add(check.key);
            if (!setting.companion.empty()) add(setting.companion);
            if (!setting.legacy_key.empty()) add(setting.legacy_key);
        }
        for (const config::CrossKeyRule& rule : config::CrossKeyRules()) {
            for (std::string_view key : rule.keys) add(key);
        }
        for (const Setting& setting : Catalogue()) {
            if (!setting.parts.empty()) all.erase(std::string(setting.key));
        }
        return std::vector<std::string>(all.begin(), all.end());
    }();
    return keys;
}

}

ConfigEditor::ConfigEditor(ConfigEditorOptions options, OpenReport report)
    : options_(std::move(options)), report_(std::move(report)) {}

Result<ConfigEditor> ConfigEditor::Open(ConfigEditorOptions options) {
    const config::BootstrapResult boot = config::EnsureConfigFile(options.config_file, options.config_file_0x);
    if (!boot) return fail(boot.error);
    OpenReport report;
    if (boot.imported) {
        report.first_run = FirstRun::kImported;
    } else if (boot.created && !boot.warning.empty()) {
        report = {FirstRun::kSkipped, boot.warning};
    } else if (boot.created) {
        report.first_run = FirstRun::kCreated;
    }
    ConfigEditor editor(std::move(options), std::move(report));
    NIGHTCAP_TRY(text, editor.ReadDisk());
    NIGHTCAP_TRY_VOID(editor.Adopt(std::move(text)));
    return editor;
}

Result<std::string> ConfigEditor::ReadDisk() const {
    config::ConfigText read = config::ReadConfigText(options_.config_file);
    if (!read) return fail(read.error);
    return std::move(read.text);
}

Result<void> ConfigEditor::Adopt(std::string text) {
    Result<config::YamlDocument> document = config::YamlDocument::Parse(text);
    if (!document) return fail(options_.config_file.string() + ": " + document.error().message);
    Raw raw;
    for (const std::string& key : TrackedKeys()) {
        Result<std::optional<std::string>> value = document->get(key);
        raw[key] = value ? std::move(*value) : std::nullopt;
    }
    raw_ = std::move(raw);
    text_ = std::move(text);
    conflicts_.clear();
    return {};
}

std::optional<std::string> ConfigEditor::RawValue(std::string_view key) const {
    if (const Setting* setting = FindSetting(key); setting != nullptr && setting->parts.size() == 2) {
        const auto first = RawValue(setting->parts[0]);
        const auto second = RawValue(setting->parts[1]);
        if (!first || !second) return std::nullopt;
        return *first + ":" + *second;
    }
    const auto found = raw_.find(key);
    return found == raw_.end() ? std::nullopt : found->second;
}

Value ConfigEditor::Stored(std::string_view key) const {
    const Setting* setting = FindSetting(key);
    const std::optional<std::string> raw = RawValue(key);
    if (setting == nullptr) return raw ? Value(*raw) : Value();
    if (!raw && !setting->legacy_key.empty()) {
        const std::optional<std::string> legacy = RawValue(setting->legacy_key);
        if (legacy && setting->legacy_values.empty()) return *legacy == "notice" || *legacy == "always";
        for (const Alias& alias : setting->legacy_values) {
            if (legacy && *legacy == alias.spelling) return ParseValue(*setting, alias.value);
        }
    }
    if (!raw) {
        if (Value themed = ThemeDefault(key); !std::holds_alternative<std::monostate>(themed)) return themed;
    }
    return ParseValue(*setting, raw);
}

Value ConfigEditor::ThemeDefault(std::string_view key) const {
    const auto found = theme_defaults_.find(key);
    return found == theme_defaults_.end() ? Value() : found->second;
}

ChangeSet ConfigEditor::SetThemeDefaults(ThemeDefaults defaults) {
    const Snapshot before = Rows();
    theme_defaults_ = std::move(defaults);
    return Diff(before);
}

Value ConfigEditor::Get(std::string_view key) const {
    const Setting* setting = FindSetting(key);
    if (setting == nullptr) return Stored(key);
    Value value = EffectiveValue(*setting, Stored(key));
    if (const auto* number = std::get_if<std::int64_t>(&value); number != nullptr && setting->floor > 0) {
        return ShownNumber(*setting, *number, IsRequired(key));
    }
    return value;
}

bool ConfigEditor::IsRequired(std::string_view key) const {
    const Setting* setting = FindSetting(key);
    return setting != nullptr &&
           settings::IsRequired(*setting, [this](std::string_view other) { return Stored(other); });
}

bool ConfigEditor::IsSet(std::string_view key) const {
    const Setting* setting = FindSetting(key);
    if (setting != nullptr && !setting->parts.empty()) return RawValue(setting->parts[0]).has_value();
    return RawValue(key).has_value();
}

bool ConfigEditor::IsActive(std::string_view key) const {
    const Setting* setting = FindSetting(key);
    if (setting == nullptr) return true;
    return settings::IsActive(*setting, [this](std::string_view other) { return Stored(other); });
}

bool ConfigEditor::IsChanged(std::string_view key) const {
    const Setting* setting = FindSetting(key);
    return setting != nullptr && setting->stores_value() && !SameValue(*setting, Stored(key), ThemeDefault(key));
}

ConfigEditor::Snapshot ConfigEditor::Rows() const {
    Snapshot rows;
    for (const Setting& setting : Catalogue()) {
        if (!setting.stores_value()) continue;
        rows[setting.key] = {
            Stored(setting.key), IsActive(setting.key), Conflict(setting.key).has_value(), IsRequired(setting.key)};
    }
    for (const Setting& setting : Catalogue()) {
        if (!setting.stores_value()) rows[setting.key] = {Value(), IsActive(setting.key), false};
    }
    return rows;
}

ChangeSet ConfigEditor::Diff(const Snapshot& before) const {
    ChangeSet changes;
    for (const auto& [key, now] : Rows()) {
        const RowState& was = before.at(key);
        if (!(was.value == now.value)) {
            changes.values.emplace_back(key);
            if (FindSetting(key)->applies == Applies::kRestart) changes.needs_restart = true;
        } else if (was.required != now.required) {
            changes.values.emplace_back(key);  // shown differently, though stored the same
        }
        if (was.active != now.active) changes.enabled.emplace_back(key);
        if (was.conflict != now.conflict) changes.conflicts.emplace_back(key);
    }
    return changes;
}

Result<ChangeSet> ConfigEditor::Set(std::string_view key, const Value& value) {
    const Setting* setting = FindSetting(key);
    if (setting == nullptr || !setting->stores_value()) return fail(std::string(key) + " is not a setting");
    const Value themed = ThemeDefault(key);
    const bool theme_value = !std::holds_alternative<std::monostate>(themed) && SameValue(*setting, value, themed);
    NIGHTCAP_TRY(edits, BuildEdits(*setting, theme_value ? Value() : value));
    return Apply(std::move(edits));
}

Result<ChangeSet> ConfigEditor::Reset(std::string_view key) { return Set(key, Value()); }

Result<ChangeSet> ConfigEditor::Apply(std::vector<config::Edit> edits) {
    const config::TextEdit candidate = config::ApplyConfigEdits(text_, edits);
    if (!candidate) return fail(candidate.error);
    if (candidate.text == text_) return ChangeSet{};
    if (std::optional<std::string> refusal = Refusal(candidate.text)) return fail(std::move(*refusal));
    std::vector<config::Edit> inverse;
    for (const config::Edit& edit : edits) inverse.push_back({edit.key, RawValue(edit.key)});
    std::vector<config::Edit> with_retired = edits;
    for (config::Edit& retired : config::RetiredKeyEdits(text_)) with_retired.push_back(std::move(retired));
    config::TextEdit expected = config::ApplyConfigEdits(text_, with_retired);
    if (!expected) expected = candidate;
    const config::TextEdit saved = config::SaveConfigEdits(options_.config_file, text_, edits);
    if (!saved) return fail(saved.error);
    if (saved.text == text_) return ChangeSet{};
    const Snapshot before = Rows();
    std::string old = text_;
    const bool merged = saved.text != expected.text;
    Raw ours;
    const bool compare = merged && Adopt(expected.text).has_value();
    if (compare) ours = raw_;
    NIGHTCAP_TRY_VOID(Adopt(saved.text));
    undo_.push_back(
        {std::move(edits), std::move(inverse), merged ? std::nullopt : std::optional<std::string>(std::move(old)),
         saved.text});
    while (undo_.size() > options_.history_depth) undo_.pop_front();
    redo_.clear();
    if (compare) DropEntriesChangedOnDisk(ours, raw_);
    ++saved_;
    return Diff(before);
}

Result<ChangeSet> ConfigEditor::Refresh() {
    NIGHTCAP_TRY(disk, ReadDisk());
    if (disk == text_) return ChangeSet{};
    const Snapshot before = Rows();
    const Raw held = raw_;
    NIGHTCAP_TRY_VOID(Adopt(std::move(disk)));
    DropEntriesChangedOnDisk(held, raw_);
    return Diff(before);
}

}
