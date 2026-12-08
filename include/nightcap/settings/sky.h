// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "nightcap/base/result.h"
#include "nightcap/runtime/file_transaction.h"

namespace nightcap::settings {

struct SkyPaths {
    std::filesystem::path asset_overlay;
    std::filesystem::path library;
    std::filesystem::path client_resources;
};

std::filesystem::path SkyFolder(const std::filesystem::path& asset_overlay);
bool HasCustomSky(const std::filesystem::path& asset_overlay);

enum class SkyKind { kRoblox, kLibrary, kCustom };

struct InstalledSky {
    SkyKind kind = SkyKind::kRoblox;
    std::string name;
    bool indoor_missing = false;
};

struct ImportLimits {
    std::uintmax_t max_bytes = 2ULL << 30;
    std::size_t max_files = 50000;
};

struct SkippedSky {
    std::string item;
    std::string reason;
};

struct ImportSummary {
    std::vector<std::string> added;
    std::vector<SkippedSky> skipped;
    bool cancelled = false;
    std::optional<std::string> switched_to;
    std::optional<std::string> kept_as;
};

struct UseResult {
    std::optional<std::string> kept_as;
    bool cancelled = false;
};

using SkyProgress = std::function<void(std::string_view item)>;

class SkyStore {
public:
    explicit SkyStore(SkyPaths paths, runtime::CommitFault fault = {});

    const SkyPaths& paths() const { return paths_; }

    Result<std::vector<std::string>> List() const;
    Result<InstalledSky> Installed() const;
    std::filesystem::path PreviewFace(std::string_view name) const;

    Result<UseResult> Use(std::string_view name, std::stop_token stop = {});
    Result<UseResult> UseRoblox(std::stop_token stop = {});
    Result<std::string> Remove(std::string_view name);
    Result<void> Restore(std::string_view removed);
    Result<void> Rename(std::string_view from, std::string_view to);
    Result<std::optional<std::string>> KeepCustom(std::stop_token stop = {});
    Result<ImportSummary> Import(const std::filesystem::path& source, std::stop_token stop = {},
                                 const SkyProgress& progress = {}, ImportLimits limits = {});

    std::vector<std::string> NeedingPreview() const;

private:
    SkyPaths paths_;
    runtime::CommitFault fault_;
};

inline constexpr std::uint32_t kPreviewPixels = 224;

std::filesystem::path PreviewFile(const std::filesystem::path& library, std::string_view name);
std::filesystem::path NoPreviewMarker(const std::filesystem::path& library, std::string_view name);

enum class PreviewMade { kMade, kUndecodable, kFailed, kCancelled };

PreviewMade MakePreview(const std::filesystem::path& library, std::string_view name, std::stop_token stop = {});

std::filesystem::path RobloxPreviewFile(const std::filesystem::path& library);
bool RobloxPreviewCurrent(const std::filesystem::path& library, const std::filesystem::path& client_resources);
PreviewMade MakeRobloxPreview(const std::filesystem::path& library, const std::filesystem::path& client_resources);

class PreviewGenerator {
public:
    using Done = std::function<void(std::string_view name, PreviewMade made)>;

    PreviewGenerator(std::filesystem::path library, Done done);
    ~PreviewGenerator();
    PreviewGenerator(const PreviewGenerator&) = delete;
    PreviewGenerator& operator=(const PreviewGenerator&) = delete;

    void Enqueue(std::vector<std::string> names);
    bool Idle() const;

private:
    struct State;
    std::unique_ptr<State> state_;
};

}
