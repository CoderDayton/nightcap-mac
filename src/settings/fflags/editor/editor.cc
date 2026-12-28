// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <chrono>

#include "nightcap/config/config_file.h"
#include "nightcap/instance/instance_lock.h"
#include "nightcap/settings/fflags/editor.h"
#include "presets_file.h"

namespace nightcap::settings {
namespace {

using namespace fflags_internal;

constexpr auto kLockWait = std::chrono::seconds(5);

Result<instance::InstanceLock> Lock(const std::filesystem::path& file) {
    NIGHTCAP_TRY(lock, instance::InstanceLock::acquire_within(file, kLockWait));
    if (!lock.owned()) return fail("Another Nightcap window is saving your flags. Try again in a moment.");
    return lock;
}

Result<std::string> ReadOptional(const std::filesystem::path& file, bool& missing) {
    config::ConfigText read = config::ReadOptionalTextFile(file, config::kMaximumFflagsBytes);
    if (!read) return fail(read.error);
    missing = read.missing;
    return std::move(read.text);
}

}

FFlagsFiles FFlagsFiles::In(const std::filesystem::path& config_root) {
    return {
        config_root / "fflags.json", config_root / "fflags-presets.json", config_root / ".fflags.journal",
        config_root / ".fflags.json.lock"};
}

Result<FFlagsEditor> FFlagsEditor::Open(FFlagsFiles files, const runtime::CommitFault& fault) {
    FFlagsEditor editor;
    editor.files_ = std::move(files);
    NIGHTCAP_TRY(lock, Lock(editor.files_.lock));
    NIGHTCAP_TRY_VOID(runtime::RecoverFileTransaction(editor.files_.journal));
    bool missing = false;
    bool presets_missing = false;
    NIGHTCAP_TRY(fflags, ReadOptional(editor.files_.fflags, missing));
    NIGHTCAP_TRY(presets, ReadOptional(editor.files_.presets, presets_missing));
    if (!IsUtf8Text(fflags))
        return fail("fflags.json is not UTF-8 text. Fix or remove " + editor.files_.fflags.string());
    Result<PresetsFile> parsed = ParsePresetsFile(presets);
    if (!parsed) return fail(parsed.error().message + ". Fix or remove " + editor.files_.presets.string());
    editor.disk_fflags_ = fflags;
    editor.disk_presets_ = presets;
    PresetState state = std::move(parsed->state);
    std::optional<std::string> fflags_to_write;
    if (missing && !state.presets.empty()) {
        if (state.Find(state.active) == nullptr) state.active = state.presets.front().name;
        fflags_to_write = FFlagsText(*state.Find(state.active));
        editor.opened_ = FFlagsOpened::kRegenerated;
    } else if (auto flags = FlagsInText(fflags); !flags) {
        editor.text_fault_ = flags.error();
        editor.opened_ = FFlagsOpened::kNotFlags;
    } else if (parsed->fflags_hash != TextHash(fflags) || state.Find(state.active) == nullptr) {
        Reconcile(state, *flags);
        if (!missing || !presets_missing) editor.opened_ = FFlagsOpened::kTookInHandEdit;
    }
    editor.saved_ = state;
    editor.staged_ = std::move(state);
    if (editor.opened_ == FFlagsOpened::kRegenerated || editor.opened_ == FFlagsOpened::kTookInHandEdit) {
        const std::string written = fflags_to_write.value_or(fflags);
        NIGHTCAP_TRY(outcome, editor.Write(written, PresetsFileText(editor.staged_, TextHash(written)), fault, {}));
        (void)outcome;
    }
    return editor;
}

Result<runtime::CommitOutcome> FFlagsEditor::Write(std::string fflags_text, std::string presets_text,
                                                   const runtime::CommitFault& fault, std::stop_token stop) {
    runtime::FileTransaction transaction(files_.journal);
    if (fflags_text != disk_fflags_) transaction.Write(files_.fflags, fflags_text);
    if (presets_text != disk_presets_) transaction.Write(files_.presets, presets_text);
    NIGHTCAP_TRY(outcome, transaction.Commit(std::move(stop), fault));
    if (outcome == runtime::CommitOutcome::kCommitted) {
        disk_fflags_ = std::move(fflags_text);
        disk_presets_ = std::move(presets_text);
    }
    return outcome;
}

std::vector<FlagRow> FFlagsEditor::Rows(std::string_view preset) const {
    const Preset* found = staged_.Find(preset);
    return found == nullptr ? std::vector<FlagRow>() : PresetRows(*found);
}

bool FFlagsEditor::IsDirty() const { return staged_ != saved_ || staged_text_.has_value(); }

std::size_t FFlagsEditor::ChangeCount() const {
    std::size_t count = staged_.active != saved_.active ? 1 : 0;
    for (const Preset& preset : staged_.presets) {
        const Preset* before = saved_.Find(preset.name);
        if (before == nullptr) {
            ++count;
            continue;
        }
        for (const PresetFlag& flag : preset.flags) {
            const auto old = std::ranges::find(before->flags, flag.name, &PresetFlag::name);
            if (old == before->flags.end() || !(*old == flag)) ++count;
        }
        for (const PresetFlag& flag : before->flags) {
            if (std::ranges::find(preset.flags, flag.name, &PresetFlag::name) == preset.flags.end()) ++count;
        }
    }
    for (const Preset& preset : saved_.presets) {
        if (staged_.Find(preset.name) == nullptr) ++count;
    }
    return count == 0 && IsDirty() ? 1 : count;
}

void FFlagsEditor::Discard() {
    staged_ = saved_;
    staged_text_.reset();
}

Result<bool> FFlagsEditor::ChangedOnDisk() const {
    bool missing = false;
    NIGHTCAP_TRY(fflags, ReadOptional(files_.fflags, missing));
    NIGHTCAP_TRY(presets, ReadOptional(files_.presets, missing));
    return fflags != disk_fflags_ || presets != disk_presets_;
}

std::string FFlagsEditor::Text() const {
    if (staged_text_) return *staged_text_;
    const Preset* active = staged_.Find(staged_.active);
    if (text_fault_ || active == nullptr) return disk_fflags_.empty() ? std::string("{\n}\n") : disk_fflags_;
    const auto flags = FlagsInText(disk_fflags_);
    if (flags && !disk_fflags_.empty() && HoldsFlags(*active, *flags)) return disk_fflags_;
    return FFlagsText(*active);
}

std::expected<void, config::FflagsFault> FFlagsEditor::ApplyText(std::string_view text) {
    auto flags = FlagsInText(text);
    if (!flags) return std::unexpected(flags.error());
    for (const PresetFlag& flag : *flags) {
        if (!FitsFlagType(flag.name, flag.value)) {
            config::FflagsFault fault;
            fault.kind = config::FflagsFault::Kind::kOutOfRange;
            fault.name = flag.name;
            return std::unexpected(std::move(fault));
        }
    }
    Reconcile(staged_, *flags);
    staged_text_ = std::string(text);
    text_fault_.reset();
    return {};
}

Result<runtime::CommitOutcome> FFlagsEditor::Save(std::stop_token stop, const runtime::CommitFault& fault) {
    if (text_fault_) return fail(text_fault_->message() + ". Fix it as text.");
    const std::string fflags_text = Text();
    const std::string presets_text = PresetsFileText(staged_, TextHash(fflags_text));
    NIGHTCAP_TRY(lock, Lock(files_.lock));
    NIGHTCAP_TRY_VOID(runtime::RecoverFileTransaction(files_.journal));
    bool missing = false;
    NIGHTCAP_TRY(fflags, ReadOptional(files_.fflags, missing));
    NIGHTCAP_TRY(presets, ReadOptional(files_.presets, missing));
    if (fflags != disk_fflags_ || presets != disk_presets_) {
        return fail("Your flags changed on disk since they were opened. Open them again to see the change.");
    }
    NIGHTCAP_TRY(outcome, Write(fflags_text, presets_text, fault, std::move(stop)));
    if (outcome == runtime::CommitOutcome::kCommitted) {
        saved_ = staged_;
        staged_text_.reset();
    }
    return outcome;
}

}
