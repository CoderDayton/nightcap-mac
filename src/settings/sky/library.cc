// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <random>

#include "nightcap/base/fd.h"
#include "nightcap/runtime/text_file.h"
#include "settings/common/hash.h"
#include "settings/common/text.h"
#include "sky_internal.h"

namespace nightcap::settings::sky_internal {
namespace {

constexpr auto kLockWait = std::chrono::seconds(10);

bool OwnerGone(std::string_view rest) {
    const std::size_t dash = rest.find('-');
    long pid = 0;
    const auto [end, error] =
        std::from_chars(rest.data(), rest.data() + (dash == std::string_view::npos ? rest.size() : dash), pid);
    if (error != std::errc() || pid <= 0) return true;
    return ::kill(static_cast<pid_t>(pid), 0) != 0 && errno == ESRCH;
}

bool SameBytes(const fs::path& a, const fs::path& b) {
    const std::optional<FaceStamp> sa = Stat(a);
    const std::optional<FaceStamp> sb = Stat(b);
    if (!sa || !sb || sa->size != sb->size) return false;
    const UniqueFd fa(::open(a.c_str(), O_RDONLY | O_CLOEXEC));
    const UniqueFd fb(::open(b.c_str(), O_RDONLY | O_CLOEXEC));
    if (fa.get() < 0 || fb.get() < 0) return false;
    std::string ba(1 << 16, '\0');
    std::string bb(1 << 16, '\0');
    for (;;) {
        const ssize_t ga = ::read(fa.get(), ba.data(), ba.size());
        if (ga < 0) return false;
        if (ga == 0) return ::read(fb.get(), bb.data(), 1) == 0;
        std::size_t have = 0;
        while (have < static_cast<std::size_t>(ga)) {
            const ssize_t gb = ::read(fb.get(), bb.data() + have, static_cast<std::size_t>(ga) - have);
            if (gb <= 0) return false;
            have += static_cast<std::size_t>(gb);
        }
        if (std::string_view(ba.data(), have) != std::string_view(bb.data(), have)) return false;
    }
}

Result<FaceStamp> CopyHashing(const fs::path& from, const fs::path& to, const std::stop_token& stop) {
    const UniqueFd in(::open(from.c_str(), O_RDONLY | O_CLOEXEC));
    if (in.get() < 0) return fail(runtime::ErrnoMessage("Cannot read " + from.filename().string(), errno));
    const UniqueFd out(::open(to.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644));
    if (out.get() < 0) return fail(runtime::ErrnoMessage("Cannot write " + to.filename().string(), errno));
    std::string buffer(1 << 20, '\0');
    std::uint64_t hash = common::kHashSeed;
    for (;;) {
        if (stop.stop_requested()) return fail("cancelled");
        const ssize_t got = ::read(in.get(), buffer.data(), buffer.size());
        if (got < 0 && errno == EINTR) continue;
        if (got < 0) return fail(runtime::ErrnoMessage("Cannot read " + from.filename().string(), errno));
        if (got == 0) break;
        const std::string_view chunk(buffer.data(), static_cast<std::size_t>(got));
        hash = common::Hash64(chunk, hash);
        if (!runtime::WriteAll(out.get(), chunk)) {
            return fail(runtime::ErrnoMessage("Cannot write " + to.filename().string(), errno));
        }
    }
    if (::fsync(out.get()) != 0) return fail(runtime::ErrnoMessage("Cannot write " + to.filename().string(), errno));
    std::optional<FaceStamp> stamp = Stat(to);
    if (!stamp) return fail("Cannot write " + to.filename().string());
    stamp->hash = hash;
    return *stamp;
}

}

Result<instance::InstanceLock> LockLibrary(const fs::path& library) {
    std::error_code error;
    fs::create_directories(library, error);
    if (error) return fail("Cannot create " + library.string() + ": " + error.message());
    NIGHTCAP_TRY(lock, instance::InstanceLock::acquire_within(library / ".sky.lock", kLockWait));
    if (!lock.owned()) return fail("Another Nightcap window is changing the sky. Try again when it finishes.");
    return lock;
}

fs::path OwnedTemporary(const fs::path& library, std::string_view kind) {
    thread_local std::mt19937_64 random{std::random_device{}()};
    return library / ("." + std::string(kind) + "-" + std::to_string(::getpid()) + "-" + common::HashHex(random()));
}

void RemoveStaleTemporaries(const fs::path& library) {
    std::error_code error;
    for (const fs::directory_entry& entry : fs::directory_iterator(library, error)) {
        const std::string name = entry.path().filename().string();
        bool stale = false;
        for (std::string_view kind : {".import-", ".add-", ".removed-"}) {
            if (name.starts_with(kind)) stale = OwnerGone(std::string_view(name).substr(kind.size()));
        }
        if (name.size() > 5 && name.starts_with('.') && name.ends_with(".new")) stale = true;
        if (stale && entry.is_directory(error)) fs::remove_all(entry.path(), error);
    }
}

std::optional<Faces> PackFaces(const fs::path& pack) {
    Faces faces;
    std::error_code error;
    for (const fs::directory_entry& entry : fs::directory_iterator(pack, error)) {
        const std::optional<FaceFile> face = RecognizeFace(entry.path());
        if (!face || face->prefix != "sky512" || !entry.is_regular_file(error)) continue;
        if (faces[face->face].empty() || entry.path() < faces[face->face]) faces[face->face] = entry.path();
    }
    if (error || std::ranges::any_of(faces, [](const fs::path& p) { return p.empty(); })) return std::nullopt;
    return faces;
}

std::vector<std::string> ListLibrary(const fs::path& library) {
    std::vector<std::string> names;
    std::error_code error;
    for (const fs::directory_entry& entry : fs::directory_iterator(library, error)) {
        const std::string name = entry.path().filename().string();
        if (ValidLibraryName(name) && entry.is_directory(error) && PackFaces(entry.path())) names.push_back(name);
    }
    std::ranges::sort(names, {}, Lower);
    return names;
}

bool IndoorOwned(const fs::path& sky_folder) {
    for (std::size_t face = 0; face < kFaces.size(); ++face) {
        const fs::path indoor = SkyFace(sky_folder, "indoor512", face);
        if (Stat(indoor) && !SameBytes(indoor, SkyFace(sky_folder, "sky512", face))) return false;
    }
    return true;
}

std::vector<fs::path> OwnedFiles(const fs::path& sky_folder) {
    std::vector<fs::path> files;
    const bool indoor = IndoorOwned(sky_folder);
    for (std::size_t face = 0; face < kFaces.size(); ++face) {
        files.push_back(SkyFace(sky_folder, "sky512", face));
        if (indoor) files.push_back(SkyFace(sky_folder, "indoor512", face));
    }
    return files;
}

Result<void> AddPack(const fs::path& library, const std::string& name, const Faces& faces, bool kept,
                     const std::stop_token& stop) {
    const fs::path stage = OwnedTemporary(library, "add");
    std::error_code error;
    if (!fs::create_directory(stage, error))
        return fail("Cannot create " + stage.filename().string() + ": " + error.message());
    auto added = [&]() -> Result<void> {
        std::map<std::string, FaceStamp> stamps;
        for (std::size_t face = 0; face < kFaces.size(); ++face) {
            if (faces[face].empty()) continue;
            std::string extension = Lower(faces[face].extension().string());
            const std::string file = "sky512_" + std::string(kFaces[face]) + extension;
            NIGHTCAP_TRY(stamp, CopyHashing(faces[face], stage / file, stop));
            stamps[file] = stamp;
        }
        NIGHTCAP_TRY_VOID(runtime::AtomicWritePrivate(PackStampsPath(stage), StampsText(stamps)));
        if (kept) NIGHTCAP_TRY_VOID(runtime::AtomicWritePrivate(KeptMarkerPath(stage), ""));
        const fs::path target = library / name;
        if (::renameat2(AT_FDCWD, stage.c_str(), AT_FDCWD, target.c_str(), RENAME_NOREPLACE) == 0) return {};
        if (errno == EEXIST && ::renameat2(AT_FDCWD, stage.c_str(), AT_FDCWD, target.c_str(), RENAME_EXCHANGE) == 0) {
            return {};
        }
        return fail(runtime::ErrnoMessage("Cannot add " + name, errno));
    }();
    fs::remove_all(stage, error);
    return added;
}

}
