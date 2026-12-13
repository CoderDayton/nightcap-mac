// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/config/yaml_document.h"
#include "nightcap/settings/schema.h"

namespace nightcap::settings {

struct ChangeSet {
    std::vector<std::string> values;
    std::vector<std::string> enabled;
    std::vector<std::string> conflicts;
    bool needs_restart = false;

    bool empty() const { return values.empty() && enabled.empty() && conflicts.empty(); }
};

enum class FirstRun { kExisting, kCreated, kImported, kSkipped };

struct OpenReport {
    FirstRun first_run = FirstRun::kExisting;
    std::string reason;
};

using ConfigValidator = std::function<std::optional<std::string>(std::string_view candidate)>;

struct ConfigEditorOptions {
    std::filesystem::path config_file;
    std::filesystem::path config_file_0x;
    std::vector<ConfigValidator> validators;
    std::size_t history_depth = 100;
};

class ConfigEditor {
public:
    static Result<ConfigEditor> Open(ConfigEditorOptions options);

    const OpenReport& open_report() const { return report_; }
    const std::filesystem::path& file() const { return options_.config_file; }
    const std::string& text() const { return text_; }
    std::size_t saved_changes() const { return saved_; }

    Value Stored(std::string_view key) const;
    Value Get(std::string_view key) const;
    bool IsSet(std::string_view key) const;
    bool IsActive(std::string_view key) const;
    bool IsRequired(std::string_view key) const;
    bool IsChanged(std::string_view key) const;
    std::optional<std::string> Conflict(std::string_view key) const;
    std::optional<std::string> Check(std::string_view key, const Value& value) const;

    Result<ChangeSet> Set(std::string_view key, const Value& value);
    Result<ChangeSet> Reset(std::string_view key);
    Result<ChangeSet> Refresh();

    // What the launcher's theme gives its look keys. A key missing from the file takes the theme's value, and
    // setting it back to that value takes it out again, so the next theme shows through. Writes nothing.
    using ThemeDefaults = std::map<std::string, Value, std::less<>>;
    ChangeSet SetThemeDefaults(ThemeDefaults defaults);

    bool CanUndo() const { return !undo_.empty(); }
    bool CanRedo() const { return !redo_.empty(); }
    Result<ChangeSet> Undo();
    Result<ChangeSet> Redo();

private:
    struct Entry {
        std::vector<config::Edit> forward;
        std::vector<config::Edit> inverse;
        std::optional<std::string> before;
        std::string after;
    };
    struct RowState {
        Value value;
        bool active = true;
        bool conflict = false;
        bool required = false;
    };
    using Raw = std::map<std::string, std::optional<std::string>, std::less<>>;
    using Snapshot = std::map<std::string_view, RowState>;

    ConfigEditor(ConfigEditorOptions options, OpenReport report);

    Result<void> Adopt(std::string text);
    std::optional<std::string> RawValue(std::string_view key) const;
    Result<std::vector<config::Edit>> BuildEdits(const Setting& setting, const Value& value) const;
    std::optional<std::string> Refusal(std::string_view candidate) const;
    std::optional<std::string> FindConflict(std::string_view key) const;
    Snapshot Rows() const;
    // The theme's value for `key`, or nothing to use the schema's default.
    Value ThemeDefault(std::string_view key) const;
    ChangeSet Diff(const Snapshot& before) const;
    Result<ChangeSet> Apply(std::vector<config::Edit> edits);
    Result<ChangeSet> Replay(std::deque<Entry>& from, std::deque<Entry>& to, bool undo);
    void DropEntriesChangedOnDisk(const Raw& held, const Raw& disk);
    Result<std::string> ReadDisk() const;

    ConfigEditorOptions options_;
    OpenReport report_;
    std::string text_;
    Raw raw_;
    mutable std::map<std::string, std::optional<std::string>, std::less<>> conflicts_;
    std::size_t saved_ = 0;
    std::deque<Entry> undo_;
    std::deque<Entry> redo_;
    ThemeDefaults theme_defaults_;
};

}
