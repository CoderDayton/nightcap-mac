// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <chrono>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <vector>

#include "nightcap/base/result.h"

namespace nightcap::graphics {

enum class TexelLayout { kRgba8, kBgra8, kBc1, kBc2, kBc3 };

struct TextureShape {
    TexelLayout layout = TexelLayout::kRgba8;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t mip_levels = 1;
};

struct OverrideKey {
    std::uint64_t hash = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    friend auto operator<=>(const OverrideKey&, const OverrideKey&) = default;
};

struct RgbaImage {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> pixels;
};

struct Replacement {
    OverrideKey key;
    std::filesystem::path source;
    std::shared_ptr<const std::vector<RgbaImage>> chain;
    std::span<const RgbaImage> levels;
};

struct LevelSnapshot {
    std::shared_ptr<const void> owner;
    const std::uint8_t* bytes = nullptr;
    std::size_t pitch = 0;
};

class OverrideTarget {
public:
    virtual ~OverrideTarget() = default;
    virtual Result<void> Show(const Replacement& replacement) = 0;
    virtual void Hide() = 0;
};

struct TextureOverrideOptions {
    std::size_t decode_cache_bytes = std::size_t{256} << 20;
    std::size_t pending_match_bytes = std::size_t{128} << 20;
    std::size_t pending_dump_bytes = std::size_t{64} << 20;
    bool prefetch = true;
    std::chrono::nanoseconds first_use_wait_per_frame = std::chrono::milliseconds(50);
    // Picks up added and changed files while running; only when the folder had one at the start.
    bool watch = false;
    std::chrono::milliseconds unused_report_after = std::chrono::minutes(2);
};

struct FirstUseStats {
    std::uint64_t waits = 0;
    std::uint64_t timeouts = 0;
    std::uint64_t waited_ns = 0;
    std::uint64_t max_wait_ns = 0;
};

class TextureOverrideSession;

class TextureOverrides {
public:
    TextureOverrides(const std::filesystem::path& override_dir, const std::filesystem::path& dump_dir,
                     TextureOverrideOptions options = {});
    ~TextureOverrides();
    TextureOverrides(const TextureOverrides&) = delete;
    TextureOverrides& operator=(const TextureOverrides&) = delete;

    bool enabled() const { return overriding() || dumping(); }
    bool overriding() const;
    bool dumping() const;

    std::unique_ptr<TextureOverrideSession> Attach(const TextureShape& shape,
                                                   std::shared_ptr<OverrideTarget> target) const;

    void WaitIdle() const;
    void WaitPrefetched() const;
    void NewFrame() const;
    FirstUseStats first_use_stats() const;
    std::size_t decoded_cache_bytes() const;
    std::uint64_t dropped_dumps() const;

    struct Engine;

private:
    std::shared_ptr<Engine> engine_;
};

class TextureOverrideSession {
public:
    ~TextureOverrideSession();
    TextureOverrideSession(const TextureOverrideSession&) = delete;
    TextureOverrideSession& operator=(const TextureOverrideSession&) = delete;

    const TextureShape& shape() const;
    bool IsWholeLevelZero(std::uint64_t level, std::uint64_t x, std::uint64_t y, std::uint64_t width,
                          std::uint64_t height) const;
    std::size_t tight_row_bytes() const;
    std::uint32_t rows() const;

    void LevelZeroUploaded(LevelSnapshot snapshot);
    bool MatchPending() const;
    bool ResolveBeforeUse();

    struct State;

private:
    friend class TextureOverrides;
    explicit TextureOverrideSession(std::shared_ptr<State> state);
    std::shared_ptr<State> state_;
};

}
