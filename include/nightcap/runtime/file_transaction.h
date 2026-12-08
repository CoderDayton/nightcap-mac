// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

#include "nightcap/base/result.h"

namespace nightcap::runtime {

enum class CommitStep { kJournalWritten, kStaged, kMovedAside, kCommitted, kInstalled, kCleanedUp };

enum class CommitOutcome { kCommitted, kCancelled };

enum class RecoveryOutcome { kNothingToDo, kRolledBack, kRolledForward };

using CommitFault = std::function<bool(CommitStep step, std::size_t index)>;

class FileTransaction {
public:
    explicit FileTransaction(std::filesystem::path journal);

    void Write(std::filesystem::path target, std::string contents);
    void Copy(std::filesystem::path target, std::filesystem::path source);
    void Remove(std::filesystem::path target);

    bool empty() const { return changes_.empty(); }
    const std::filesystem::path& journal() const { return journal_; }

    Result<CommitOutcome> Commit(std::stop_token stop = {}, const CommitFault& fault = {});

private:
    struct Change {
        std::filesystem::path target;
        std::optional<std::string> contents;
        std::filesystem::path source;
        bool remove = false;
    };

    std::filesystem::path journal_;
    std::vector<Change> changes_;
};

Result<RecoveryOutcome> RecoverFileTransaction(const std::filesystem::path& journal);

}
