// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nightcap/runtime/roblox_cache.h"

#include <array>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace nightcap::runtime {
namespace {

namespace fs = std::filesystem;

constexpr std::string_view kStorage = "rbx-storage";
constexpr std::string_view kContentProviderPrefix = "ContentProvider_";
constexpr std::array<std::string_view, 4> kIndexFiles = {
    "rbx-storage.db", "rbx-storage.db-wal", "rbx-storage.db-shm", "rbx-storage.db-journal"};

bool is_link(const fs::path& path) {
    std::error_code error;
    return fs::is_symlink(fs::symlink_status(path, error));
}

bool is_real_directory(const fs::path& path) {
    std::error_code error;
    const fs::file_status status = fs::symlink_status(path, error);
    return !error && fs::is_directory(status);
}

std::uintmax_t regular_file_bytes(const fs::path& path) {
    std::error_code error;
    const fs::file_status status = fs::symlink_status(path, error);
    if (error || !fs::is_regular_file(status)) return 0;
    const std::uintmax_t size = fs::file_size(path, error);
    return error ? 0 : size;
}

std::uintmax_t tree_bytes(const fs::path& directory) {
    std::uintmax_t total = 0;
    std::error_code error;
    for (fs::directory_iterator it(directory, fs::directory_options::skip_permission_denied, error), end;
         !error && it != end; it.increment(error)) {
        const fs::path& entry = it->path();
        if (is_real_directory(entry)) {
            total += tree_bytes(entry);
        } else {
            total += regular_file_bytes(entry);
        }
    }
    return total;
}

std::vector<fs::path> content_provider_dirs(const fs::path& root) {
    std::vector<fs::path> found;
    std::error_code error;
    for (fs::directory_iterator it(root, error), end; !error && it != end; it.increment(error)) {
        if (it->path().filename().string().starts_with(kContentProviderPrefix) && is_real_directory(it->path())) {
            found.push_back(it->path());
        }
    }
    return found;
}

Result<void> remove_entry(const fs::path& path) {
    std::error_code error;
    fs::remove_all(path, error);
    if (error) return fail("cannot remove " + path.string() + ": " + error.message());
    return {};
}

}

fs::path RobloxDataRoot(const Paths& paths) { return paths.home() / "Library/Roblox"; }

fs::path RobloxTemporaryRoot(const Paths& paths) { return paths.cache_root() / "player"; }

fs::path StudioTemporaryRoot(const Paths& paths) { return paths.cache_root() / "studio"; }

fs::path StudioHome(const Paths& paths) { return paths.data_root() / "studio" / "mac-home"; }

fs::path ResolvedStudioHome(const Paths& paths) {
    const fs::path home = StudioHome(paths);
    std::error_code error;
    const fs::path resolved = fs::canonical(home, error);
    return error ? home : resolved;
}

fs::path RobloxDataLockPath(const Paths& paths) { return paths.state_root() / "in-use.lock"; }

Result<std::optional<RobloxDataLock>> AcquireRobloxDataLock(const fs::path& lock_file, std::chrono::milliseconds wait) {
    std::error_code made;
    if (lock_file.has_parent_path()) fs::create_directories(lock_file.parent_path(), made);
    if (made) return fail(lock_file.parent_path().string() + ": " + made.message());
    NIGHTCAP_TRY(lock, wait.count() > 0 ? instance::InstanceLock::acquire_within(lock_file, wait)
                                        : instance::InstanceLock::acquire(lock_file));
    if (!lock.owned()) return std::optional<RobloxDataLock>();
    return std::optional<RobloxDataLock>(RobloxDataLock(std::move(lock)));
}

std::uintmax_t RobloxCacheBytes(const fs::path& root) {
    std::uintmax_t total = 0;
    const fs::path storage = root / kStorage;
    if (is_real_directory(storage)) total += tree_bytes(storage);
    for (const fs::path& provider : content_provider_dirs(root)) total += tree_bytes(provider);
    for (const std::string_view index : kIndexFiles) total += regular_file_bytes(root / index);
    return total;
}

Result<std::uintmax_t> ClearRobloxCache(const RobloxDataLock&, const fs::path& root) {
    const fs::path storage = root / kStorage;
    if (is_link(storage)) return fail(storage.string() + " is a link, so it was not cleared");
    const std::uintmax_t bytes = RobloxCacheBytes(root);
    if (is_real_directory(storage)) {
        std::vector<fs::path> entries;
        std::error_code error;
        for (fs::directory_iterator it(storage, error), end; !error && it != end; it.increment(error)) {
            entries.push_back(it->path());
        }
        if (error) return fail("cannot list " + storage.string() + ": " + error.message());
        for (const fs::path& entry : entries) NIGHTCAP_TRY_VOID(remove_entry(entry));
    }
    for (const fs::path& provider : content_provider_dirs(root)) NIGHTCAP_TRY_VOID(remove_entry(provider));
    for (const std::string_view index : kIndexFiles) {
        const fs::path file = root / index;
        std::error_code error;
        const fs::file_status status = fs::symlink_status(file, error);
        if (fs::is_regular_file(status) || fs::is_symlink(status)) NIGHTCAP_TRY_VOID(remove_entry(file));
    }
    return bytes;
}

void RemoveEmptyContentProviders(const fs::path& root) {
    for (const fs::path& provider : content_provider_dirs(root)) {
        std::error_code not_empty;
        fs::remove(provider, not_empty);
    }
}

}
