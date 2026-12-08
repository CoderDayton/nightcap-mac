// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <fcntl.h>
#include <stdio.h>

#include <cerrno>

#include "nightcap/runtime/text_file.h"
#include "settings/common/text.h"
#include "sky_internal.h"

namespace nightcap::settings {

using namespace sky_internal;

namespace {

Result<fs::path> LibraryPack(const SkyPaths& paths, std::string_view name) {
    std::error_code error;
    const fs::path pack = paths.library / std::string(name);
    if (!ValidLibraryName(name) || !fs::is_directory(pack, error)) {
        return fail("There is no sky named " + std::string(name) + ".");
    }
    return pack;
}

Result<instance::InstanceLock> LockAndRecover(const SkyPaths& paths) {
    NIGHTCAP_TRY(lock, LockLibrary(paths.library));
    NIGHTCAP_TRY_VOID(runtime::RecoverFileTransaction(JournalPath(paths.library)));
    return lock;
}

std::string Trimmed(std::string_view name) {
    const std::size_t start = name.find_first_not_of(" \t");
    if (start == std::string_view::npos) return {};
    const std::size_t end = name.find_last_not_of(" \t");
    return std::string(name.substr(start, end - start + 1));
}

Result<void> Move(const fs::path& from, const fs::path& to, const std::string& what) {
    if (::renameat2(AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), RENAME_NOREPLACE) == 0) return {};
    return fail(runtime::ErrnoMessage("Cannot " + what, errno));
}

UseResult Used(runtime::CommitOutcome outcome, std::optional<std::string> kept) {
    return {std::move(kept), outcome == runtime::CommitOutcome::kCancelled};
}

}

SkyStore::SkyStore(SkyPaths paths, runtime::CommitFault fault) : paths_(std::move(paths)), fault_(std::move(fault)) {}

Result<std::vector<std::string>> SkyStore::List() const { return ListLibrary(paths_.library); }

Result<InstalledSky> SkyStore::Installed() const {
    std::error_code error;
    if (fs::exists(JournalPath(paths_.library), error)) NIGHTCAP_TRY_VOID(LockAndRecover(paths_));
    return DetectInstalled(paths_);
}

std::filesystem::path SkyStore::PreviewFace(std::string_view name) const {
    if (!ValidLibraryName(name)) return {};
    const std::optional<Faces> faces = PackFaces(paths_.library / std::string(name));
    return faces ? (*faces)[2] : fs::path();
}

Result<UseResult> SkyStore::Use(std::string_view name, std::stop_token stop) {
    NIGHTCAP_TRY(lock, LockAndRecover(paths_));
    NIGHTCAP_TRY(pack, LibraryPack(paths_, name));
    NIGHTCAP_TRY(faces, PickPack(pack));
    NIGHTCAP_TRY(kept, KeepHandMade(paths_, stop));
    if (stop.stop_requested()) return Used(runtime::CommitOutcome::kCancelled, std::move(kept));
    NIGHTCAP_TRY(outcome, Install(paths_, &faces, name, stop, fault_));
    return Used(outcome, std::move(kept));
}

Result<UseResult> SkyStore::UseRoblox(std::stop_token stop) {
    NIGHTCAP_TRY(lock, LockAndRecover(paths_));
    NIGHTCAP_TRY(kept, KeepHandMade(paths_, stop));
    if (stop.stop_requested()) return Used(runtime::CommitOutcome::kCancelled, std::move(kept));
    NIGHTCAP_TRY(outcome, Install(paths_, nullptr, {}, stop, fault_));
    return Used(outcome, std::move(kept));
}

