// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/runtime/file_transaction.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <random>
#include <set>
#include <string_view>
#include <utility>

#include "nightcap/base/fd.h"
#include "nightcap/runtime/text_file.h"

namespace nightcap::runtime {
namespace {

namespace fs = std::filesystem;

constexpr std::string_view kMagic = "nightcap-transaction 1";
constexpr std::string_view kPrepared = "prepared";
constexpr std::string_view kCommitted = "committed";
constexpr std::size_t kCopyChunk = 1U << 20;

struct Entry {
    fs::path target;
    fs::path staged;
    fs::path backup;
};

struct Journal {
    bool committed = false;
    std::vector<Entry> entries;
};

std::string Escape(const std::string& text) {
    std::string out;
    for (const char c : text) {
        if (c == '%')
            out += "%25";
        else if (c == '\n')
            out += "%0A";
        else if (c == '\t')
            out += "%09";
        else
            out += c;
    }
    return out;
}

std::string Unescape(std::string_view text) {
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const std::string_view code = text.substr(i, 3);
        const char decoded = code == "%25" ? '%' : code == "%0A" ? '\n' : code == "%09" ? '\t' : '\0';
        out += decoded != '\0' ? decoded : text[i];
        if (decoded != '\0') i += 2;
    }
    return out;
}

std::string Serialize(const Journal& journal) {
    std::string out = std::string(kMagic) + "\n" + std::string(journal.committed ? kCommitted : kPrepared) + "\n";
    for (const Entry& entry : journal.entries) {
        out += Escape(entry.target.string()) + "\t" + Escape(entry.staged.string()) + "\t" +
               Escape(entry.backup.string()) + "\n";
    }
    return out;
}

Result<Journal> Parse(const fs::path& file, std::string_view text) {
    const auto bad = [&] { return fail(file.string() + ": not a transaction journal"); };
    std::vector<std::string_view> lines;
    for (std::size_t start = 0; start < text.size();) {
        const std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos) return bad();
        lines.push_back(text.substr(start, end - start));
        start = end + 1;
    }
    if (lines.size() < 2 || lines[0] != kMagic || (lines[1] != kPrepared && lines[1] != kCommitted)) return bad();
    Journal journal{lines[1] == kCommitted, {}};
    for (std::size_t i = 2; i < lines.size(); ++i) {
        const std::size_t first = lines[i].find('\t');
        const std::size_t second = first == std::string_view::npos ? first : lines[i].find('\t', first + 1);
        if (second == std::string_view::npos || first == 0) return bad();
        journal.entries.push_back(
            {Unescape(lines[i].substr(0, first)), Unescape(lines[i].substr(first + 1, second - first - 1)),
             Unescape(lines[i].substr(second + 1))});
    }
    return journal;
}

bool Exists(const fs::path& path) {
    struct stat info{};
    return ::lstat(path.c_str(), &info) == 0;
}

Result<void> Unlink(const fs::path& path) {
    if (path.empty() || ::unlink(path.c_str()) == 0 || errno == ENOENT) return {};
    return fail(path.string() + ": " + ErrnoMessage("cannot remove the file", errno));
}

Result<void> Rename(const fs::path& from, const fs::path& to) {
    if (::rename(from.c_str(), to.c_str()) == 0) return {};
    return fail(to.string() + ": " + ErrnoMessage("cannot replace the file", errno));
}

