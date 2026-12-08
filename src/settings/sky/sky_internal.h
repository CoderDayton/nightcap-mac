// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/instance/instance_lock.h"
#include "nightcap/settings/sky.h"

namespace nightcap::settings::sky_internal {

namespace fs = std::filesystem;

inline constexpr std::array<std::string_view, 6> kFaces = {"bk", "dn", "ft", "lf", "rt", "up"};
inline constexpr int kSearchDepth = 6;
inline constexpr std::uintmax_t kMaxFaceBytes = 64ULL << 20;
inline constexpr std::uint32_t kMaxFacePixels = 2048;
inline constexpr std::uintmax_t kMaxPackZipBytes = 256ULL << 20;
inline constexpr int kMaxZipLevel = 2;
inline constexpr std::size_t kNameBytes = 80;

using Faces = std::array<fs::path, 6>;

struct FaceFile {
    std::string prefix;
    std::size_t face = 0;
    std::string extension;
};

std::optional<FaceFile> RecognizeFace(const fs::path& file);
Result<void> CheckFaceImage(const fs::path& file);

struct FaceGroup {
    fs::path folder;
    std::string prefix;
    std::array<std::vector<fs::path>, 6> files;

    bool complete() const;
    std::size_t count() const;
    std::string missing() const;
    Faces faces() const;
};

struct ScanBudget {
    std::size_t files_left = SIZE_MAX;
    std::stop_token stop;
    bool exhausted = false;
};

Result<std::vector<FaceGroup>> FindFaceGroups(const fs::path& root, ScanBudget& budget);
Result<Faces> PickPack(const fs::path& source);

struct FaceStamp {
    std::uintmax_t size = 0;
    std::int64_t mtime_ns = 0;
    std::uint64_t hash = 0;

    friend bool operator==(const FaceStamp&, const FaceStamp&) = default;
};

std::optional<FaceStamp> Stat(const fs::path& file);
Result<std::uint64_t> HashFile(const fs::path& file, const std::stop_token& stop);

struct InstalledMarker {
    std::string name;
    std::map<std::string, FaceStamp> files;
};

std::optional<InstalledMarker> ReadInstalledMarker(const fs::path& library);
std::string MarkerText(const InstalledMarker& marker);
fs::path InstalledMarkerPath(const fs::path& library);
fs::path KeptMarkerPath(const fs::path& pack);
fs::path PackStampsPath(const fs::path& pack);
std::optional<std::map<std::string, FaceStamp>> ReadPackStamps(const fs::path& pack);
std::string StampsText(const std::map<std::string, FaceStamp>& stamps);

fs::path SkyFace(const fs::path& sky_folder, std::string_view kind, std::size_t face);
std::vector<fs::path> OwnedFiles(const fs::path& sky_folder);
bool IndoorOwned(const fs::path& sky_folder);
std::optional<Faces> PackFaces(const fs::path& pack);
std::vector<std::string> ListLibrary(const fs::path& library);
bool ValidLibraryName(std::string_view name);
std::string CleanName(std::string_view name);

Result<instance::InstanceLock> LockLibrary(const fs::path& library);
void RemoveStaleTemporaries(const fs::path& library);
fs::path OwnedTemporary(const fs::path& library, std::string_view kind);

fs::path JournalPath(const fs::path& library);
Result<InstalledSky> DetectInstalled(const SkyPaths& paths);
Result<runtime::CommitOutcome> Install(const SkyPaths& paths, const Faces* faces, std::string_view name,
                                       const std::stop_token& stop, const runtime::CommitFault& fault);
Result<std::optional<std::string>> KeepHandMade(const SkyPaths& paths, const std::stop_token& stop);
Result<void> AddPack(const fs::path& library, const std::string& name, const Faces& faces, bool kept,
                     const std::stop_token& stop);

}
