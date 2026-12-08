// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>

#include "nightcap/config/config_file.h"
#include "nightcap/settings/config_editor.h"

namespace nightcap::settings {

Result<ChangeSet> ConfigEditor::Undo() { return Replay(undo_, redo_, true); }

Result<ChangeSet> ConfigEditor::Redo() { return Replay(redo_, undo_, false); }

Result<ChangeSet> ConfigEditor::Replay(std::deque<Entry>& from, std::deque<Entry>& to, bool undo) {
    if (from.empty()) return ChangeSet{};
    Entry entry = std::move(from.back());
    from.pop_back();
    const Snapshot before = Rows();
    const std::string old = text_;
    std::string result;
    bool whole = entry.before.has_value() && text_ == (undo ? entry.after : *entry.before);
    if (whole) {
        const std::string target = undo ? *entry.before : entry.after;
        if (std::optional<std::string> refusal = Refusal(target)) {
            from.push_back(std::move(entry));
            return fail(std::move(*refusal));
        }
        const config::SaveResult saved = config::SaveConfigText(options_.config_file, text_, target);
        if (saved) {
            result = target;
        } else if (!saved.changed_on_disk) {
            from.push_back(std::move(entry));
            return fail(saved.error);
        } else {
            whole = false;
        }
    }
    if (!whole) {
        const std::vector<config::Edit>& edits = undo ? entry.inverse : entry.forward;
        const config::TextEdit candidate = config::ApplyConfigEdits(text_, edits);
        if (candidate && candidate.text != text_) {
            if (std::optional<std::string> refusal = Refusal(candidate.text)) {
                from.push_back(std::move(entry));
                return fail(std::move(*refusal));
            }
        }
        const config::TextEdit saved = config::SaveConfigEdits(options_.config_file, text_, edits);
        if (!saved) {
            from.push_back(std::move(entry));
            if (Result<std::string> disk = ReadDisk(); disk && *disk != text_) {
                const Raw held = raw_;
                if (Adopt(std::move(*disk))) DropEntriesChangedOnDisk(held, raw_);
            }
            return fail(saved.error);
        }
        result = saved.text;
        entry.before.reset();
    }
    NIGHTCAP_TRY_VOID(Adopt(result));
    if (result != old) ++saved_;
    to.push_back(std::move(entry));
    return Diff(before);
}

void ConfigEditor::DropEntriesChangedOnDisk(const Raw& held, const Raw& disk) {
    const auto changed = [&](const Entry& entry) {
        return std::ranges::any_of(entry.forward, [&](const config::Edit& edit) {
            const auto was = held.find(edit.key);
            const auto now = disk.find(edit.key);
            const std::optional<std::string> a = was == held.end() ? std::nullopt : was->second;
            const std::optional<std::string> b = now == disk.end() ? std::nullopt : now->second;
            return a != b;
        });
    };
    std::erase_if(undo_, changed);
    std::erase_if(redo_, changed);
}

}
