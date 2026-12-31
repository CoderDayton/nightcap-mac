// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/config/config_file.h"

#include <fcntl.h>
#include <stdio.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <utility>
#include <vector>

#include "file_ops.h"
#include "keys.h"
#include "nightcap/base/fd.h"
#include "nightcap/config/load.h"
#include "nightcap/runtime/text_file.h"

namespace nightcap::config {
namespace {

namespace fs = std::filesystem;

int RenameNoReplace(const char* from, const char* to) {
    return ::renameat2(AT_FDCWD, from, AT_FDCWD, to, RENAME_NOREPLACE);
}

std::string Named(const fs::path& file, std::string_view message) {
    return file.string() + ": " + std::string(message);
}

std::string WithFullPath(const fs::path& file, std::string message) {
    const std::string short_name = file.filename().string() + ": ";
    if (message.starts_with(short_name)) message.erase(0, short_name.size());
    return Named(file, message);
}

std::string SizeText(std::size_t limit) {
    if (limit % (1024U * 1024U) == 0) return std::to_string(limit / (1024U * 1024U)) + " MiB";
    return std::to_string(limit) + " bytes";
}

fs::path DirectoryOf(const fs::path& file) { return file.has_parent_path() ? file.parent_path() : fs::path("."); }

bool WriteEverything(int fd, std::string_view bytes) {
    while (!bytes.empty()) {
        const ssize_t wrote = CurrentFileOps().write(fd, bytes.data(), bytes.size());
        if (wrote < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        bytes.remove_prefix(static_cast<std::size_t>(wrote));
    }
    return true;
}

void SyncDirectory(const fs::path& file) {
    const UniqueFd fd(::open(DirectoryOf(file).c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    if (fd.get() >= 0) (void)CurrentFileOps().fsync(fd.get());
}

Result<fs::path> WriteTemporary(const fs::path& file, std::string_view bytes) {
    std::string pattern = (DirectoryOf(file) / ("." + file.filename().string() + ".tmp.XXXXXX")).string();
    UniqueFd fd(::mkostemp(pattern.data(), O_CLOEXEC));
    if (fd.get() < 0) return fail(Named(file, runtime::ErrnoMessage("cannot create a temporary copy", errno)));
    int error = 0;
    if (::fchmod(fd.get(), S_IRUSR | S_IWUSR) != 0 || !WriteEverything(fd.get(), bytes) ||
        CurrentFileOps().fsync(fd.get()) != 0) {
        error = errno;
    } else if (::close(fd.release()) != 0) {
        error = errno;
    }
    if (error != 0) {
        ::unlink(pattern.c_str());
        return fail(Named(file, runtime::ErrnoMessage("cannot write a temporary copy", error)));
    }
    return fs::path(pattern);
}

Result<UniqueFd> Lock(const fs::path& file) {
    const fs::path lock = DirectoryOf(file) / ("." + file.filename().string() + ".lock");
    UniqueFd fd(::open(lock.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, S_IRUSR | S_IWUSR));
    if (fd.get() < 0) return fail(Named(file, runtime::ErrnoMessage("cannot lock the file", errno)));
    while (::flock(fd.get(), LOCK_EX) != 0) {
        if (errno != EINTR) return fail(Named(file, runtime::ErrnoMessage("cannot lock the file", errno)));
    }
    return fd;
}

ConfigText Read(const fs::path& file, bool missing_ok, std::size_t limit) {
    runtime::TextRead read = runtime::ReadTextFile(file, missing_ok, limit);
    ConfigText result{std::move(read.text), {}, read.missing};
    if (!read.error.empty()) {
        result.text.clear();
        result.error = WithFullPath(file, std::move(read.error));
    } else if (result.text.size() > limit) {
        result.text.clear();
        result.error = Named(file, "the file exceeds " + SizeText(limit));
    }
    return result;
}

SaveResult Save(const fs::path& file, std::string_view original, std::string_view text, const BytesCheck& check,
                std::size_t limit, bool missing_ok) {
    if (file.empty() || !file.has_filename()) return {"the path must name a file"};
    if (text.size() > limit) return {Named(file, "the new text exceeds " + SizeText(limit))};
    Result<UniqueFd> lock = Lock(file);
    if (!lock) return {lock.error().message};
    const runtime::TextRead current = runtime::ReadTextFile(file, missing_ok, original.size());
    if (!current) return {WithFullPath(file, current.error)};
    if (current.text != original) return {Named(file, "the file changed on disk since it was read"), true};
    if (check) {
        std::string refusal = check(text);
        if (!refusal.empty()) return {std::move(refusal)};
    }
    Result<fs::path> temporary = WriteTemporary(file, text);
    if (!temporary) return {temporary.error().message};
    if (CurrentFileOps().rename(temporary->c_str(), file.c_str()) != 0) {
        const int error = errno;
        ::unlink(temporary->c_str());
        return {Named(file, runtime::ErrnoMessage("cannot replace the file", error))};
    }
    SyncDirectory(file);
    return {};
}

class NoEnvironment final : public runtime::Environment {
public:
    std::optional<std::string> Get(std::string_view) const override { return std::nullopt; }
};

}

FileOps& CurrentFileOps() {
    static FileOps ops{&::write, &::fsync, &::rename, &RenameNoReplace};
    return ops;
}

ConfigText ReadConfigText(const fs::path& file) { return Read(file, false, kMaximumConfigBytes); }

ConfigText ReadOptionalTextFile(const fs::path& file, std::size_t limit) { return Read(file, true, limit); }

SaveResult SaveCheckedTextFile(const fs::path& file, std::string_view original, std::string_view text,
                               const BytesCheck& check, std::size_t limit) {
    return Save(file, original, text, check, limit, true);
}

}

namespace nightcap::config {

std::string CheckConfigBytes(std::string_view original, std::string_view candidate) {
    const NoEnvironment none;
    std::set<std::pair<std::string, std::string>> tolerated;
    for (const IgnoredKey& ignored : LoadText(none, original).ignored) tolerated.emplace(ignored.key, ignored.value);
    const LoadResult after = LoadText(none, candidate);
    if (!after) return after.error;
    for (const IgnoredKey& ignored : after.ignored) {
        if (!tolerated.contains({ignored.key, ignored.value})) return ignored.reason;
    }
    return {};
}

SaveResult SaveConfigText(const fs::path& file, std::string_view original, std::string_view text) {
    const std::string before(original);
    return Save(
        file, original, text, [&before](std::string_view candidate) { return CheckConfigBytes(before, candidate); },
        kMaximumConfigBytes, false);
}

std::vector<Edit> RetiredKeyEdits(std::string_view text) {
    std::vector<Edit> edits;
    std::set<std::string> seen;
    for (const IgnoredKey& ignored : LoadText(NoEnvironment(), text).ignored) {
        if (!ignored.retired) continue;
        const std::string section = ignored.key.substr(0, ignored.key.find('.'));
        const bool whole = std::ranges::find(keys::kRetiredSections, section) != std::end(keys::kRetiredSections);
        std::string key = whole ? section : ignored.key;
        if (seen.insert(key).second) edits.push_back({std::move(key), std::nullopt});
    }
    return edits;
}

TextEdit SaveConfigEdits(const fs::path& file, std::string_view original, std::span<const Edit> edits) {
    std::string base(original);
    for (int attempt = 0; attempt < kSaveAttempts; ++attempt) {
        std::vector<Edit> all(edits.begin(), edits.end());
        for (Edit& retired : RetiredKeyEdits(base)) all.push_back(std::move(retired));
        TextEdit edited = ApplyConfigEdits(base, all);
        if (!edited && all.size() != edits.size()) edited = ApplyConfigEdits(base, edits);
        if (!edited) return edited;
        if (edited.text == base) return edited;
        const SaveResult saved = SaveConfigText(file, base, edited.text);
        if (saved) return edited;
        if (!saved.changed_on_disk) return {{}, saved.error};
        const ConfigText disk = ReadConfigText(file);
        if (!disk) return {{}, disk.error};
        for (const Edit& edit : edits) {
            const KeyValue was = GetConfigValue(base, edit.key);
            const KeyValue now = GetConfigValue(disk.text, edit.key);
            if (was.found != now.found || was.value != now.value || was.error != now.error) {
                return {{}, Named(file, edit.key + " changed on disk since it was read")};
            }
        }
        base = disk.text;
    }
    return {{}, Named(file, "the file kept changing on disk; try again")};
}

bool SaveSetting(const fs::path& file, std::string_view key, std::string value) {
    const ConfigText read = ReadConfigText(file);
    const Edit edit{std::string(key), std::move(value)};
    const TextEdit edited = read ? SaveConfigEdits(file, read.text, std::span(&edit, 1)) : TextEdit{{}, read.error};
    if (!edited) std::fprintf(stderr, "[nightcap] %s: %s\n", edit.key.c_str(), edited.error.c_str());
    return static_cast<bool>(edited);
}

Result<bool> CreateFileOnce(const fs::path& file, std::string_view contents) {
    if (file.empty() || !file.has_filename()) return fail("the path must name a file");
    NIGHTCAP_TRY(temporary, WriteTemporary(file, contents));
    if (CurrentFileOps().rename_noreplace(temporary.c_str(), file.c_str()) == 0) {
        SyncDirectory(file);
        return true;
    }
    const int error = errno;
    ::unlink(temporary.c_str());
    if (error == EEXIST) return false;
    if (error != EINVAL && error != ENOSYS && error != EOPNOTSUPP) {
        return fail(Named(file, runtime::ErrnoMessage("cannot create the file", error)));
    }
    UniqueFd fd(::open(file.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, S_IRUSR | S_IWUSR));
    if (fd.get() < 0) {
        if (errno == EEXIST) return false;
        return fail(Named(file, runtime::ErrnoMessage("cannot create the file", errno)));
    }
    if (::fchmod(fd.get(), S_IRUSR | S_IWUSR) != 0 || !WriteEverything(fd.get(), contents) ||
        CurrentFileOps().fsync(fd.get()) != 0 || ::close(fd.release()) != 0) {
        const int failure = errno;
        ::unlink(file.c_str());
        return fail(Named(file, runtime::ErrnoMessage("cannot write the file", failure)));
    }
    SyncDirectory(file);
    return true;
}

}
