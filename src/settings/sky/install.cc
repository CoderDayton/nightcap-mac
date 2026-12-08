// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>

#include "nightcap/runtime/text_file.h"
#include "sky_internal.h"

namespace nightcap::settings::sky_internal {
namespace {

using Stamps = std::array<FaceStamp, 6>;

Result<Stamps> HashedStamps(const Faces& faces, const std::stop_token& stop) {
    const auto cache = ReadPackStamps(faces[0].parent_path());
    Stamps stamps;
    for (std::size_t face = 0; face < kFaces.size(); ++face) {
        const std::optional<FaceStamp> stat = Stat(faces[face]);
        if (!stat) return fail("Cannot read " + faces[face].filename().string());
        stamps[face] = *stat;
        const auto cached = cache ? cache->find(faces[face].filename().string()) : decltype(cache->end()){};
        if (cache && cached != cache->end() && cached->second.size == stat->size &&
            cached->second.mtime_ns == stat->mtime_ns) {
            stamps[face].hash = cached->second.hash;
        } else {
            NIGHTCAP_TRY(hash, HashFile(faces[face], stop));
            stamps[face].hash = hash;
        }
    }
    return stamps;
}

std::string InstalledName(std::size_t face) { return SkyFace({}, "sky512", face).filename().string(); }

bool MarkerMatches(const InstalledMarker& marker, const std::array<std::optional<FaceStamp>, 6>& installed) {
    for (std::size_t face = 0; face < kFaces.size(); ++face) {
        const auto found = marker.files.find(InstalledName(face));
        if (found == marker.files.end() || found->second.mtime_ns == 0 || found->second.size != installed[face]->size ||
            found->second.mtime_ns != installed[face]->mtime_ns) {
            return false;
        }
    }
    return true;
}

}

fs::path JournalPath(const fs::path& library) { return library / ".sky.journal"; }

Result<InstalledSky> DetectInstalled(const SkyPaths& paths) {
    const fs::path sky = SkyFolder(paths.asset_overlay);
    std::array<std::optional<FaceStamp>, 6> installed;
    Faces installed_faces;
    bool indoor_missing = false;
    for (std::size_t face = 0; face < kFaces.size(); ++face) {
        installed_faces[face] = SkyFace(sky, "sky512", face);
        installed[face] = Stat(installed_faces[face]);
        indoor_missing = indoor_missing || !Stat(SkyFace(sky, "indoor512", face));
    }
    if (std::ranges::none_of(installed, [](const auto& s) { return s.has_value(); })) return InstalledSky{};
    InstalledSky result{SkyKind::kCustom, {}, indoor_missing && IndoorOwned(sky)};
    if (std::ranges::any_of(installed, [](const auto& s) { return !s.has_value(); })) return result;
    std::vector<std::string> names = ListLibrary(paths.library);
    const std::optional<InstalledMarker> marker = ReadInstalledMarker(paths.library);
    if (marker) {
        const auto named = std::ranges::find(names, marker->name);
        if (named != names.end()) std::rotate(names.begin(), named, named + 1);
    }
    std::optional<Stamps> installed_stamps;
    for (const std::string& name : names) {
        const std::optional<Faces> pack = PackFaces(paths.library / name);
        if (!pack) continue;
        bool sizes_match = true;
        for (std::size_t face = 0; face < kFaces.size() && sizes_match; ++face) {
            const std::optional<FaceStamp> stat = Stat((*pack)[face]);
            sizes_match = stat && stat->size == installed[face]->size;
        }
        if (!sizes_match) continue;
        NIGHTCAP_TRY(pack_stamps, HashedStamps(*pack, {}));
        if (marker && marker->name == name && MarkerMatches(*marker, installed)) {
            bool same = true;
            for (std::size_t face = 0; face < kFaces.size(); ++face) {
                same = same && marker->files.at(InstalledName(face)).hash == pack_stamps[face].hash;
            }
            if (same) return InstalledSky{SkyKind::kLibrary, name, result.indoor_missing};
        }
        if (!installed_stamps) {
            NIGHTCAP_TRY(hashed, HashedStamps(installed_faces, {}));
            installed_stamps = hashed;
        }
        bool same = true;
        for (std::size_t face = 0; face < kFaces.size(); ++face)
            same = same && (*installed_stamps)[face].hash == pack_stamps[face].hash;
        if (same) return InstalledSky{SkyKind::kLibrary, name, result.indoor_missing};
    }
    return result;
}

Result<runtime::CommitOutcome> Install(const SkyPaths& paths, const Faces* faces, std::string_view name,
                                       const std::stop_token& stop, const runtime::CommitFault& fault) {
    const std::string what = faces != nullptr ? "Cannot install the sky: " : "Cannot remove the custom sky: ";
    const fs::path sky = SkyFolder(paths.asset_overlay);
    std::error_code error;
    if (faces != nullptr) {
        fs::create_directories(sky, error);
        if (error) return fail("Cannot create " + sky.string() + ": " + error.message());
    }
    NIGHTCAP_TRY_VOID(runtime::RecoverFileTransaction(JournalPath(paths.library)));
    const bool indoor = IndoorOwned(sky);
    runtime::FileTransaction transaction(JournalPath(paths.library));
    InstalledMarker marker{std::string(name), {}};
    if (faces != nullptr) {
        Result<Stamps> stamps = HashedStamps(*faces, stop);
        if (!stamps)
            return stop.stop_requested() ? Result<runtime::CommitOutcome>(runtime::CommitOutcome::kCancelled)
                                         : fail(what + stamps.error().message);
        std::map<std::string, FaceStamp> pack_stamps;
        for (std::size_t face = 0; face < kFaces.size(); ++face)
            pack_stamps[(*faces)[face].filename().string()] = (*stamps)[face];
        if (ReadPackStamps((*faces)[0].parent_path()) != pack_stamps) {
            (void)runtime::AtomicWritePrivate(PackStampsPath((*faces)[0].parent_path()), StampsText(pack_stamps));
        }
        for (std::size_t face = 0; face < kFaces.size(); ++face) {
            transaction.Copy(SkyFace(sky, "sky512", face), (*faces)[face]);
            if (indoor) transaction.Copy(SkyFace(sky, "indoor512", face), (*faces)[face]);
            marker.files[InstalledName(face)] = {(*stamps)[face].size, 0, (*stamps)[face].hash};
        }
        transaction.Write(InstalledMarkerPath(paths.library), MarkerText(marker));
    } else {
        for (const fs::path& file : OwnedFiles(sky)) {
            if (fs::exists(fs::symlink_status(file, error))) transaction.Remove(file);
        }
        if (Stat(InstalledMarkerPath(paths.library))) transaction.Remove(InstalledMarkerPath(paths.library));
    }
    if (transaction.empty()) return runtime::CommitOutcome::kCommitted;
    Result<runtime::CommitOutcome> outcome = transaction.Commit(stop, fault);
    if (!outcome) return fail(what + outcome.error().message);
    if (*outcome == runtime::CommitOutcome::kCommitted && faces != nullptr) {
        for (std::size_t face = 0; face < kFaces.size(); ++face) {
            if (const auto stat = Stat(SkyFace(sky, "sky512", face)))
                marker.files[InstalledName(face)].mtime_ns = stat->mtime_ns;
        }
        (void)runtime::AtomicWritePrivate(InstalledMarkerPath(paths.library), MarkerText(marker));
    }
    return outcome;
}

Result<std::optional<std::string>> KeepHandMade(const SkyPaths& paths, const std::stop_token& stop) {
    NIGHTCAP_TRY(installed, DetectInstalled(paths));
    if (installed.kind != SkyKind::kCustom) return std::optional<std::string>();
    const fs::path sky = SkyFolder(paths.asset_overlay);
    Faces faces;
    for (std::size_t face = 0; face < kFaces.size(); ++face) {
        if (Stat(SkyFace(sky, "sky512", face))) faces[face] = SkyFace(sky, "sky512", face);
    }
    std::string name = "Custom sky";
    std::error_code error;
    for (int n = 2; fs::exists(fs::symlink_status(paths.library / name, error)); ++n)
        name = "Custom sky " + std::to_string(n);
    Result<void> added = AddPack(paths.library, name, faces, true, stop);
    if (!added) return fail("Cannot keep the current sky in the library: " + added.error().message);
    return std::optional<std::string>(name);
}

}
