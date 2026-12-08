// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/config/fflags.h"
#include "nightcap/runtime/file_transaction.h"
#include "nightcap/settings/fflags/preset.h"

namespace nightcap::settings {

struct FFlagsFiles {
    std::filesystem::path fflags;
    std::filesystem::path presets;
    std::filesystem::path journal;
    std::filesystem::path lock;

    static FFlagsFiles In(const std::filesystem::path& config_root);
};

enum class FFlagsOpened { kAsSaved, kRegenerated, kTookInHandEdit, kNotFlags };

class FFlagsEditor {
public:
    static Result<FFlagsEditor> Open(FFlagsFiles files, const runtime::CommitFault& fault = {});

    FFlagsOpened opened() const { return opened_; }
    const std::optional<config::FflagsFault>& text_fault() const { return text_fault_; }
    const PresetState& staged() const { return staged_; }
    const PresetState& saved() const { return saved_; }
    std::vector<FlagRow> Rows(std::string_view preset) const;
    bool IsDirty() const;
    std::size_t ChangeCount() const;
    void Discard();
    Result<bool> ChangedOnDisk() const;

    PresetResult Create(std::string_view name);
    PresetResult Rename(std::string_view from, std::string_view to);
    PresetResult Duplicate(std::string_view from, std::string_view to);
    PresetResult Delete(std::string_view name);
    PresetResult Switch(std::string_view name);
    PresetResult AddCatalogFlag(std::string_view preset, std::string_view flag);
    PresetResult SetFlag(std::string_view preset, std::string_view name, const FlagValue& value);
    PresetResult SetOn(std::string_view preset, std::string_view row, bool on);
    PresetResult SetLevel(std::string_view preset, std::string_view row, std::size_t level);
    PresetResult SetNumber(std::string_view preset, std::string_view row, std::int64_t number);
    PresetResult RemoveRow(std::string_view preset, std::string_view row);

    std::string Text() const;
    std::expected<void, config::FflagsFault> ApplyText(std::string_view text);

    Result<runtime::CommitOutcome> Save(std::stop_token stop = {}, const runtime::CommitFault& fault = {});

private:
    FFlagsEditor() = default;

    void Touched(std::string_view preset);
    Result<runtime::CommitOutcome> Write(std::string fflags_text, std::string presets_text,
                                         const runtime::CommitFault& fault, std::stop_token stop);

    FFlagsFiles files_;
    PresetState saved_;
    PresetState staged_;
    std::string disk_fflags_;
    std::string disk_presets_;
    std::optional<std::string> staged_text_;
    std::optional<config::FflagsFault> text_fault_;
    FFlagsOpened opened_ = FFlagsOpened::kAsSaved;
};

}