void SyncDirectories(const std::vector<Entry>& entries, const fs::path& journal) {
    std::set<fs::path> directories{journal.parent_path()};
    for (const Entry& entry : entries) directories.insert(entry.target.parent_path());
    for (const fs::path& directory : directories) {
        const UniqueFd fd(::open(directory.empty() ? "." : directory.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
        if (fd.get() >= 0) (void)::fsync(fd.get());
    }
}

Result<void> StageContents(const fs::path& staged, std::string_view contents) {
    UniqueFd fd(::open(staged.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600));
    if (fd.get() < 0) return fail(staged.string() + ": " + ErrnoMessage("cannot create the file", errno));
    if (!WriteAll(fd.get(), contents) || ::fsync(fd.get()) != 0 || ::close(fd.release()) != 0) {
        return fail(staged.string() + ": " + ErrnoMessage("cannot write the file", errno));
    }
    return {};
}

Result<CommitOutcome> StageCopy(const fs::path& staged, const fs::path& source, const std::stop_token& stop) {
    const UniqueFd in(::open(source.c_str(), O_RDONLY | O_CLOEXEC));
    if (in.get() < 0) return fail(source.string() + ": " + ErrnoMessage("cannot open the file", errno));
    UniqueFd out(::open(staged.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644));
    if (out.get() < 0) return fail(staged.string() + ": " + ErrnoMessage("cannot create the file", errno));
    std::vector<char> buffer(kCopyChunk);
    for (;;) {
        if (stop.stop_requested()) return CommitOutcome::kCancelled;
        const ssize_t got = ::read(in.get(), buffer.data(), buffer.size());
        if (got < 0 && errno == EINTR) continue;
        if (got < 0) return fail(source.string() + ": " + ErrnoMessage("cannot read the file", errno));
        if (got == 0) break;
        if (!WriteAll(out.get(), std::string_view(buffer.data(), static_cast<std::size_t>(got)))) {
            return fail(staged.string() + ": " + ErrnoMessage("cannot write the file", errno));
        }
    }
    if (::fsync(out.get()) != 0 || ::close(out.release()) != 0) {
        return fail(staged.string() + ": " + ErrnoMessage("cannot write the file", errno));
    }
    return CommitOutcome::kCommitted;
}

std::string TransactionId() {
    std::random_device device;
    const auto random = (static_cast<unsigned long long>(device()) << 32U) | device();
    char text[48];
    std::snprintf(text, sizeof(text), "%d-%016llx", static_cast<int>(::getpid()), random);
    return text;
}

fs::path Sibling(const fs::path& target, const std::string& id, std::string_view suffix) {
    return target.parent_path() / ("." + target.filename().string() + "." + id + std::string(suffix));
}

Result<RecoveryOutcome> Finish(const fs::path& journal_file, const Journal& journal) {
    for (const Entry& entry : journal.entries) {
        if (journal.committed) {
            if (!entry.staged.empty() && Exists(entry.staged)) NIGHTCAP_TRY_VOID(Rename(entry.staged, entry.target));
            NIGHTCAP_TRY_VOID(Unlink(entry.backup));
        } else {
            NIGHTCAP_TRY_VOID(Unlink(entry.staged));
            if (Exists(entry.backup)) NIGHTCAP_TRY_VOID(Rename(entry.backup, entry.target));
        }
    }
    SyncDirectories(journal.entries, journal_file);
    NIGHTCAP_TRY_VOID(Unlink(journal_file));
    SyncDirectories({}, journal_file);
    return journal.committed ? RecoveryOutcome::kRolledForward : RecoveryOutcome::kRolledBack;
}

}

Result<RecoveryOutcome> RecoverFileTransaction(const fs::path& journal) {
    const TextRead read = ReadTextFile(journal, true, 16U << 20);
    if (!read) return fail(journal.string() + ": " + read.error);
    if (read.missing) return RecoveryOutcome::kNothingToDo;
    NIGHTCAP_TRY(parsed, Parse(journal, read.text));
    return Finish(journal, parsed);
}

FileTransaction::FileTransaction(fs::path journal) : journal_(std::move(journal)) {}

void FileTransaction::Write(fs::path target, std::string contents) {
    changes_.push_back({std::move(target), std::move(contents), {}, false});
}

void FileTransaction::Copy(fs::path target, fs::path source) {
    changes_.push_back({std::move(target), std::nullopt, std::move(source), false});
}

void FileTransaction::Remove(fs::path target) { changes_.push_back({std::move(target), std::nullopt, {}, true}); }

Result<CommitOutcome> FileTransaction::Commit(std::stop_token stop, const CommitFault& fault) {
    const auto killed = [&](CommitStep step, std::size_t index) { return fault && fault(step, index); };
    const auto crash = [] { return fail("the commit stopped as if the process had been killed"); };
    NIGHTCAP_TRY_VOID(RecoverFileTransaction(journal_));
    if (changes_.empty()) return CommitOutcome::kCommitted;
    const std::string id = TransactionId();
    Journal journal;
    for (const Change& change : changes_) {
        journal.entries.push_back(
            {change.target, change.remove ? fs::path() : Sibling(change.target, id, ".new"),
             Sibling(change.target, id, ".old")});
    }
    const auto roll_back = [&](Error error) -> Result<CommitOutcome> {
        (void)Finish(journal_, journal);
        return std::unexpected(std::move(error));
    };
    NIGHTCAP_TRY_VOID(AtomicWritePrivate(journal_, Serialize(journal)));
    if (killed(CommitStep::kJournalWritten, 0)) return crash();
    for (std::size_t i = 0; i < changes_.size(); ++i) {
        const Change& change = changes_[i];
        if (change.remove) continue;
        if (stop.stop_requested())
            return Finish(journal_, journal).transform([](auto) { return CommitOutcome::kCancelled; });
        Result<CommitOutcome> staged = change.contents
                                           ? StageContents(journal.entries[i].staged, *change.contents).transform([] {
                                                 return CommitOutcome::kCommitted;
                                             })
                                           : StageCopy(journal.entries[i].staged, change.source, stop);
        if (!staged) return roll_back(staged.error());
        if (*staged == CommitOutcome::kCancelled) {
            return Finish(journal_, journal).transform([](auto) { return CommitOutcome::kCancelled; });
        }
        if (killed(CommitStep::kStaged, i)) return crash();
    }
    if (stop.stop_requested())
        return Finish(journal_, journal).transform([](auto) { return CommitOutcome::kCancelled; });
    for (std::size_t i = 0; i < journal.entries.size(); ++i) {
        const Entry& entry = journal.entries[i];
        if (Exists(entry.target)) {
            if (Result<void> moved = Rename(entry.target, entry.backup); !moved) return roll_back(moved.error());
        }
        if (killed(CommitStep::kMovedAside, i)) return crash();
    }
    SyncDirectories(journal.entries, journal_);
    journal.committed = true;
    if (Result<void> marked = AtomicWritePrivate(journal_, Serialize(journal)); !marked) {
        journal.committed = false;
        return roll_back(marked.error());
    }
    if (killed(CommitStep::kCommitted, 0)) return crash();
    for (std::size_t i = 0; i < journal.entries.size(); ++i) {
        const Entry& entry = journal.entries[i];
        if (!entry.staged.empty()) {
            if (Result<void> placed = Rename(entry.staged, entry.target); !placed) {
                NIGHTCAP_TRY_VOID(Finish(journal_, journal));
                return CommitOutcome::kCommitted;
            }
        }
        if (killed(CommitStep::kInstalled, i)) return crash();
    }
    NIGHTCAP_TRY_VOID(Finish(journal_, journal));
    if (killed(CommitStep::kCleanedUp, 0)) return crash();
    return CommitOutcome::kCommitted;
}

}