Result<std::string> SkyStore::Remove(std::string_view name) {
    NIGHTCAP_TRY(lock, LockAndRecover(paths_));
    NIGHTCAP_TRY(pack, LibraryPack(paths_, name));
    NIGHTCAP_TRY(installed, DetectInstalled(paths_));
    if (installed.kind == SkyKind::kLibrary && installed.name == name) {
        return fail(std::string(name) + " is in use. Pick another sky first.");
    }
    RemoveStaleTemporaries(paths_.library);
    const fs::path bin = OwnedTemporary(paths_.library, "removed");
    std::error_code error;
    if (!fs::create_directory(bin, error)) return fail("Cannot remove " + std::string(name) + ": " + error.message());
    if (auto moved = Move(pack, bin / std::string(name), "remove " + std::string(name)); !moved) {
        fs::remove(bin, error);
        return fail(moved.error().message);
    }
    return bin.filename().string();
}

Result<void> SkyStore::Restore(std::string_view removed) {
    NIGHTCAP_TRY(lock, LockAndRecover(paths_));
    const fs::path bin = paths_.library / std::string(removed);
    std::error_code error;
    const bool ours = removed.starts_with(".removed-") && removed.find('/') == std::string_view::npos;
    fs::directory_iterator entries(ours ? bin : fs::path(), error);
    if (!ours || error || entries == fs::directory_iterator()) return fail("That sky can no longer be put back.");
    const fs::path pack = entries->path();
    const std::string name = pack.filename().string();
    if (fs::exists(paths_.library / name, error))
        return fail("A sky named " + name + " was added since. Rename it first.");
    NIGHTCAP_TRY_VOID(Move(pack, paths_.library / name, "put back " + name));
    fs::remove_all(bin, error);
    return {};
}

Result<void> SkyStore::Rename(std::string_view from, std::string_view to_in) {
    const std::string to = Trimmed(to_in);
    if (to.empty()) return fail("Give the sky a name.");
    if (!ValidLibraryName(to)) return fail("A sky name cannot start with a dot or hold a slash.");
    NIGHTCAP_TRY(lock, LockAndRecover(paths_));
    NIGHTCAP_TRY(pack, LibraryPack(paths_, from));
    if (to == from) return {};
    for (const std::string& other : ListLibrary(paths_.library)) {
        if (other != from && Lower(other) == Lower(to)) return fail("There is already a sky named " + other + ".");
    }
    NIGHTCAP_TRY(installed, DetectInstalled(paths_));
    const bool in_use = installed.kind == SkyKind::kLibrary && installed.name == from;
    const fs::path target = paths_.library / to;
    if (Lower(to) == Lower(from)) {
        const fs::path step = OwnedTemporary(paths_.library, "add");
        NIGHTCAP_TRY_VOID(Move(pack, step, "rename " + std::string(from)));
        if (Result<void> moved = Move(step, target, "rename " + std::string(from)); !moved) {
            (void)Move(step, pack, "rename " + std::string(from));
            return moved;
        }
    } else {
        NIGHTCAP_TRY_VOID(Move(pack, target, "rename " + std::string(from)));
    }
    if (in_use) {
        std::optional<InstalledMarker> marker = ReadInstalledMarker(paths_.library);
        if (marker) {
            marker->name = to;
            NIGHTCAP_TRY_VOID(runtime::AtomicWritePrivate(InstalledMarkerPath(paths_.library), MarkerText(*marker)));
        }
    }
    return {};
}

Result<std::optional<std::string>> SkyStore::KeepCustom(std::stop_token stop) {
    NIGHTCAP_TRY(lock, LockAndRecover(paths_));
    return KeepHandMade(paths_, stop);
}

std::vector<std::string> SkyStore::NeedingPreview() const {
    std::vector<std::string> names;
    std::error_code error;
    for (std::string& name : ListLibrary(paths_.library)) {
        if (!fs::exists(PreviewFile(paths_.library, name), error) &&
            !fs::exists(NoPreviewMarker(paths_.library, name), error)) {
            names.push_back(std::move(name));
        }
    }
    return names;
}

std::filesystem::path PreviewFile(const std::filesystem::path& library, std::string_view name) {
    return library / std::string(name) / ".preview.png";
}

std::filesystem::path NoPreviewMarker(const std::filesystem::path& library, std::string_view name) {
    return library / std::string(name) / ".no-preview";
}

}
